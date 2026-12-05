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
