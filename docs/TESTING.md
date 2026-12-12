# BASALT Testing Strategy

## Testing pyramid and gates

1. **C++ unit tests:** fixed-point arithmetic, parsers, instruments, pipeline, indicators, strategies, risk, execution models, CLOB, ledger, storage, API serializers and MCP schema.
2. **Invariant/property tests:** book price/FIFO/volume/index invariants; accounting debits=credits; position equals signed fills; event sequence monotonic; replay hash parity; provider source/quality always present.
3. **Deterministic property/fuzz tests:** malformed and boundary payloads, integer overflow, duplicate/out-of-order ticks, cancel/modify/fill sequences, random seeds retained on failure.
4. **Component integration:** provider fixture through pipeline/store/strategy/risk/paper execution/ledger; REST/WS lifecycle; persisted restart; MCP tools/list and tools/call.
5. **End-to-end UI:** API-backed market watch, source/quality badges, order/risk errors, kill switch, replay gap recovery, keyboard and responsive modes. No mocked success for unavailable server state.
6. **Operational/chaos/soak:** log disk full, database busy/corrupt tail, stale feed, queue saturation, slow WS consumer, shutdown/restart, strategy crash, long replay and bounded memory.

## Existing compatibility suite

Keep tests/test_matching_engine.cpp and its eighteen named tests intact. Phase 0 baseline on 2026-11-06: strict Release build succeeded; CTest 18/18 passed. Each phase reruns all suites and does not mark complete until all applicable tests pass. Use CTest and report exact count/failures. Sanitizer targets are optional per compiler/platform and may not be marked passed if unavailable.

## Financial and temporal properties

- No authoritative money/price/qty path uses float/double.
- Price-to-tick conversion rejects precision loss and overflow.
- Market events preserve source, quality, event time, receive time and stable sequence through persistence and replay.
- Duplicate/reordered events cannot create duplicate executions.
- Bar t close intent cannot fill before t+1 open.
- Position flips split close/open legs correctly; fee postings balance and cash/position reconciliation holds.
- Replaying the same manifest produces the same hashes.
- FOK failure leaves book, sequences and trade IDs unchanged; Post-Only never crosses; STP policy is deterministic.
- Kill switch blocks new intents after activation and cannot be cleared by an untrusted tool.

## Test data and verification output

Fixtures are synthetic, labeled SYNTHETIC, fixed-seed and not represented as real market data. Tests contain no credentials. Record build type, compiler, dependency versions, target names, CTest output, benchmark parity and browser limitations in PROGRESS.md. Do not equate compilation with runtime verification.

## Sanitizers and fuzzers

Use separate build directories for `-DBASALT_ENABLE_SANITIZERS=ON` (ASan+UBSan) and `-DBASALT_ENABLE_TSAN=ON` (TSan on Linux Clang/GCC). The options are mutually exclusive. `-DBASALT_ENABLE_FUZZERS=ON` requires non-Windows Clang with libFuzzer and enables ASan+UBSan on project and GoogleTest targets. The fuzz targets cover EventLog recovery, production CSV and JSONL replay parsers, order-book state transitions with invariant checks, schema-aware HTTP mutation-body validation, nlohmann JSON parsing, and the MCP request-frame parser. Seed corpora live under `fuzz/corpus/{event_log,csv,jsonl,order_book,http_validation,json,mcp}`. Example bounded runs:

```sh
./build-fuzz/basalt_fuzz_event_log -max_total_time=30 -max_len=65536 fuzz/corpus/event_log
./build-fuzz/basalt_fuzz_csv -max_total_time=30 -max_len=262144 fuzz/corpus/csv
./build-fuzz/basalt_fuzz_jsonl -max_total_time=30 -max_len=262144 fuzz/corpus/jsonl
./build-fuzz/basalt_fuzz_order_book -max_total_time=30 -max_len=6912 fuzz/corpus/order_book
./build-fuzz/basalt_fuzz_http_validation -max_total_time=30 -max_len=65537 fuzz/corpus/http_validation
./build-fuzz/basalt_fuzz_json -max_total_time=30 -max_len=262144 fuzz/corpus/json
./build-fuzz/basalt_fuzz_mcp -max_total_time=30 -max_len=307200 fuzz/corpus/mcp
```

The GitHub workflow is configured to run ASan/UBSan, TSan and 30-second fuzz budgets for all seven fuzzers on Linux Clang. Project targets receive libFuzzer coverage instrumentation without linking a second fuzzing entry point; each harness links the runtime. The local Windows Clang runtime does not link its prebuilt libFuzzer archive with ASan-instrumented objects (`annotate_string` mismatch), and WSL is unavailable in this host profile; see `fuzz/FINDINGS.md` for the local platform limits and exact runs.

## Phase 3 security and UI verification (2026-11-27)

- The new `SimulationFacade` concurrency regression passed 1/1; persistence fault-injection/recovery checks passed 4/4; focused HTTP validation and replay/parser regressions passed 18/18.
- The order-book and HTTP mutation-schema libFuzzer harnesses compile with `clang-cl /W4 /WX`. Windows cannot run the configured libFuzzer or TSan builds, so no local campaign or race-detector pass is claimed. Linux CI has the blocking jobs, but this unpushed branch has no hosted result.
- `python scripts/dependency_sbom.py --check` passed, confirming all exact CMake pins and the current CycloneDX inventory.
- The full local CTest run passed **182/182** with loopback access. The build reached the final `basalt_server.exe` link, but Windows returned permission denied when replacing the existing executable; no process was stopped. The test result is recorded separately from that incomplete final link.
- Frontend typecheck passed, Vitest passed **16/16** across 3 files, and the Vite production build passed. A browser visual/end-to-end pass was not performed: the local preview was unreachable through the available host path, and computer UI access was out of scope for this turn.
## Sandbox process integration

Configure with `-DBASALT_ENABLE_PROCESS_TESTS=ON` to register the two Python process tests in CTest. This option requires Python 3. The tests start the `basalt_server` executable from the chosen build, bind to a temporary loopback port, and use disposable storage.

```powershell
cmake -S . -B build-verify -DBASALT_ENABLE_PROCESS_TESTS=ON
cmake --build build-verify --config Release --parallel
ctest --test-dir build-verify -C Release -L integration --output-on-failure
```

The startup test covers order settlement, restart, corruption rejection, checkpoint locks, and MCP isolation. On Windows it also verifies credential-free default startup and clock recovery. The registry test covers multiple worlds, checkpoint export and restore, reservation reconciliation, and a Laboratory run using actual Sandbox candles.
