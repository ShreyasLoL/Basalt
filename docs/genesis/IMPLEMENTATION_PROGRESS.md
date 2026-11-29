# Genesis implementation progress

Status: baseline investigation in progress. No economic implementation has been completed or verified.

| Milestone | Status | Evidence / remaining work |
|---|---|---|
| A01 repository baseline | IN PROGRESS | See BASELINE.md; fresh native build, runtime, security and visual checks remain |
| A02–A05 runtime and reusable engine characterization | IN PROGRESS | Preliminary source findings in docs/architecture; verify fresh executable and contracts |
| A06–A10 contracts, invariants, command boundary, numeric policy and migration | NOT STARTED | Depends on validated baseline |
| B–J Genesis through final verification | NOT STARTED | No implementation or acceptance criteria claimed |

No commit has been created for this incomplete baseline.

## Genesis ownership foundation

`basalt_economy` now provides a Sandbox environment identifier and version-1 in-memory genesis validation with explicit fully allocated currency and asset supply, checked arithmetic, and separate participant allocations. `cmake --build build-genesis --target basalt_economy_tests --parallel 4` and `ctest --test-dir build-genesis -R EconomyGenesis --output-on-failure` passed (2 tests). This is a foundation only: reservations, order matching, bilateral settlement, clock, persistence and application interfaces are not implemented. The world is not yet an authoritative running exchange.

## Current continuation: ownership and reservations

- A03–A09 IN PROGRESS: `world.hpp`, `world.cpp` add account totals, available amounts, identified reservations, checked cash/asset transfers, partial release and supply/reservation reconciliation. Committed with this tracker update; see Git history for the commit identifier.
- Verification: `cmake --build build-genesis --target basalt_economy_tests --parallel 4` and `ctest --test-dir build-genesis -R Economy --output-on-failure`: 4/4 passed.
- Limitations: reservation consumption, bilateral settlement, concurrent world access and integration with matching are not yet implemented. World methods are single-threaded and callers must serialize access.

**NEXT ACTION:** Integrate participant-owned limit orders with `MultiInstrumentEngine` and implement a tested transaction boundary that prevents matching mutations without bilateral settlement. Review copy semantics before selecting rollback strategy.

- B05–B07 IN PROGRESS: `World::settle` validates both reservation owners, checked price-times-quantity and recipient bounds before committing a bilateral in-memory fill. Partial fills retain the remaining reservations. This is not yet atomic with exchange matching or persistence and is not thread-safe by itself. `ctest --test-dir build-genesis -R Economy --output-on-failure`: 6/6 passed after rebuilding the economy test target. Commit identifier: see Git history.
- **NEXT ACTION:** Build a transaction boundary around `MultiInstrumentEngine` and accounting, including rollback on rejected settlement, order cancellation and excess reservation release. Do not expose standalone settlement as an exchange API.
