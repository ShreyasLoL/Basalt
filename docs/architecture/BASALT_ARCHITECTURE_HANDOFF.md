# BASALT architecture handoff — incomplete working draft

**Do not use this draft as an exhaustive external handoff.** It assembles the source-grounded findings gathered so far at `76883efc3aab242843981b3a99640fd85a04c13d`. The requested complete repository investigation, runtime verification, visual audit, interface schemas and 8,000–15,000-word handoff remain unfinished. No tests or browser inspection have been performed. No observed runtime behavior is claimed. Absence statements are provisional, scoped to inspected code.

# BASALT current state — preliminary audit

**Status: incomplete investigation, not an exhaustive architectural audit.** Source inspected at `main`, HEAD `76883efc3aab242843981b3a99640fd85a04c13d`; the working tree had an unrelated modified `.gitignore` and untracked files at the start. Findings below are source observations unless labelled inference. Runtime, UI screenshots, full interface schemas, tests and coverage have not been independently verified. This document must not be treated as a completed audit.

## Architecture and lifecycle

`src/server/main_server.cpp` selects mutually exclusive HTTP and MCP stdio modes. HTTP constructs `PlatformRunner`, runs 12 synthetic cycles synchronously, then constructs `HttpServer` with a pointer to that runner. The server's own `SimulationFacade` encapsulates a separate legacy `MatchingEngine`; see `include/basalt/server/http_server.hpp` and `src/server/simulation_facade.cpp`. The process therefore has at least two independent mutable state domains. MCP creates its own server and reports its market-data and ledger read models unavailable (`src/server/mcp_server.cpp:846`). A shutdown sequence beyond object destruction remains unverified.

```mermaid
flowchart LR
  P[Synthetic provider] --> D[Pipeline and bounded event bus]
  D --> S[Strategy runtime and risk]
  S --> E[Paper execution simulator]
  E --> L[Portfolio ledger]
  L --> H[HTTP v1 read models]
  D --> H
  H --> F[React workstation]
  F -->|legacy REST| G[Simulation facade]
  G --> B[Single-book matching engine]
  M[MCP stdio process] --> MB[Own legacy simulation facade]
  A[Multi-instrument engine library] -. not wired into this HTTP path .-> E
```

The exact wiring of every execution model and alternative application is not fully reviewed. CMake declares C++20 static libraries and executable targets, with pinned FetchContent GoogleTest, cpp-httplib and nlohmann/json; React 19, Zustand, Vite and lightweight-charts are specified in `frontend/package.json`. More inventory is in `SUBSYSTEM_INVENTORY.md`.

## Matching

The legacy `MatchingEngine::submit_order` validates side, type, nonzero bounded quantity and limit price, assigns an order ID and logical sequence/time, calls `OrderBook::match_against_book`, records trades, then rests a remaining limit order or cancels an unfilled market remainder (`src/core/matching_engine.cpp`). `OrderBook::match_against_book` consumes the best opposing level and its front order, fills the minimum remaining quantities and trades at the resting price (`src/core/order_book.cpp:227`). Cancellation uses the book's order lookup. This legacy path has no account identity or self-trade prevention in its order type; history is bounded to 200 (`include/basalt/core/types.hpp`). The mutex in `SimulationFacade` serializes access; it should not be inferred that bare engines are thread-safe.

A distinct `MultiInstrumentEngine` has per-instrument books, globally indexed order IDs, owner fields, IOC/FOK/post-only/stop variants, STP policies, cancel and modify APIs (`include/basalt/core/multi_instrument_engine.hpp`). Decreases at the same price preserve priority, other changes reset it (`src/core/multi_instrument_engine.cpp:352`). It can match without a provider, but is not the engine behind the legacy HTTP facade. Exact failure and atomicity semantics need further review.

## Market data and paper accounting

