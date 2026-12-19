# Equilibrium verification record

The baseline is local commit 01c7dc8. Development began with [the Genesis audit](PROGRESS.md) and [the accounting design](MODEL.md). This record covers the opt-in operating Sandbox, not the other trading environments. The old presets remain available. Nothing was deployed.

## Reproduction and results

These commands used preconfigured Windows Release trees, local dependencies and a built workstation. The server integration tests need loopback and private temporary directories. Run on a host that can create filesystem links. Restricted sandboxes may deny the link tests or prevent MSBuild workers from communicating.

```powershell
cmake --build build-genesis-verify --parallel 3
ctest --test-dir build-genesis-verify -j 2 --output-on-failure
cmake --build build-genesis-msvc --config Release --parallel 2 -- /nr:false
ctest --test-dir build-genesis-msvc -C Release -j 2 --output-on-failure
Set-Location frontend
npm run typecheck
npm test -- --maxWorkers=2
npm run build
```

| Check | Observed |
| --- | --- |
| Clang Release | 424/424 passed in 50.36 s. Includes two process integrations. |
| MSVC Release | 424/424 passed in 48.09 s. Includes the same integrations. |
| Frontend | TypeScript and production build completed. 217 tests across 14 files passed. |
| Python diagnostics | Three warning-boundary tests passed with `python -B tests/test_equilibrium_experiment.py`. |
| Windows Clang ASan and UBSan | 16/16 operating tests and the new HTTP projection test passed with halt_on_error=1. |
| Compiler comparison | Seed 42, equilibrium, 96 traders, 3,000 steps. All common printed CSV measurements agreed between Clang and MSVC except wall time. This checks a sample at printed precision. |

The [native operating suite](../../tests/test_equilibrium.cpp) exercises ledger and share conservation, inputs, dividends including reserved shares, arrears, failure, event recovery, information cutoffs, mandate limits, malformed policies, clock and image consistency, a failed durable write and compaction. A generated test runs 64 parameter combinations over 35 periods each. Autonomous worlds execute real orders and compare serialized state after journal replay. [The process test](../../tests/genesis_world_registry_check.py) closes at step 30, compacts at 31, restarts the server, compares accounts, disclosures, working orders and trades, then checks which participants become eligible at 32. Existing preset, settlement, persistence and environment isolation tests ran alongside them.

## Genesis follow-up and remaining limits

The Windows sanitizer baseline of 407 entries finished with a per-case ceiling of 1,800 s and two workers. The previously interrupted extended workloads and process tests completed. One restricted link test failed and another skipped. Both passed separately with the required host privileges. An instrumented 200-step creation request exceeded its test client's 30 s deadline. The test now allows 120 s for the creator and retains the independent short responsiveness check. The rebuilt warm-up test passed separately. The baseline run was not a single green run. Only the focused sanitizer results above cover the final economic rules.

```powershell
$env:UBSAN_OPTIONS = "halt_on_error=1"
cmake --build build-asan --target basalt_economy_tests basalt_http_tests --parallel 2
.\build-asan\basalt_economy_tests.exe --gtest_filter=Equilibrium.*
.\build-asan\basalt_http_tests.exe --gtest_filter=HttpServerTest.OperatingSnapshotDistinguishesResearcherAndPublishedEarnings
```

Linux, ThreadSanitizer, fuzzing and cross-OS replay remain unverified on this host. No WSL distribution or local container runtime was available. No claim is made about production readiness, calibrated economics, large-scale throughput or continuous unattended operation.

## Workstation checks

A volatile host-loopback session used the production bundle, seed 42 and 90 warm-up steps. Two defects surfaced during live navigation. The existing integer-only validator rejected fractional execution statistics. Two sibling panels shared a React key and a stale statement persisted on navigation. The fix admits bounded finite fractions only for volatility, sweep cost and signed move. The statement panel now has a distinct world-scoped key. [Validation tests](../../frontend/src/OperatingEconomy.test.tsx) and [view transitions](../../frontend/src/Sandbox.test.tsx) cover both.

The live operator could select period 1 with consumption 30,320 and profit 7,400, released at 32. Period 3 showed 15,160 and −1,250 with release pending until 92. Events showed a demand contraction. The quality region displayed execution measures. After the navigation fix, only the appropriate regions remained when moving from Companies to Events to Ownership. Participant 1 had a 20% buy budget and eligible period 2. The Events document measured 1,265 CSS pixels of content at 1,265 available and 375 at 375 available under a 390 × 844 viewport override. Wide tables scroll inside labeled focusable regions. This is targeted browser coverage, not a full assistive-technology audit.

## Benchmark evidence

The command `basalt_world_bench 200 1000 100` used a volatile ordinary world after 20 unmeasured steps. Times below are nanoseconds from single Windows Clang Release invocations. The last column was measured after the operating changes.

| Stage | Baseline | After step-copy change | Final |
| --- | ---: | ---: | ---: |
| 200 steps | 635,563,000 | 459,274,400 | 486,839,400 |
| 100 snapshots | 7,443,100 | 12,365,700 | 13,172,300 |
| 1,000 engine pairs | 376,900 | 714,200 | 728,700 |
| 1,000 settled pairs | 84,858,100 | 81,008,100 | 118,138,200 |

All three step runs retained 438 executions. The scheduler used to clone the staged exchange again for each automatic submission and cancellation. Commit 6f7d7cc reused the private step copy. Before the later holding-horizon change, the six paired 96-trader operating runs took 20.33–24.51 s before and 7.26–7.75 s after. All shared non-time CSV fields matched in these six comparisons and eight more at 48, 192, 384 and 768 traders. After extending investment horizons, the [final model measurements](EXPERIMENTS.md) were repeated. A second six-run pass adding the terminal metrics matched the shared economic fields.

Some ordinary-world timings worsened. These stage timings include different concurrent machine loads and single samples. The engine-only path never uses the scheduler optimization. Snapshot copying, full invariant checks and growing receipt histories remain costs. Use paired repeated measurements on an isolated host before drawing throughput conclusions.
