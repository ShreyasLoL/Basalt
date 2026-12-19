# Project Axiom

## Starting point and inventory

The starting tree was main at 318672bf96ecd197d426890b8bb923878ff72679, 38 local commits ahead of origin/main. No tracked edits. Untracked skill directories, skills-lock.json and docs/.mcp.json belong to the operator and remain outside the work. No remote updates. The [frozen observations](../equilibrium/runs.csv) and [population rows](../equilibrium/population.csv) are read directly from the starting commit by [the comparator](../../scripts/axiom_freeze.py).

| Area and source | Initial classification | Decision |
| --- | --- | --- |
| core/multi_instrument_engine, order_book, matching_engine, vector and arena variants | Complete and verified within native regression cases | Reuse price/time priority, self-trade handling, order IDs and actual executions. Keep isolated matching benchmarks separate. |
| economy/world, fees and exchange_world | Complete and verified for tested settlement, ownership, buyer reserves and replay | Audit transfers and balances through the same staged exchange. No shadow ledger for decisions. |
| economy/operations, conditions, default_genesis | Partially implemented economic model | Funded one-tier services, payroll, dividends and failure exist. Household depletion and priority bias need measurement. No stored goods, borrowing or liquidation auction. |
| runtime, participant_strategy, mandate, participant_risk, disclosure | Implemented but insufficiently verified economically | Eight constrained styles, immediate quotes, delayed earnings and stable ID scheduling. Investigate maker activity, stale marks and valuation anchors. |
| checkpoint, durable_world, paced_world, private_storage and registry | Complete and verified within Windows tests | Keep images, receipt reconstruction, generation checks, compaction and file locks. Collection recovery is missing. |
| HTTP request_guard, http_validation, research_import, research_archive, MCP server | Implemented but insufficiently verified beyond trusted loopback | Preserve origin, request and storage guards. Keep experiment processes away from operator secrets, browser commands and MCP. |
| market_data, persistence, trading, strategy, backtest, platform and simulation_facade | Outside the simulation change | Separate market pipeline, event log, paper portfolios, strategy runner and historical research already exist. No live broker, exchange rewrite or new external client. |
| React App, Sandbox, SandboxResearchLab, OperatingEconomy, Zustand store | Partially implemented | Revision-scoped views, execution history, archive and candles exist. Add isolated experiment interchange to Laboratory. |
| market_quality, portfolio_observation, bench/equilibrium and scripts/equilibrium_experiment.py | Partially implemented | Useful depth, volume, last-print statistics and common-mark windows. Missing execution-time quote attribution, complete issuer histories, independent-seed inference and resumable studies. |
| Treating max_deviation as an intrinsic valuation error | Incorrect interpretation | The denominator is initial reference ticks, coincidentally price units for the unit-tick preset. Keep legacy output frozen. |
| Cross-OS verification, fault injection and long campaigns | Insufficiently verified | Existing GoogleTest, Python process tests, Vitest, seven fuzz targets and CI jobs provide starting checks. Jobs are not observed results. |
| Calibration registry, held-out evaluation, empirical comparisons and strategy attribution | Missing | Add bounded workers, statistical analysis, provenance and comparison reports. |

Supporting material reviewed includes the Genesis security, isolation, settlement and recovery records, Equilibrium model and handbook, root threat model, CMake targets, FetchContent lock, dependency SBOM, frontend package lock and CI matrix. The existing world hashes, Lab dataset identities and server session tokens serve different purposes. Never substitute one for an experiment manifest.

## Environment and freeze

Windows x64, Clang 22.1.8 targeting MSVC, Visual Studio 18, CMake 4.3.1, Python 3.13, Node 26.7, local dependency trees and about 147 GB free at discovery. Preconfigured Release trees have process tests enabled. The Clang baseline suite passed 424/424 including both process integrations in 40.26 s. Windows briefly locked the server during concurrent relinking and integration checks. Relinking succeeded after the checks ended. Run builds before tests. Linux and TSan need a separate check. No installed WSL distribution was listed.

```powershell
cmake --build build-genesis-verify --parallel 3
ctest --test-dir build-genesis-verify -j 2 --output-on-failure
python -B scripts/axiom_freeze.py --bench build-genesis-verify/basalt_world_bench.exe
```

## Dependency map and acceptance criteria

