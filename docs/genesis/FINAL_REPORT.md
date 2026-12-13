# Project Genesis release evidence

## Integrated acceptance

| Workflow | Observed result |
| --- | --- |
| Credential-free launch | The default server initialized a checkpoint-backed Sandbox with seeded accounts and a separate paper session. The startup test allowlists the process environment and uses an isolated data directory. |
| Autonomous exchange and ownership | Scheduled participants produced real book matches, fills, and candles. A manual sale above available inventory was rejected with the entire snapshot preserved. A subsequent exchange reconciled minor-unit cash and SLATE holdings for every account against both sides of the committed fills. Company capitalization agreed with issued shares and the same-revision execution mark. |
| User controls | In the built browser, the virtual clock advanced on play, stopped on pause, and moved one second on step. Market Watch opened the selected company's instrument. Submitting and cancelling a bid reserved and released cash. A two-unit fill increased the buyer's SLATE inventory from 100 to 102 and changed the active candle close to 53. |
| Recovery | A fresh process restored the paused clock, executions, ownership, and reservations from the checkpoint. Receipt retries preserved the recovered revision. Browser refresh retained the last confirmed revision while the server was offline and resumed from that revision after restart. |
| Isolation | The startup test compared paper portfolio and market-watch payloads before and after Sandbox mutations. The registry test compared entire Sandbox snapshots around a Laboratory backtest and verified its dataset against an exact finalized-candle export. Both environments were exercised in the browser. |
| Workstation | Overview, Companies, Exchange, Ownership, Events, and System Monitor display revision-scoped observations. The browser showed the warm graphite and copper interface at six widths from 390 to 1920 CSS pixels. Keyboard focus, overflow, chart sizing, and the offline state were inspected. |

Process evidence is in the [startup checks](../../tests/genesis_startup_check.py) and the [registry and research checks](../../tests/genesis_world_registry_check.py). Browser details and measured contrast are in the [visual record](VISUAL_DIRECTION.md) and [implementation log](IMPLEMENTATION_PROGRESS.md).

After scoping the Sandbox refresh calculations, a fresh browser opened SLATE at revision 120, read 21 retained units and 1,055 minor units of notional, and switched to Ownership. Both issuance checks matched, and participant 1 exposed 45 retained executions. Returning to Exchange preserved the market and totals. The next manual step advanced the displayed revision to 121.

## Runtime and accounting

Before Genesis, the platform paper session, legacy simulator, and research tools had their own state. Genesis adds an authoritative local economy and environment-specific navigation. The world validates versioned allocations, owns the finite integer BSC and instrument ledgers, and stages reservations and settlement with the existing multi-instrument matching engine. The runtime owns command order, deterministic participant decisions, and virtual time. The checkpoint-backed runtime publishes confirmed transitions after durable replacement. The legacy platform read model, paper session, and optional MCP simulation remain independently accessible. [Architecture](ARCHITECTURE.md) · [Environment boundaries](ENVIRONMENT_ISOLATION.md) · [Recovery](PERSISTENCE_AND_RECOVERY.md)

The default world has 100 participants, 12 companies and instruments, three indices, and five scenario presets. Each cash or asset unit starts in an explicit allocation. A buy reserves its limit notional plus a conservative fee allowance and a sell reserves inventory. A fill credits the buyer's units and the seller's cash, transfers any rounded buyer fee to its designated account, and releases the appropriate reservation. Committed exchange activity supplies prices and candles. [Issuance and conservation](ECONOMIC_INVARIANTS.md) · [Settlement](SETTLEMENT_MODEL.md) · [Scenarios](SCENARIOS.md) · [Provenance](MARKET_DATA_PROVENANCE.md)

## Verification

