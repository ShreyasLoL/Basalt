# BASALT · Project Axiom release record

**Starting commit** `318672bf96ecd197d426890b8bb923878ff72679`

**Final commit** is the commit adding this release record on main, immediately after `88183f02e15aa1833cecfebe952e571c2a33f1d0`.

**Local history** contains 65 Axiom commits including this release record. The 38 earlier local commits are excluded. No push, deployment or publication.

To resolve the exact immutable release identifier even after later commits, run the following commands. The local stamped copy in `out/axiom/RELEASE.md` includes the full resulting hash. Generated outputs are excluded from Git.

```powershell
$release = git log -1 --diff-filter=A --format=%H -- docs/axiom/RELEASE.md
$release
git rev-list --count "318672b..$release"
```

## What shipped

The original exchange, reservations and bilateral ledger remain authoritative. A separate native worker runs isolated worlds, observes committed executions and validates cash circulation at every close. Opt-in Genesis 8 / model 12 supports timed interventions, labour profit sharing, rotating demand priority and temporary maker withdrawal. Version 7 operating presets retain their historical rules. An isolated Python coordinator expands bounded plans, records exact inputs and immutable attempts, resumes collections and computes paired results. The Laboratory designs studies and imports detailed local snapshots. No shell or job control was added to the server.

The [engineering record](PROGRESS.md) maps the 24 phases to source and supporting studies. [Five new handbook chapters](../handbook/02-FOLLOW-THE-CASH.md) progress from a worked close to measuring, validating and reproducing a run. The [decision records](DECISIONS.md) keep future clocks, external trading clients, performance restructuring and a separate trading system outside this release.

## Corrections and trade-offs