1. Freeze and audit (0–3). Compare all 20 original rows except elapsed time and derived flags. Reconcile each close, reconstruct every observed failure and test supply and household counterfactuals.
2. Observe the runtime (4–9). Record committed orders and executions with contemporaneous quotes, labeled investor observations and accepted ownership. Require identical final state with collection off, on and after restore. Support scheduled studies without a second simulator.
3. Analyze and calibrate (10–14). Register parameters, cutoffs and holdouts before selecting candidates. Verify formulas against worked examples. Compare matched seeds and report undefined values and adverse outcomes. Record external evidence separately.
4. Bound and harden (15–20). Scale by measured cost. Test corrupt and interrupted artifacts, browser transitions and resource limits. Run available toolchains and retain explicit gaps.
5. Deliver (21–23). Report held-out comparisons, reproducible inputs, evidence, diagrams, exercises and architectural decisions.

| Risk | Control and stop criterion |
| --- | --- |
| Hidden issuance or look-ahead | Reconcile transfers, use publication cutoffs and fail a run on inconsistent observations. |
| Unbounded histories, disk use or machine load | Cap input, output, work and parallelism. Record capacity failures. Shorten exploratory cases before increasing scale. |
| Selection bias and overfitting | Freeze controls, include empty runs, aggregate within replicate, separate evaluation. |
| Incompatible persistence or spoofed metadata | Version experiments, verify file hashes, reject unsupported input, preserve old worlds. Treat imported claims as untrusted. |
| Operator or workflow compromise | No shell from browser, no public routes or uploads. Use a separate research directory. |

## Release status

All phases have implementation or investigation records. The final decision retains v7 defaults. The 623 planned attempts include 622 successes and one receipt-capacity failure. A separate rerun matched all 48 evaluation outcomes, both million-step states and the same capacity boundary. The release records unavailable platforms and the limits of the economic evidence.

| Phases | Record |
| --- | --- |
| 0–3 | This inventory, [accounting](ACCOUNTING.md) and [supply interventions](SUPPLY.md) |
| 4–7 | [Execution and strategies](MARKETS.md), [price discovery](VALUATION.md), [investor risk](RISK.md) |
| 8–11 | [Experiment system and parameter registry](RESEARCH.md), [randomness](TRUST.md), [training](TRAINING.md), [statistics](VALIDATION.md) |
| 12–16 | [Empirical context](VALUATION.md), [stress and interactions](SUPPLY.md), [scale and profiling](PERFORMANCE.md) |
| 17–20 | [Recovery and security](TRUST.md), [workstation](RESEARCH.md), [observed verification](RELEASE.md) |
| 21–23 | [Campaign](REPRODUCE.md), [conclusion](VALIDATION.md), [handbook](../handbook/00-START-HERE.md), [ADRs](DECISIONS.md) |

## Earlier progress, newest first

* Extended the study with eight long seed-42 ablations and 30 dense runs. With report reading disabled, the maximum gap fell from 96% to 4%. Slower dense makers reduced passive share and two-sided coverage. The active 100,000-step probe stopped on ORDER_CAPACITY at 20,108. Retain the failure. A post-selection three-factor study tests household funding, costs and redistribution on training seeds only.
* The native server served the production Laboratory. Tested invalid, failed and complete snapshots, all seven diagnostic views, narrow layout and switching views after stopping the server. Vitest passed 220 checks. Clang ASan/UBSan passed 431/431. Tightened resumed metadata and observation census checks. Reprocessed original traces for conditional coverage and publication windows.

* Implemented opt-in model 12 trials, native trace and restart, bounded plan expansion, collection recovery, statistics, market tape, publication-aware valuations, portfolios and report snapshots. No change to preset defaults. [Training decision](TRAINING.md) was locked before validation.
* Completed 516 planned economic trials across training, validation, transfer, supply, liquidity and ecology, plus 18 paired performance runs and two sparse million-step runs. Initial adverse result is a fall in two-sided coverage under the candidate. Keep both arms. The position lookup optimization preserved all nine benchmark state digests.
* Windows MSVC Release passed 431/431 and Clang Debug passed 23/23 targeted checks. The eight check-plan terminal digests match between Clang and MSVC. Patched Vite and reran dependency audit.

* Discovery complete. All 20 frozen rows reproduced. Added per-close circulation checks, isolated worker and issuer diagnostics. Reconstructed all eleven failures in the two long runs. [Accounting audit](ACCOUNTING.md) and [prospective calibration protocol](DESIGN.md) precede the model trials.