`DeterministicSyntheticProvider::step` emits quotes independent of the matching book. For instrument ID `id`, tick `t`, per-instrument sequence `s` and seed `seed`, its midpoint-like price is `1,000,000 + (id % 101)*t + (((s % 11 + seed % 11) % 11)-5)*t`; bid and ask are one tick below/above and each size is `10 + s % 90`. The seed selects one of only 11 phases. With a positive base time each cycle advances one second; otherwise it reads wall time (`src/market_data/providers.cpp:317-424`). The server's defaults supply a fixed base (`include/basalt/platform/platform_runner.hpp`). This is an offline quote fixture, not emergent price discovery.

`PlatformRunner` owns provider, pipeline, bus, strategy, risk engine, paper execution simulator and ledger. Its `run` is mutex-protected and synchronous, and drains events into its strategy/execution path (`src/platform/platform_runner.cpp:196, 305-366, 436`). HTTP v1 market watch and snapshot expose that runner's observations, while snapshot depth arrays are empty (`src/server/http_server.cpp:362-420`). Legacy orders alter another book. Thus displayed observations and internal exchange prices can disagree; there is no single authoritative economy price in these paths. CSV/JSONL replay and diagnostic-only Upstox/Fyers classes exist (`include/basalt/market_data/providers.hpp`). The precise historical-bar implementation and trade-to-candle capability remain unverified.

`PortfolioLedger` stores accounts and positions keyed by account/instrument, applies fills, records cash/contra journal entries and supports reconciliation (`include/basalt/trading/ledger.hpp`; `src/trading/ledger.cpp:197, 423`). Account creation sets cash directly from initial cash (`src/trading/ledger.cpp:103-107`), with no evidenced issuance authority. The journal records balancing contra entries for a single paper fill, but does not establish two-party atomic settlement or conserved system-wide asset supply. `PlatformRunner` defaults to one account and a conservative quote execution configuration (`include/basalt/platform/platform_runner.hpp`; `include/basalt/trading/types.hpp`). No general transfer or issuance API appears in the ledger public interface. This is a useful paper-accounting foundation, not yet evidenced as an economy ledger.

## Interfaces and gaps

The gateway explicitly returns 501 for `/api/v1/stream`; its message says the cpp-httplib gateway has no WebSocket upgrade support. An unmatched `/api/v1` request falls through to a generic 501 `NOT_IMPLEMENTED` handler (`src/server/http_server.cpp:594, 895-903`). There are no explicit registered handlers for strategies, datasets, bars or data-sources in this server source, explaining those 501s. This is a source-derived explanation, not a claim about a previously observed process binary. The React client has adapters for those routes and handles unavailable optional resources (`frontend/src/store.ts`, `frontend/src/App.tsx`, `frontend/src/ChartPanel.tsx`). V1 order submission is also not among the registered routes; legacy `/api/orders` is separate. The health response declares WebSocket unavailable (`src/server/http_server.cpp:347-358`).

`HttpServer::register_routes` uses an eight-worker thread pool, bounds request payloads, and applies Host/Origin and content-type checks (`src/server/http_server.cpp:270-320`; `src/server/request_guard.cpp`). These are local gateway security measures, not proof of user authentication or multi-tenant isolation. Full route schemas and MCP tool validation require further audit.

## Persistence and replay

Versioned event frames have CRC32, increasing sequence validation, recovery and truncation of invalid trailing data (`src/persistence/event_log.cpp`). Checkpoints contain an opaque state blob/hash and checksum (`include/basalt/persistence/checkpoint.hpp`; `src/persistence/checkpoint.cpp`). Storage helpers flush files and use replacement (`src/persistence/storage_io.cpp`); catalog JSON has schema and migration checksum (`src/persistence/catalog.cpp`). `PortfolioLedger::restore` replays its own account/fill events, but this does not demonstrate world, strategy, provider, RNG, book and scheduler restoration together. Backtest `ReplayController` has play, pause, speed and checkpoint callbacks (`include/basalt/backtest/backtest.hpp`); it is not a universal world clock. Confirm exact durability and failure atomicity per platform before relying on these components.

## Limits and next work

No source files were changed for this investigation. No executable, tests, browser, screenshots or coverage tool were run. No historical runtime logs were available. Full source-by-source inspection, interface schemas, exact historical bars, fee/reservation semantics, environment isolation, dependency cycles and individual workspace states remain outstanding. The companion files are partial working notes. The required handoff is not yet suitable to give an external engineer as a complete representation of the repository.

