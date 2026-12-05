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
