# Genesis implementation progress

**NEXT ACTION:** Add a synchronized runtime and world-scoped HTTP read/command interfaces to expose the staged exchange. Before exposing it, test injected settlement failure and cross-check book orders against reservations; then add virtual time, trade history and persistence. Do not call the current library a complete Sandbox.

| Milestones | Status | Evidence and limitations |
|---|---|---|
| Baseline | IN PROGRESS | `BASELINE.md` records fresh native and frontend results; browser and security work remains. Commits `df51f65`, `8d052c2`. |
| A01–A09 | IN PROGRESS | Genesis and ownership in `world.hpp` / `world.cpp`, commits `8d052c2`, `06d4be6`. Checked allocation, transfers, reservations and conservation. Reservation consumption exists through settlement. Full numeric and lifecycle coverage remains. |
| B01–B08 | IN PROGRESS | `exchange_world.hpp` / `exchange_world.cpp`: limit order admission, staging copies of ownership and advanced engine, partial and multi-counterparty bilateral settlement, price improvement, cancellation and cancel-newest STP. Commit containing this tracker update; use Git history for ID. `947f9ca` makes engine copies rebuild iterator indexes. No fees, market orders, persistence, concurrent interface or failure injection yet. |
| C–J | NOT STARTED | No clock, application integration, participants, historical market observations, recovery or visual transformation claimed. |

Verification: after building `basalt_economy_tests`, `ctest --test-dir build-genesis -R Economy --output-on-failure` passed 9/9. `ctest --test-dir build-genesis -R MultiInstrumentEngine --output-on-failure` passed 10/10 after the copy change. The state-copy transaction is an in-process, single-threaded guarantee only; it is not durable and has a 10,000 unique-order limit. Unsupported order types are rejected by omission from the interface. Existing legacy runtimes remain separate.

D03 IN PROGRESS: `ExchangeWorld::recent_trades` returns up to 1,000 committed executions in order; history is staged with settlement, bounded and currently volatile. Rejected duplicate commands do not append history. Economy suite: 9/9 passed. NEXT ACTION: provide synchronized, world-scoped runtime snapshots and command admission; add persistent history and virtual timestamps before claiming replay or candles.

C01/C03/C09 IN PROGRESS: `economy/runtime.hpp` owns and serializes one exchange, returns value snapshots with accepted-command revisions, and rejects commands if the revision space is exhausted. Concurrent reservation test plus economy suite: 10/10 passed. Revision is local and volatile; lifecycle, world-ID validation at transport boundaries, persistence and application wiring remain. NEXT ACTION: expose world-scoped HTTP snapshot and limit-order commands with existing request guards and explicit isolation from legacy state.

G02 IN PROGRESS: `GET /api/v1/sandbox/worlds/{world_id}` exposes a coherent, explicitly volatile Sandbox snapshot (accounts, depth, committed trades and revision). `main_server.cpp` creates a separate two-participant genesis world. Existing paper and legacy state remain separate; HTTP order admission, persistence, lifecycle and a default frontend are not connected. Fresh server and HTTP tests built; `ctest --test-dir build-genesis -R 'HttpServerTest|Economy' --output-on-failure` outside the sandbox passed 28/28. NEXT ACTION: add guarded, strictly validated world-scoped order/cancel commands and exercise settlement over HTTP.
