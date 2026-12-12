# Project Genesis architecture

BASALT runs three workstation environments over separate sources of state. Economy Sandbox owns an artificial economy. Real Markets reads the platform's market and paper-account state. Research Laboratory runs experiments against captured datasets. The workstation switches its controls and routes according to the selected environment. [Environment boundaries](ENVIRONMENT_ISOLATION.md)

The Sandbox overview, companies, exchange, ownership, and events views share one selected world and one set of world controls. Company valuations and event states come from the same revision as the rest of the displayed economy. System Monitor reads capacity and capability diagnostics from the lightweight world status used by the control bar. It also displays gateway telemetry under its own heading. [Browser shell](../../frontend/src/App.tsx) · [World controls and diagnostics](../../frontend/src/SandboxControlBar.tsx) · [Visual direction](VISUAL_DIRECTION.md)

```mermaid
flowchart LR
    Sandbox["Economy Sandbox"] --> HTTP["World-scoped HTTP"]
    HTTP --> Registry["World registry"]
    Registry --> Clock["Paced world"]
    Clock --> Runtime["World runtime"]
    Runtime --> Exchange["Exchange world"]
    Exchange --> Book["Multi-instrument matching engine"]
    Exchange --> Ledger["Ownership and reservations"]
    Runtime --> Checkpoint["Durable checkpoint when configured"]
    Runtime --> History["Finalized synthetic candles"]
    History --> Lab["Laboratory backtest"]
    Real["Real Markets"] --> Platform["Platform read model and paper session"]
```

## Ownership of state

- `World` validates genesis, tracks ownership, reserves resources, and moves cash and assets on settlement. [Ledger](../../src/economy/world.cpp)
- `ExchangeWorld` stages matching and settlement, checks the resulting invariants, and publishes a committed order receipt and any executions. It reuses the multi-instrument matching engine. [Exchange](../../src/economy/exchange_world.cpp) · [Matching](../../src/core/multi_instrument_engine.cpp)
- `WorldRuntime` gives accepted transitions a revision and assigns virtual time. It runs scheduled participants and maintains the command journal. [Runtime](../../include/basalt/economy/runtime.hpp)
- `PacedWorld` starts and pauses a single pacing worker. `DurableWorld` wraps runtime mutations with recoverable checkpoint publication. [Pacing](../../src/economy/paced_world.cpp) · [Durable world](../../src/economy/durable_world.cpp)
- The HTTP registry resolves a route to its runtime. The browser uses authoritative snapshots, lightweight status, and scoped observation endpoints. Portfolio displays and order drafts live in the browser. Authoritative balances and reservations live in the ledger. [Routes](../../src/server/http_server.cpp) · [Workbench](../../frontend/src/Sandbox.tsx)

The local server keeps the legacy platform and MCP simulation paths independently available. The optional MCP Sandbox adapter calls the local server on a configured loopback port. For a guided trace from issuance to restart, see the [engineering handbook](../handbook/00-START-HERE.md).