| Check | Command and result |
| --- | --- |
| Clang 22.1.8 Windows x64 Release | `cmake --build build-genesis-verify --parallel 2` and `ctest --test-dir build-genesis-verify -j 2 --output-on-failure`. Build passed. CTest passed 407 entries. |
| MSVC 19.51 Windows x64 Release | `cmake --build build-genesis-msvc --config Release --parallel 2 -- /nr:false` and `ctest --test-dir build-genesis-msvc -C Release -j 2 --output-on-failure`. Build passed. CTest passed 407 entries. |
| Server process integrations | Both Release suites included `GenesisProcess.StartupAndRecovery` and `GenesisProcess.WorldRegistryAndResearch` through `BASALT_ENABLE_PROCESS_TESTS=ON`. Both passed on both compilers. |
| Economic stress and recovery | Both Release suites passed all five preset cases at 1,000 steps, testing invariants every 100 steps and comparing the resulting state to five fixed digests. Original, replayed, and image-restored worlds agreed after ten additional steps. The durable capacity case recovered and retried the final fill from a full receipt history. |
| Frontend | From `frontend`, `npm test && npm run typecheck && npm run build` passed with 211 tests. |
| Focused Windows ASan and UBSan | Built with `cmake -S . -B build-asan -DBASALT_ENABLE_PROCESS_TESTS=ON` and `cmake --build build-asan --parallel 2`. With the installed LLVM ASan DLL beside the executables and UBSan configured to halt, 10 HTTP guard tests, 16 economy admission and rollback tests, all 16 MCP tests, and the archive concurrency regression passed. The archive regression also passed eight consecutive Release runs. |
| Dependency and history checks | `python -B scripts/dependency_sbom.py --check` verified the native pins and manifest. `npm audit --package-lock-only --audit-level=low --fetch-retries=0 --fetch-timeout=10000` reported zero vulnerabilities after the compatible `ws` update. `gitleaks git --redact=100 --no-banner --log-opts=--all .` scanned 494 commits with no leaks reported. `osv-scanner scan source --lockfile frontend/package-lock.json --sbom sbom/basalt.cdx.json --no-resolve` found no issues in the two dependency manifests. |
| Performance | `basalt_world_bench 200 1000 100`, `basalt_world_bench --scheduler 2000`, the durable benchmark cases, and `python scripts/benchmark_sandbox_http.py --server build-genesis-verify/basalt_server.exe` measured distinct workloads. Isolated matching, bilateral settlement, scheduling, full simulation, snapshot copies, filesystem publication, recovery, loopback HTTP, and browser measurements are documented with their limits. |

See the [determinism evidence](DETERMINISM.md), [security evidence](SECURITY_REVIEW.md), [integration instructions](../TESTING.md), and [benchmark results](../PERFORMANCE.md).

## Scope and remaining verification

The extended Windows sanitizer run was stopped during its CPU-intensive stress cases. Its original archive fixture reached the HTTP client's deadline, and the revised fixture passed the targeted instrumented rerun. Both Windows Release builds completed the full 407-test suite, including the extended stress cases. Linux execution, the Linux ThreadSanitizer and fuzz suites, and cross-OS determinism remain unverified on this checkout. The local Windows host has no WSL distribution or container runtime. The CI workflow defines those jobs and the Windows and Linux Release process suites. The local commits were kept on `main` without a push.

The Sandbox assumes a trusted local operator. Storage has a bounded journal and lifetime receipt capacity. Historical windows and missing or stale valuation inputs are labelled in the workstation. Real Markets shows provider availability and offers separate paper trading when no authenticated feed is present. Laboratory runs use exported synthetic data and a separate ledger. Cross-version replay guarantees and public multi-user operation remain outside this release. [Security and trust boundaries](SECURITY_REVIEW.md) · [Financial data limits](MARKET_DATA_PROVENANCE.md) · [Performance scope](../PERFORMANCE.md)

## Source and commit history

The [engineering handbook](../handbook/00-START-HERE.md) follows issuance through order admission, settlement, scheduling, market observations, recovery, and the workstation. Its chapters include source entry points and exercises.

The recorded initial commit is `76883efc3aab242843981b3a99640fd85a04c13d`. The release work preserves the existing local skill folders, `docs/.mcp.json`, and `skills-lock.json`. The full local history from that baseline, the current tip, and the working-tree status are available without a remote.

```powershell
git rev-parse HEAD
git rev-list --count 76883efc3aab242843981b3a99640fd85a04c13d..HEAD
git log --reverse --oneline 76883efc3aab242843981b3a99640fd85a04c13d..HEAD
git status --short --branch
```