# Runtime data flow — preliminary

The source-derived startup and main flow are described in BASALT_CURRENT_STATE.md. These diagrams are descriptive, not proposed architecture.

```mermaid
flowchart TB
  Main[main_server] -->|HTTP| Runner[PlatformRunner]
  Main -->|HTTP| Gateway[HttpServer]
  Main -->|--mcp-stdio| MCP[McpServer, separate mode]
  Runner --> Provider[Synthetic provider]
  Provider --> Pipeline[Normalize and validate]
  Pipeline --> Bus[Bounded bus]
  Bus --> Strategy[Strategy and risk]
  Strategy --> Paper[Paper execution]
  Paper --> Ledger[Ledger]
  Gateway --> Runner
  Gateway --> Facade[Separate SimulationFacade]
  Facade --> Book[Legacy single book]
  MCP --> OwnBook[Own simulation facade]
```

```mermaid
flowchart LR
  F[Frontend React] --> Store[Zustand store]
  Store --> API[REST adapters]
  API --> Watch[v1 market watch / snapshots]
  API --> P[v1 portfolio / risk / fills]
  API --> Legacy[legacy state / order commands]
  Store -. optional stream .-> WS[501 stream unavailable]
  Chart[ChartPanel] --> Bars[v1 bars: unmatched 501]
```

```mermaid
flowchart LR
  Owner1[PlatformRunner mutex] --> P[Provider, pipeline, strategy, risk, paper ledger]
  Owner2[SimulationFacade mutex] --> M[Legacy matching engine and book]
  Owner3[MCP process] --> N[Own facade and kill switch]
  X[MultiInstrumentEngine instance] --> Y[Own per-instrument books]
```

```mermaid
flowchart LR
  Ledger -->|optional sink| Events[Versioned CRC event log]
  Events --> Restore[Ledger restore / replay]
  Checkpoint[Opaque checkpoint state + checksum] --> Replay[Replay callback]
  Catalog[Versioned catalog JSON] --> History[Historical storage]
```

Persistence edges indicate available library interfaces, not that the default HTTP runner persists a complete session. Event ordering, shutdown behavior and failure recovery need further examination. See `src/platform/platform_runner.cpp`, `src/server/http_server.cpp`, `src/server/simulation_facade.cpp`, `src/persistence/` and `frontend/src/`.

## Library dependencies (declared, simplified)

```mermaid
flowchart TD
  Platform --> Strategy
  Platform --> Trading
  Platform --> MarketData
  Trading --> Core
  Trading --> MarketData
  Trading --> Persistence
  Strategy --> Trading
  Backtest --> Strategy
  Server --> Platform
  Server --> Core
```

This is a simplified dependency view, not a complete CMake link graph. Verify exact public/private CMake edges before build changes (`CMakeLists.txt`).

# Subsystem inventory — preliminary

Scope and evidence limitations: see BASALT_CURRENT_STATE.md. Counts below are nonblank lines measured with PowerShell `Get-Content | Measure-Object -Line` over Git-tracked source files, not coverage or total physical lines. Generated/build/vendor trees excluded. No tests run.

| Subsystem | Approximate lines | Evidence and responsibility |
|---|---:|---|
| `src/core` | 1,658 | Legacy and advanced order matching; map/list, arena and vector books; `include/basalt/core` |
| `src/market_data` | 1,323 | Providers, instrument master, pipeline and event bus |
| `src/persistence` | 938 | Frames, checkpoint, replay, catalog and history |
| `src/trading` | 1,529 | Risk, execution and portfolio ledger |
| `src/strategy` | 1,058 | Indicators, runtime and built-in strategies |
| `src/backtest` | 1,573 | Replay, backtesting, analytics |
| `src/platform` | 505 | Synchronous synthetic paper runner |
| `src/server` | 2,336 | HTTP, MCP, facade and validation |
| `src/bench` | 850 | Benchmarks and workloads |
| `include/basalt` | 3,155 | Public C++ headers |
| `frontend/src` | 3,972 | React/TypeScript workstation |
| `tests` | ~5,000 | Twelve C++ files; 182 `TEST`/`TEST_F` declarations. React tests separately |

