# BASALT API v1 Contract

The bundled server binds to loopback by default. Its platform reads use versioned JSON and expose a simulated paper session. Check the resource lists below before implementing a client. Legacy routes, Sandbox commands and Chronos runs have separate request formats and state.

## Paper trading availability

Check `GET /api/v1/health` before offering paper account changes. The bundled server returns `paper_trading_writable: false`. Portfolio, risk, and instrument snapshots are read models. The documented v1 order and kill-switch writes below return HTTP 501 in this build. The legacy `/api/orders` book and the Sandbox exchange each own separate state. Neither is a fallback destination for a v1 command.

## Bundled platform reads

The desktop starts with `GET /api/v1/health`. The bundled server calls `PlatformRunner::run(12)` during startup. A connected synthetic provider and a strategy in the `RUNNING` lifecycle state describe that in-memory session. Reading them does not advance simulated time or start a live feed.

| Method/path | What this server returns |
|---|---|
| GET /api/v1/health | Process state, version, uptime, storage and feature flags. |
| GET /api/v1/data-sources | `providers` with ID, name, connection state, source type, quality and subscription count. No credentials. |
| GET /api/v1/strategies | `strategies` with ID, name, version and lifecycle state. `lastSignal` and `error` are null. Parameters and exception text stay private. |
| GET /api/v1/market/watch | Latest instrument quotes with source, quality, receive time and event time. |
| GET /api/v1/instruments/{id} | Instrument metadata, tick and lot sizes, sessions and provider mappings. |
| GET /api/v1/instruments/{id}/snapshot?depth=20 | Top of book, sequence and recent fills. Depth accepts 1–200. Depth levels and resting orders are empty for this provider. |
| GET /api/v1/trades?instrument_id=&limit= | Recent paper executions. The optional limit defaults to 100 and accepts 1–200. |
| GET /api/v1/portfolio/{account_id} | Cash, positions, fees and P&L. Equity can be null when marks are missing. |
| GET /api/v1/risk/{account_id} | Limits, kill-switch state and up to 100 recent rejections. Unavailable utilization is null. |
| GET /api/v1/system/metrics | Queue, drop and pipeline counters. The bundled session returns an empty stage list and a null event rate. |

An unmounted platform returns HTTP 503 `PLATFORM_UNAVAILABLE` for inventory requests. This differs from an empty catalog on a working platform. The desktop rejects repeated catalog IDs and portfolio responses that identify a different account.

### Optional gateway features

Each flag below is false on the bundled server. An external v1 server can advertise support with a boolean true. Older servers that omit a flag retain the existing request path. Explicit false suppresses the corresponding UI request.

| Health field | Desktop behavior when false |
|---|---|
| `strategy_commands_available` | Strategy metadata stays visible in read-only mode. |
| `market_replay_available` | Market Replay links to Chronos for simulated experiments. Opening the page starts no run. |
| `backtests_available` | The desktop skips the dataset catalog, queue and run lookup. Sandbox research still uses its own history and saved baselines. |
| `historical_bars_available` | The chart skips requests for historical bars. Current quotes remain available. |

### Extended gateway contract

The following resources require a different gateway implementation. The bundled v1 fallback returns HTTP 501 for unsupported requests. The desktop runs local benchmarks through `POST /api/benchmark`, documented below.

| Method/path | Contract |
|---|---|
| GET /api/v1/datasets | Available dataset IDs, labels, sources, license terms, ranges and hashes. |
| GET /api/v1/instruments/{id}/bars | Price bars for a requested interval and limit. |
| GET /api/v1/order-books/{id}?depth=20 | Internal simulated CLOB snapshot only; external provider depth is separately labeled. |
| POST /api/v1/orders | Create paper order intent; fields: request_id, account_id, instrument_id, strategy_id?, side, type, time_in_force, limit_price_micro?, stop_price_micro?, quantity, execution_model. Returns accepted/rejected plus typed risk report and order ID. |
| DELETE /api/v1/orders/{id} | Cancel paper order, idempotent cancellation result. |
| PATCH /api/v1/orders/{id} | Modify paper order under priority rules; return new priority sequence when lost. |
| GET /api/v1/orders?account_id= | Open and recent paper orders. |
| POST /api/v1/strategies | Validate and create a strategy config; no implicit start. |
| POST /api/v1/strategies/{id}/commands | configure/validate/start/pause/resume/stop; runtime enforces legal transitions. |
| POST /api/v1/backtests | Bounded dataset range, strategy version, account seed, costs, execution model, split config and reproducibility metadata. |
| GET /api/v1/backtests/{id} | Run status, manifest, metrics, equity/drawdown points and warnings. |
| POST /api/v1/replay/{session}/commands | play, pause, step, seek and speed with event-sequence positions; bounded speeds only. |
| POST /api/v1/benchmarks | Workload ID, operation count and implementation set. Hard cap from validated config. |

Legacy /api/state, /api/orders, /api/reset, /api/sim/step and /api/benchmark stay available during migration. /api/seed and /api/simulate are compatibility aliases only if explicitly implemented and tested; the Phase 0 server has no such routes. The old reset body seed_demo=true and sim/step count are documented in docs/documents.md.

### Transport rules enforced by the current gateway

These apply to the implemented legacy routes, the UI and static assets (see docs/SECURITY.md for the full table):

