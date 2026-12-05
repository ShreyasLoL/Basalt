# Architectural debt — preliminary

| Severity | Finding and consequence | Evidence |
|---|---|---|
| High | The default paper runner and legacy order book own different state. A user order cannot be assumed to update portfolio and market-watch prices as a single exchange transaction. | `main_server.cpp`, `platform_runner.hpp`, `simulation_facade.hpp`, `http_server.cpp` |
| High | Matching and one-sided paper accounting do not establish atomic bilateral settlement, reservations across counterparties or conservation of issued cash/assets. | `multi_instrument_engine.hpp`, `ledger.hpp`, `ledger.cpp:197` |
| High | Documented and frontend-consumed v1 surfaces exceed implemented gateway routes; generic 501 can make unavailable features look like a configuration issue. | `http_server.cpp:895`, `frontend/src/store.ts`, `ChartPanel.tsx` |
| Medium | Several clocks/replays and synthetic observations are separate; no evidenced global pause, complete state snapshot or deterministic world scheduler. | `providers.cpp:377`, `backtest.hpp`, `matching_engine.cpp` |
| Medium | Price units are coupled to INR labels on v1 responses and frontend forms; adaptation is required for an independent currency. | `http_server.cpp:420`, `frontend/src/App.tsx` |
| Medium | Single large `App.tsx` houses many workspaces, navigation and interactions; styling has repeated overrides. Modularity and theming need investigation before estimating cost. | `frontend/src/App.tsx`, `frontend/src/styles.css` |
| Medium | Distinct legacy and advanced matching implementations have different feature sets and state. They each have current users/tests and cannot safely be deleted on naming alone. | `matching_engine.cpp`, `multi_instrument_engine.cpp`, `simulation_facade.cpp`, `tests/` |

Circular dependencies, global mutable state, exact reservation edge cases, duplicated implementations beyond the above and complete contract mismatch inventory are not yet verified.
