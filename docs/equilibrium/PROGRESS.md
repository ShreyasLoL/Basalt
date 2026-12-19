# Project Equilibrium

## Genesis audit at 01c7dc8

Scope is the synthetic Sandbox. The existing paper session, market adapters, Laboratory dataset export and MCP boundary stay separate. No external trading client is introduced.

| Area and evidence | Present at baseline | Gap and extension point |
| --- | --- | --- |
| Launch and selection, main_server.cpp and http_server.cpp | Volatile or checkpoint-backed world, scoped registry, five presets, warm-up and seed overrides | Add an opt-in preset via scenario_genesis, retain the ordinary default. |
| Issuance, world.cpp and fees.hpp | Genesis 1 through 6, exact allocations across instruments, signed cash, reserved resources, rounded buyer fees, checked ledger transfers | No funded operations. Use non-trading accounts in this ledger. Validate them at admission and recovery. |
| Execution, exchange_world.cpp and multi_instrument_engine.cpp | Staged copies, price/time matching, protected orders, self-trade prevention, receipts, bilateral fills, live-order and ledger checks | Reconstruction pays only trade counterparties and fee recipients. Interleave corporate closes with fills in execution order. |
| Company observations and index_history.hpp | Sector membership, fixed tick references, execution marks, breadth, indices and history | No production, income, balance sheet, supplier, failure or dividend record. Keep marks separate. |
| runtime.hpp, participant_strategy.hpp and participant_risk.hpp | Stable ID order, one-second steps, intervals and phases, separate observation values, pending orders and fee-aware funding. Noise, reference value, two-sided maker, two-trade momentum, mean reversion and protected liquidity taking | Value uses a configured constant. No earnings stream, household, mandate or report latency. Existing scenarios perturb references, jitter and cadence directly. |
| checkpoint.cpp, durable_world.cpp, paced_world.cpp | Versioned JSON and image checks, journal replay, paused compaction, conditional revisions and atomic replacement. 20,000 journal entries and 100,000 lifetime accepted orders | Preserve old schemas and fixed digests. Bound operating replay separately and reject incompatible images. |
| HTTP snapshot and frontend/src/Sandbox*.tsx | Revision-scoped companies, events, ownership, trades, candles, depth and risk. Exact quantities use strings where needed. | No operating or realized industry flows, visibility windows or cross-seed diagnostics. Extend coherent snapshots, avoid parallel clocks. |
| tests/test_economy.cpp, Genesis process checks, frontend tests and docs/genesis/FINAL_REPORT.md | Prior release reports 407 CTest entries on both Windows compilers and 211 frontend tests, fixed scenario digests, replay and cross-environment checks | Historical evidence only. Need closed-flow tests, malformed images, information timing, actual fills, workstation and run comparisons. |

## Baseline and verification log

Windows Clang Release, existing build-genesis-verify, single invocation of basalt_world_bench 200 1000 100 before changes. After 20 warm-up steps, 200 world steps took 635,563,000 ns with 438 retained executions. 100 snapshots took 7,443,100 ns. 1,000 engine-only pairs took 376,900 ns and 1,000 settled pairs took 84,858,100 ns. These are local wall times, excluding HTTP and disk. Different populations and economic workloads need separate comparisons.

No installed WSL distribution was listed outside the sandbox. Neither Docker nor Podman was on PATH. Linux, Linux TSan, fuzz jobs and cross-OS determinism remain unverified. The outstanding Windows sanitizer suite was restarted on the pre-change build with UBSan halt-on-error, two workers and a 1,800-second per-case ceiling. Results follow when available.

Related specifications are [Genesis invariants](../genesis/ECONOMIC_INVARIANTS.md), [settlement](../genesis/SETTLEMENT_MODEL.md), [persistence](../genesis/PERSISTENCE_AND_RECOVERY.md), [scenarios](../genesis/SCENARIOS.md) and [workstation evidence](../genesis/VISUAL_DIRECTION.md).
