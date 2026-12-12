# Genesis security verification

The local Sandbox assumes a trusted local operator. World routes, participant IDs and server-instance preconditions identify requests and state. Participant IDs carry no authorization. The HTTP request guard checks loopback authorities, allowed origins and applicable media types. Instance checks reject stale commands before mutation. Research and export routes apply their own size and concurrency bounds. [HTTP guard](../../src/server/request_guard.cpp) · [Sandbox routes](../../src/server/http_server.cpp)

## Trust boundaries

- **HTTP.** Local Host and Origin rules apply across versioned endpoints. Request validation bounds input and rejects duplicate decoded object keys. A stale instance should trigger discovery, followed by a user decision about submitting a fresh command.
- **Storage.** The default store verifies a private directory. Durable worlds lock the checkpoint path and stage replacement. Checkpoint checksums detect corruption. Explicit paths must stay in trusted directories. [Persistence](PERSISTENCE_AND_RECOVERY.md)
- **Imports.** Uploaded genesis and history have bounded transfer state. Their hashes verify submitted bytes. Imported source identities are claims. Research execution uses a separate ledger. [Provenance](MARKET_DATA_PROVENANCE.md)
- **MCP.** The optional Sandbox adapter connects to the explicit IPv4 loopback port. Its mutation paths use MCP admission, instance scoping, audit, and kill-switch rules. Direct HTTP has its own guards. [Environment isolation](ENVIRONMENT_ISOLATION.md)

## Regression evidence

The HTTP suites exercise host and origin enforcement, request limits, duplicate fields, instance mismatch, and scoped settlement. The MCP suite exercises bounded frame parsing, exact IDs, configured loopback targeting, redaction, and kill-switch persistence. The startup and registry tests run against a built server with disposable storage and cover checkpoint corruption, lock contention, and world isolation. The local dependency verifier checks FetchContent pins and the committed CycloneDX manifest. Registry advisories and history secret scanning are separate CI jobs. [HTTP tests](../../tests/test_http_server.cpp) · [MCP tests](../../tests/test_mcp.cpp) · [Process verification](../TESTING.md) · [CI configuration](../../.github/workflows/ci.yml)

The npm registry audit found a high-severity advisory in jsdom's transitive development dependency `ws`. The lockfile now resolves `ws` 8.23.2, which cleared the audit. The regenerated CycloneDX manifest passed pin and manifest verification. All 211 frontend tests, typechecking, and the production build passed after the update. [Upstream advisory](https://github.com/advisories/GHSA-37g9-w4hg-h9qr)
