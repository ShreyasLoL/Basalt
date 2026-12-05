# Economy readiness — preliminary

Classification is a conservative inference from the inspected interfaces, not proof that every file has been reviewed. Evidence and caveats: BASALT_CURRENT_STATE.md.

| Capability | Classification | Source-grounded reason |
|---|---|---|
| Fictional currency | PARTIALLY IMPLEMENTED | Instrument currency is metadata; HTTP labels prices MICRO_INR (`http_server.cpp`); no independent monetary authority established |
| Explicit money supply | MISSING | `PortfolioLedger::create_account` assigns initial cash independently (`ledger.cpp:103`) |
| Fictional companies / sectors / corporate balance sheets | MISSING | No such model established by inspected domain interfaces; full repository verification pending |
| Asset issuance / outstanding supply | MISSING | No issuance or supply operation in `ledger.hpp` |
| Fundamental resources | MISSING | No resource model established by inspected interfaces |
| Independent participant accounts | REUSABLE FOUNDATION EXISTS | Ledger keys multiple accounts, advanced orders have account/participant identity; no integrated two-sided settlement |
| Autonomous participants | REUSABLE FOUNDATION EXISTS | `IStrategy` and strategy runtime generate signals; demo uses one runner account |
| Deterministic simulation clock | PARTIALLY IMPLEMENTED | Logical matching time, fixed-base synthetic time and replay clock exist independently |
| Economic events / scenarios | MISSING | No integrated world event or scenario engine established |
| Emergent market prices / internal order flow | REUSABLE FOUNDATION EXISTS | Engines match orders, but default displayed synthetic prices are independently generated |
| Trade-derived historical candles | MISSING | No connected execution-to-bars path established; historical implementation still needs full review |
| Economic indices | MISSING | No world index model established |
| Persistent world state / snapshots | REUSABLE FOUNDATION EXISTS | CRC log and opaque checkpoints, without demonstrated complete world serialization |
| External trading agents | REUSABLE FOUNDATION EXISTS | MCP and HTTP exist; connected multi-participant economy interface absent |

Missing classifications are provisional: they assert no implementation was found in the inspected paths, not an exhaustive proof of absence. Synthetic quote generation is offline and deterministic for fixed base and sequence; this is not full-world reproducibility. `ReplayController` controls its replay, not the HTTP process as a whole.
