# Workstation environment isolation

| Environment | State source | Mutation boundary |
|---|---|---|
| Economy Sandbox | A selected `SandboxRuntime` and its own genesis, ledger, matching engine, and virtual clock | Scoped Sandbox routes address the selected world. Durable checkpoints belong to that world. |
| Real Markets | The platform read model and its paper session | Paper orders and positions use platform accounts. Data Sources exposes provenance and provider availability. |
| Research Laboratory | A captured Sandbox history export or a separate research dataset | Baseline trades occur in a backtest ledger. Saving a result updates the research archive. |

The default local server initializes the Sandbox and a separate deterministic paper fixture. It can start without provider credentials. Its paper market-watch records can be synthetic or lack a source. The workstation displays source and quality separately. [Startup wiring](../../src/server/main_server.cpp) · [Environment navigation](../../frontend/src/App.tsx)

## Address and discovery

An instrument or participant ID has meaning inside its selected world. The URL-safe world route identifies that world on a server. The instance precondition identifies the serving process and changes on restart. Scoped browser requests include it. A mismatched instance prompts rediscovery and requires explicit resubmission of commands. Instance and participant IDs are routing and domain identifiers. The local interface assumes a trusted local operator. [Sandbox HTTP contract](API.md) · [World discovery](../../frontend/src/SandboxWorldSelection.tsx)

Opt-in MCP Sandbox access uses an explicitly configured local port plus the scoped route and instance. Legacy MCP simulation keeps its own state. MCP mutation controls and audit apply to MCP calls. The direct local HTTP API has separate request guards. [MCP implementation](../../src/server/mcp_server.cpp) · [Sandbox routes](../../src/server/http_server.cpp)

## Verification

The Windows startup integration launches default Sandbox with an allowlisted environment and private temporary storage. It compares the paper portfolio and market watch before and after Sandbox advancement and settlement. The registry integration trades in separate worlds, restores a checkpoint, and compares complete Sandbox snapshots around a Laboratory baseline. These checks exercise local process and data isolation. They do not exercise authenticated external data providers. [Startup integration](../../tests/genesis_startup_check.py) · [Registry and Laboratory integration](../../tests/genesis_world_registry_check.py)