CMake targets include `basalt_server`, `basalt_bench`, `basalt_demo`, `basalt_portfolio_backtest_demo`, `basalt_spsc_ring_benchmark`, test executables and optional fuzzers (`CMakeLists.txt`). Frontend scripts build/typecheck/test using TypeScript, Vite and Vitest (`frontend/package.json`). FetchContent pins GoogleTest, cpp-httplib and nlohmann/json. `web/` is the legacy UI; `HttpServer::ui_html` selects built frontend when configured, else searches for legacy HTML, else embedded legacy (`src/server/http_server.cpp:244`). `build*` directories are build outputs, `dependencies` and `kraken` were not audited as production components. Existing `docs/*.seed.md` are seed documents; documentation accuracy has not been systematically verified. `docs/API_SPEC.md` describes a wider interface than routes implemented in the currently inspected gateway, so route declarations alone are not availability evidence.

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

# Economy migration proposal — preliminary

These are proposals inferred from inspected source, not existing functionality. Further audit and invariant testing are prerequisites for design commitment.

1. Preserve and characterize current REST/MCP, synthetic paper runner and legacy behavior with integration tests. Define environment and price provenance in contracts before routing new state.
2. Build a small isolated world aggregate with one integer currency, two participants, one fictional instrument and explicit genesis issuance. Give it a single ordered simulation clock and deterministic command/event sequence.
3. Adapt `MultiInstrumentEngine` behind a world-owned command boundary. Reserve buyer cash and seller inventory before matching, atomically settle both sides and fees, release reservations on cancel/fill, and reject any transition that violates cash or asset conservation. The engine currently exposes matching, not this settlement guarantee.
4. Derive quote/depth/trade observations and time-bucketed candles from committed internal executions. Make observation provenance explicit; keep real-market data and its pricing separate.
5. Introduce a deterministic participant scheduler with two simple strategies that submit real orders through the same risk and settlement boundary. Reuse strategy interfaces where they fit; do not confuse the existing synthetic quote generator with a market participant.
6. Persist a versioned genesis, accepted commands/events and coherent snapshots including book, accounts, clock, scheduler and random state. Test crash boundaries and restore equality, not just serialization of individual subsystems.
7. Expose environment/session identifiers end to end and adapt the workstation. Preserve research and real-market workflows as separate operating modes; only share UI/read-model pieces whose units and provenance are explicit.

The matching core, fixed-width types, instrument catalog, risk checks, strategy interfaces, bounded event bus, persistence primitives and chart components may be reusable after testing; none is asserted reusable unchanged without integration review. Corporate production, banking, monetary policy, blockchains, DEXs and distributed execution should wait until local ownership, conservation and deterministic event boundaries are proven. Their eventual integration benefits from stable participant, asset, command and settlement boundaries, but no framework for them is required now.


## Open questions and verification backlog

- Inspect all production and test source, CMake edges and existing documents systematically; classify each document against current source.
- Enumerate every HTTP and MCP schema, validation and security boundary, including exact request and error semantics; run against a known built revision and configuration.
- Trace every execution model, fee and reservation edge case, persistence durability/recovery path and historic bar implementation. Verify whether any execution-to-bar adapter exists before concluding it is absent.
- Establish deterministic replay scope, ordering, RNG and serialization at each subsystem and failure boundary. Test multi-instance isolation and concurrent access.
- Run appropriate tests and quantify coverage. Inspect rendered workspaces and capture requested screenshots in a local browser. Determine actual served frontend asset and backend mode.
- Audit existing files and runtime behavior for additional participants, event models, supply tracking, datasets and real-provider code before treating provisional missing classifications as conclusive.
- Validate currency precision and overflow constraints, conservation invariants, transaction semantics and crash consistency for a proposed bilateral settlement boundary.
- Resolve product questions: monetary issuance authority, short selling, participant identity, fee recipient, simulation reset and environment isolation, and whether historical bars must include zero-trade intervals.
