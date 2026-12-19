# Chronos temporal audit and implementation contract

## Baseline

At intake both main and the local origin/main ref were b8ef345. Five tracked Axiom files contained the tested inspection refactor from the previous task. It was committed separately as 7943c5d. No remote operations. Untracked skill directories, skills-lock.json, docs/.mcp.json and ignored private materials are outside Chronos.

Git confirms 65 commits, 86 files and 4,394 additions between 318672b and 7ea90ad. Local archived logs show Clang Release, MSVC Release and Clang ASan/UBSan each at 431/431, focused Debug 23/23, Vitest 220/220 and 20 matched freeze records. These are prior results. Windows x64, existing Ninja Clang and Visual Studio 18 builds, CMake 4.3.1 and Python 3.13.15 are available. Ninja is configured by absolute path in the build cache. Linux, TSan and libFuzzer remain unverified.

`python -B -m scripts.axiom.verify out/axiom` matched all 13 study identities including the expected failure. [Axiom evidence](../axiom/reference/studies.csv) covers 623 attempts. The [performance rows](../axiom/reference/resources.csv) show 22,039 and 2,968 ms stepping 9,987 traders for **two** steps and two million-step sparse runs with 25 traders. Compare only like workloads. [Validation](../axiom/VALIDATION.md) retained v7 on liquidity grounds. [Forge](../axiom/VALUATION.md) traded at two against 50 after failure. Those historical outcomes are controls, not event-mode targets.

## Inventory before runtime changes

| Component | Classification | Clock and consequence |
| --- | --- | --- |
| economy/runtime.hpp, world.hpp | Extension | Signed start_time_ns and virtual_time_ns. step adds exactly one billion ns. Manual submits and cancels advance revision without time. Revision, receipt ID, trade ID and time are distinct. |
| runtime step_impl | Replacement in explicit event mode only | Step eligibility and phase use whole elapsed seconds. Participant ID order determines same-step first access. Entire cycle is staged, including close and quote replacement. |
| operations.cpp, conditions.hpp | Adapter | One close per period_steps legacy seconds. A counter-based seeded period block selects demand, outage or expansion. Arrears, wage, input, dividends and failure use the close number. No separate wall timers. |
| disclosure.hpp, mandate.hpp | Extension | Publish step is close plus publication_steps. Feed and processing offsets filter already recorded reports at decision time. An active strategy can see a live quote immediately. |
| participant_strategy.hpp, participant_risk.hpp | Adapter | Noise and taker mix seed, ID and step. Rules return funded limit intents. Pending buys, free cash, inventory and fees derive from the staged live account. Chronos must substitute only delivered projections. |
| exchange_world.cpp, World, MultiInstrumentEngine, matching_engine | Suitable with timestamp adapter | Authoritative admission, price/time priority, reservations, cancellation, buyer fee and bilateral settlement remain one transaction. The engine has sequence and logical counters. The world supplies unsigned transaction ns. Never reinterpret sequence as a timestamp. |
| Exchange receipts, history_export, bar_aggregation, index_history, market_quality | Extension | Lifetime receipts back execution history. Recent trades and minute buckets each retain 1,000 entries per market. The epoch-aligned 60-second bucket uses trade time. A bar can still be open. No participant-facing dissemination queue. |
| checkpoint.cpp, durable_world.cpp, private_storage | Separate event format required | Fixed-step images check elapsed ns divisible by one second and reconcile completed periods. Journal replay uses step repeats and ordered commands, with compaction. No pending network, service, feed or decision state. Preserve all readers and private storage protections. |
| paced_world.cpp, warmup, registry in http_server.cpp | Suitable for legacy only | Host steady clock paces steps and measures elapsed time. Registry instance and revision guard operator mutations. Do not inject event operations through those commands. |
| HTTP, MCP, frontend Sandbox and OperatingEconomy | Adapter required for future integration | Server derives step from elapsed ns. UI labels publications by step. MCP uses steady time for request handling and serializes trade times. Browser request IDs, wall dates, latency measurements and logical revisions are separate domains. Keep large event timestamps as decimal strings. |
| External market data, backtest/replay, strategy, paper trading | Suitable outside event worlds | Provider timestamps, receipt clocks, host deadlines and prior recorded event time belong to their respective data paths. Do not share clocks, histories or accounts. |
| src/axiom, scripts/axiom, AxiomLab | Extension | Sampling, recovery and profile parameters count fixed steps. Native timers measure host work. Archive schema and Python bootstraps remain separate. New experiments need their own version, input log and ordered outcome identity. |
| bench, tests, CI, dependencies, handbook | Further investigation | Engine operation benchmarks do not estimate simulated service delays. Reuse GoogleTest, CTest, nlohmann JSON, native SHA-256 and Python. No new dependency. Retain existing CI platform guards. [Axiom ADR A2](../axiom/DECISIONS.md) requires version isolation. |

## One legacy decision

WorldRuntime validates revision and next clock under its lock. If due, operations close on a copy. Participants in stored order cancel prior automatic orders before reading the latest staged account and live book. Eligible reports alter reference. A strategy computes synchronously. A successful apply_order can reserve, match, transfer cash and units and update receipts, bars and totals before the next participant observes. The runtime swaps the staged exchange and advances clock, journal and revision only after the whole cycle succeeds. This collapses data receipt, computation, transport, service and notification. Reordering the loop would silently change replay.

## Dependency map and risks

1. Reproduce the capacity boundary and compare full pre/post images and restored state. Preserve limits until recovery can account for every receipt.
2. Introduce checked time domains and an ordered event queue. Prove monotonic execution, equal-time causal order, bounded cascades and deterministic restoration. Compare queue structures on identical traces.
3. Add latency streams, exchange transport and a serialized service model around ExchangeWorld. Race submits against cancels. Never reserve in flight or expose a partially settled trade.
4. Deliver immutable sequenced views, statements and private account updates, then connect existing strategies to bounded computation. Earlier observations remain frozen. Reordering may skip intermediate snapshots but cannot regress a delivered view.
5. Record external inputs, replay deterministically and compare event outcomes across restoration, observer settings and worker counts. Preserve historical worker semantics. Test latency-only comparisons and measure host overhead independently.

Acceptance requires an event failure to leave clock, sequence, queue, accounts and receipts unchanged. Time overflow, queue limits and invalid transitions must produce an identifiable error. Equal-time descendants must follow their cause. Ties among simultaneous arrivals need reproducible variation across seeds, with existing exchange priority after admission. Stale beliefs must never override authoritative funding. Bound outstanding work and histories before scaling. Keep operator traces, future actions, seeds and other accounts away from strategies.