- `Host` must be the loopback authority for the listening port (`127.0.0.1:<port>`, `localhost:<port>`, `[::1]:<port>`); otherwise 403 `{"error":"FORBIDDEN_HOST","code":"FORBIDDEN_HOST","message":...}`.
- If `Origin` is sent it must be a loopback origin for the listening port or an exact origin in `BASALT_CORS_ALLOWED_ORIGINS`; otherwise 403 `FORBIDDEN_ORIGIN`. The setting accepts comma-separated `http(s)://host[:port]` origins without paths or wildcards. The default is an empty explicit allowlist. Allowed origins are echoed in `Access-Control-Allow-Origin` (never `*`).
- POST and DELETE (and PUT/PATCH if added) require `Content-Type: application/json`, optionally with one UTF-8 charset parameter; malformed or unsupported parameters return 415 `UNSUPPORTED_MEDIA_TYPE`. This includes bodiless calls such as `DELETE /api/orders/{id}`. Repeated Host, Origin, Content-Type, Content-Length or Transfer-Encoding headers return 400.
- `OPTIONS /api/*` answers 204 with method/header allowances only for an accepted origin. Allowed methods are GET, POST, PUT, PATCH, DELETE and OPTIONS; allowed headers are Content-Type, X-Request-ID and Idempotency-Key.
- `POST /api/benchmark` `order_count` must be an integer 1–10,000 (default 10,000); anything else is 400.
- Routes register only their intended methods. Unsupported method/path combinations return 404 after the same Host/Origin guard; the explicit `/api/v1/*` fallback returns 501 for its registered verbs, and OPTIONS is reserved for guarded preflight responses.

### Legacy mutation request schemas

Legacy mutation bodies must be JSON objects, are limited to 16 nested levels, and reject unknown keys, `null` for typed fields, wrong scalar types and out-of-range numbers with 400. Parse errors return a fixed safe message. `DELETE /api/orders/{id}` accepts no request body.

| Route | Accepted fields | Required and bounds |
|---|---|---|
| `POST /api/orders` | `id`, `side`, `type`, `price`, `quantity` | `side` is BUY/SELL; `type` is LIMIT/MARKET; quantity is an integer 1–1,000,000,000. LIMIT requires integer price 1–1,000,000,000,000. Optional `id` is an unsigned integer (0 requests auto-assignment). MARKET accepts omitted price or integer 0. |
| `POST /api/sim/step` | `count` | Optional integer 1–500, default 1. Out-of-range values are rejected rather than clamped. An empty body remains accepted. |
| `POST /api/reset` | `seed_demo` | Optional boolean, default false. An empty body remains accepted. |
| `POST /api/benchmark` | `profile`, `order_count`, `compare_baseline` | Optional supported workload ID or ALL; integer order_count 1–10,000 (default 10,000); optional boolean compare_baseline (default true). Inputs are fully validated before benchmark admission. |

### Reading benchmark results

`POST /api/benchmark` returns a `results` array. Book workloads run the standard and arena implementations. Enabling `compare_baseline` adds a vector reference implementation. `MARKET_DATA_BURST` and `SLOW_CONSUMER` each run the event bus alone. `ALL` applies the count separately to each profile.

For `BoundedMarketEventBus`, `orders_processed` counts attempted events for compatibility. Throughput includes dropped attempts. Compare `events_accepted`, `events_dropped` and `queue_high_water` before interpreting the rate. For example, a slow consumer with 100 attempts accepts 64 events and drops 36. Older responses without these counters have unknown delivery counts.

## WebSocket v1

The protocol contract below is not currently served by the bundled `cpp-httplib` version: it has no WebSocket upgrade handler. `GET /api/v1/health` reports `websocket_available: false`; `/api/v1/stream` returns a schema-versioned 501 `STREAM_UNAVAILABLE` error. The frontend therefore skips reconnect attempts. A real upgrade and streamed frame remain deferred until the gateway uses a WebSocket-capable transport.

Upgrade path /api/v1/stream. Client sends a bounded subscribe frame with request_id, instrument IDs, channel names and optional last_event_seq. Server validates authorization/origin policy, caps subscriptions, returns subscribed or error, then streams frames:

~~~json
{"schema_version":1,"type":"quote","event_seq":42,"instrument_id":1,"event_time_ns":0,"receive_time_ns":0,"source":"SYNTHETIC","quality":"OK","payload":{"last_price_micro":0,"bid_micro":null,"ask_micro":null}}
~~~

Supported frame types: tick, quote, ohlc, depth, execution, order, position, signal, feed_status, system_metrics, replay_gap, heartbeat, error. All frames carry event_seq, source and quality when market-derived. Missing fields are null. Reconnect requests resume from last_event_seq; if durable retention cannot satisfy it, server sends replay_gap and the client refreshes a snapshot. Quotes may be coalesced; executions, order/position transitions and feed faults are never coalesced. Server sends heartbeat and closes idle/over-limit clients. Browser updates are throttled outside React render loops.

## Error codes and bounds

Stable codes include INVALID_ARGUMENT, UNKNOWN_INSTRUMENT, STALE_MARKET_DATA, RISK_REJECTED, KILL_SWITCH_ACTIVE, ORDER_NOT_FOUND, DUPLICATE_REQUEST, RATE_LIMITED, DATA_UNAVAILABLE, REPLAY_GAP, NOT_IMPLEMENTED, PLATFORM_UNAVAILABLE, STREAM_UNAVAILABLE and INTERNAL_ERROR. Internal benchmark failures return a fixed `INTERNAL_ERROR` message; bounded diagnostics are written to the local server log. The response includes a safe human message and structured nonsecret details. JSON size, WS frame, subscriptions, history span, benchmark count and replay speed have configured finite maxima. Mutation rate limiting is per local client/session.