* Missing reservation entries used to allocate scratch-map nodes during full ledger checks. The sparse lookup preserves validation and all nine paired benchmark state hashes. No monetary discrepancy was identified in the eleven original bankruptcies.
* Axiom's worker can compact the journal at existing window boundaries. It preserves accepted-order receipts. The active horizon still stops at the receipt ceiling. [Measured resource results](PERFORMANCE.md) separate elapsed stepping from observation and end-to-end costs.
* Recovery now checks exact job identity, canonical native Genesis, hashes, metadata and contiguous attempts. Snapshots reject duplicate observation IDs in native trace analysis. Failed workers report a structured reason without copying unrelated transaction fragments. File publication no longer risks replacing a destination created concurrently.
* Targeted tests cover off-cadence maker withdrawal, schema restrictions, failed-cycle trace isolation, extreme policy values, investment attribution, stale observations, serial versus parallel execution, restart boundaries, truncation, missing artifacts and partial reports. The native trace retains economic observations independently of bounded UI histories.
* After the dependency audit flagged [a Vite development-server advisory](https://github.com/vitejs/vite/security/advisories/GHSA-p4f5-76q4-ffq7), updated to 7.3.8 and refreshed the 239-component CycloneDX inventory. The research view loads separately. The main bundle fell from 506.72 to 489.24 kB before compression.

## Economic evidence

All 20 frozen cases matched both before and after implementation. The final benchmark SHA-256 was `46c2975020300d9dfbc44186818dd5e559ddb4baf67e96c51aba060a76f73d11`. The [campaign](REPRODUCE.md) has 623 planned attempts, 622 completed. Training 84, ordinary validation 32, combined holdout 16, factorial 48, supply 144, liquidity 120, ecology 120, dense maker cases 30, price ablations 8, performance pairs 18, sparse million-step cases 2 and one failed high-activity capacity probe. A separate replay of 51 attempts reproduced all 50 completed state digests and the same failure. The new replay's groups, per-run metrics and selected diagnostic detail matched exactly, including validation and transfer run states generated with a different worker binary from the original campaigns.

| Original problem | What the controlled comparisons found |
| --- | --- |
| Eight steady and three shock failures at seed 42 | Reproduced. Spending cash accumulates outside the household and fixed payroll continues through rationing. Single suppliers amplify distress. The locked policy removed failures across the ordinary evaluation pairs but both arms had median ten under combined stress. |
| 96% maximum distance | Reproduced against the starting reference. Forge traded at two after reporting failure. Disabling report access cut the seed-42 maximum to 4% by suppressing information. |
| Dense maker dominance | At 384 traders, slowing maker cadence reduced median unit share from 52.31% to 37.65% and paired quotes from 90.14% to 58.54%. High passive share did not guarantee a profit. |
| Thin books | At 25 traders, a maker/taker mix raised paired observations from 22.78% to 93.61% but 66.25% of intervals still had no volume. At 12 traders the one-trader-per-symbol design prevented fills. |

**Decision.** Preserve the original defaults. On eight held-out shock seeds the candidate increased sales by 1,001,365.5 minor units on average (exploratory 95% interval 960,373–1,042,160) but reduced two-sided availability by 8.79 percentage points (−9.91 to −7.79). The steady arm also breached the five-point criterion. [Validation](VALIDATION.md) documents the other objectives, missing marks and multiple comparisons. [Empirical comparison](VALUATION.md) is qualitative. The offline reader was checked with 225 synthetic prints. No real feed, financial forecasts or independent empirical validation.

**Scale.** Largest population 9,987 traders and 13 other accounts for two steps. Step time fell from 22.04 s to 2.97 s, wall from 30.04 s to 8.86 s. At 96 traders and 10,000 steps the step timer fell from 24.33 s to 11.49 s. Largest horizon 1,000,000 sparse steps with 25 traders, 6,544 orders and 1,541 fills. Restore after step 500,001 retained the terminal digest. A 96-trader normal-cadence request for 100,000 steps stopped at step 20,108 with ORDER_CAPACITY on both attempts. No retention limits were raised to hide this outcome.

## Observed verification

Windows x64 with Clang 22.1.8, Visual Studio 18 MSVC, CMake 4.3.1, Python 3.13.15 and Node 26.7. Existing native build trees had process tests enabled. Run from the project root. For a new Clang environment, start in the developer shell with Ninja and dependencies available.

```powershell
cmake -S . -B build-genesis-verify -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release -DBASALT_ENABLE_PROCESS_TESTS=ON
cmake --build build-genesis-verify --parallel 3
ctest --test-dir build-genesis-verify -j 2 --output-on-failure
cmake --build build-genesis-msvc --config Release --parallel 3 -- /nr:false
ctest --test-dir build-genesis-msvc -C Release -j 2 --output-on-failure
ctest --test-dir build-axiom-debug -R 'Axiom|Equilibrium' -j 2 --output-on-failure
$env:UBSAN_OPTIONS='halt_on_error=1'
ctest --test-dir build-asan -j 2 --timeout 1800 --output-on-failure
python -B -m unittest discover -s tests -p 'test_*.py'
python -B tests/research_archive_startup_check.py --server build-genesis-verify/basalt_server.exe
python -B tests/research_archive_startup_check.py --server build-genesis-msvc/Release/basalt_server.exe
python -B scripts/dependency_sbom.py --check
clang-tidy -p build-axiom-debug src/axiom/main.cpp src/economy/operations.cpp src/economy/world.cpp --checks='-*,clang-analyzer-core.*,clang-analyzer-cplusplus.*,-clang-analyzer-core.StackAddressEscape' --warnings-as-errors='*'
Push-Location frontend
npm audit --package-lock-only --audit-level=low
npm run typecheck
npm test -- --maxWorkers=2
npm run build
Pop-Location
```

| Check | Observed result |
| --- | --- |
| Pre-change Clang Release | 424/424 passed |
| Final Clang and MSVC Release | 431/431 each, 33.34 and 33.82 s on repeat. All eight short-study state hashes matched across compilers. |
| Clang Debug | 23/23 focused tests, 22.68 s |
| Windows Clang ASan + UBSan Release | Full 431/431 in 400.42 s and focused rerun 23/23 in 33.40 s |
| Expanded boundary probes | After adding extra native admission mutations and restore pairs, `ctest -R Axiom` passed 6/6 in each of the four trees. |
| Python | 23/23 including three original diagnostics. Separate saved/imported research restart test passed on both Release servers. Counts overlap CTest. |
| Frontend | Typecheck and production build passed, 220/220 Vitest checks across 16 files. Snapshot reader also accepted every generated campaign export. |
| Live browser | Native loopback server on port 18251. Confirmed empty, invalid, failed 0/1 and complete 16/16 states, comparison changes, seven diagnostics, contained table scrolling at 390 pixels and normal desktop at 1280. After stopping the server, loaded results remained usable. Transient file-reading status was asserted in component tests. |
| Static and dependency | Targeted clang-tidy passed, FetchContent pins and SBOM current, npm reported zero vulnerabilities. Pattern search of changed areas found no matching private key, AWS, GitHub or sk-style secret signatures. |

No installed Linux distribution was available through WSL. Docker, Podman, Gitleaks and OSV Scanner were unavailable locally. Windows CMake rejected TSan and libFuzzer configurations at its platform guards. No Linux suite, fuzzer campaign, hosted CI, full-history leak scan, independent OSV result or cross-OS equivalence is claimed. Full Debug was not run. Local link isolation tests required host privileges. Builds preceded integration runs to avoid Windows executable locks. See [trust assumptions](TRUST.md).

## Launch and reproduce

```powershell
python -B scripts/axiom_freeze.py --bench build-genesis-verify/basalt_world_bench.exe
python -B -m scripts.axiom.run experiments/axiom/holdout.json out/release-check/holdout --worker build-genesis-verify/basalt_axiom.exe --jobs 2
python -B -m scripts.axiom.analyze out/release-check/holdout out/release-check/held.json --select 1
python -B -m scripts.axiom.verify out/release-check --study holdout
.\build-genesis-verify\basalt_server.exe --port 8080 --sandbox-volatile --sandbox-scenario equilibrium
```

Open `http://127.0.0.1:8080/?workspace=economic-research` and load `out/release-check/held.json`. Use a fresh destination for another snapshot. See [all configurations and batch commands](REPRODUCE.md). The simulation has one household, fixed-price services, a single supplier per buyer, simple news-driven preferences and no liquidation auction or delisting. Missing terminal marks preclude many direct wealth comparisons. Extending these rules, moving to finer virtual time or reworking retention needs separate evidence and compatibility decisions.
