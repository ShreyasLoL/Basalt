# Chronos 1 verification

The [worker](README.md) uses the existing native economy. There are 27 new native tests and one worker integration test. The separate capacity regression and generated schedules are additional checks. The results below describe local Windows x64 builds.

| Check | Result |
| --- | --- |
| Clang Release CTest | 459/459 |
| MSVC Release CTest | 459/459 |
| Clang AddressSanitizer and UndefinedBehaviorSanitizer CTest | 459/459 |
| Frontend typecheck and Vitest | Passed, 220/220 |
| Fixed-step Equilibrium comparisons | 20/20 matched |
| Fixed-step Axiom validation | 32 runs matched reference with a different binary fingerprint |
| Receipt capacity | Expected rejection at step 20,108, image unchanged after rejection, restore and retry |
| Generated manual schedules | 64 cases, 15,484 events, 169 fills on each Release compiler |

The sanitizer worker and focused native tests were rebuilt after the measurement changes while older economy tests were running. The updated Chronos binaries also passed standalone. The same native scenarios produced matching checkpoint identities across the two Release compilers. Linux, ThreadSanitizer and libFuzzer remain unverified.

## Reproduce the checks

Use existing configured build directories or configure per the project README. Process tests require the CMake process-test option and Python. Local storage tests need the platform permissions required by the existing suite.

```powershell
cmake --build build-genesis-verify --parallel 3
ctest --test-dir build-genesis-verify -j 2 --output-on-failure
cmake --build build-genesis-msvc --config Release --parallel 3
ctest --test-dir build-genesis-msvc -C Release -j 2 --output-on-failure
cmake --build build-asan --parallel 3
ctest --test-dir build-asan -j 2 --output-on-failure
npm --prefix frontend run typecheck
npm --prefix frontend test
```

For a fast focused pass use `ctest --test-dir build-genesis-verify -R Chronos --output-on-failure`. For the independent schedule and replay checks run the following commands.

```powershell
$clang = '.\build-genesis-verify\basalt_chronos_worker.exe'
$msvc = '.\build-genesis-msvc\Release\basalt_chronos_worker.exe'
python -B scripts/chronos_verify.py $clang $msvc
python -B tests/chronos_schedules.py $clang
python -B tests/chronos_schedules.py $msvc
```

[Reference verification](../../scripts/chronos_verify.py) checks both the final identity and recovery of the 28-event race at event 14 and the 24,338-event autonomous economy at event 13,042. It compares summaries and measured intervals across workers. Native tests separately checkpoint every possible cut of a two-order timeline and compare the remaining trace record by record.

[Generated schedules](../../tests/chronos_schedules.py) combine zero and positive delays, cancellations before and after transmission, duplicate cancels, late fills, out-of-order reports and variable queue sizes. The checker recomputes service timing, checks causal parents, compares subscriber snapshots, matches every response to a send and totals the recipients' latest cash and asset snapshots against genesis. It also restores a different prefix per seed and compares the final checkpoint, summary and intervals. Failures emit the request and timestamped trace for direct reproduction.

## Historical compatibility

```powershell
python -B scripts/axiom_freeze.py --bench build-genesis-verify/basalt_world_bench.exe
python -B -m scripts.axiom.run experiments/axiom/validation.json out/chronos-baseline/validation --worker build-genesis-verify/basalt_axiom.exe --jobs 2
python -B -m scripts.axiom.verify out/chronos-baseline --study validation
```

The Axiom runner can resume prior collections. Select a fresh output directory for a clean rerun. All 13 archived Axiom study identities were checked at intake. The entire 623-attempt historical campaign was not rerun. See the [capacity regression](CAPACITY.md), [timing experiments](RESULTS.md) and [benchmark commands](PERFORMANCE.md).

## Scope

The delivered interface is an offline research worker. It does not alter existing live Sandbox, HTTP, MCP, registry, desktop or archived Axiom contracts. Checkpoints use deterministic prefix replay with a bounded event count. Static participants, assigned-instrument top-of-book snapshots and a single exchange server are explicit modeling choices. The current presets have no delisting or exchange-halt commands. No automatic calibration changes were made.
