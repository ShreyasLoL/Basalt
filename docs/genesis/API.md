# Sandbox HTTP API

The local Sandbox API is scoped under `/api/v1/sandbox/worlds/{world_id}`. The active server currently hosts one world; unknown IDs return `WORLD_NOT_FOUND`. This interface is separate from the MCP process-local legacy simulation and from external market providers.

`GET /status` returns schema version 1, environment, world and scenario identity, seed as an exact decimal string, primary instrument ID, revision, virtual time in nanoseconds, participant and instrument counts, order and command capacity, durability, clock mode, speed, pacing error, and supported controls. A manual runtime advertises `STEP`; a paced runtime also advertises `PLAY` and `PAUSE`. This status is read from the serialized runtime without copying market history.

`GET /` at the world path returns the full coherent snapshot: genesis-derived catalog and participant metadata, ownership, primary and additional market books, committed executions and bars, company and sector observations, indices, events and clock state. The `book_depth_limit` specifies the maximum number of aggregated price levels returned per side for each market; working orders are separate. Prices and cash are currency minor units; assets and quantities are whole units. Valuations are marks at the latest committed trade, not guaranteed proceeds. Missing prices and bounded history are explicitly indicated. Large derived values are decimal strings to avoid loss of integer precision.

Each market's `market_totals` reports lifetime committed execution count, quantity, notional in currency minor units, and assessed buyer fees since genesis. Totals include executions no longer retained in the bounded trade window and are reconstructed during journal replay. Each value is an exact unsigned decimal string, or null if that individual total exceeded the supported 64-bit range. Assessed buyer fees include fees credited back to the buyer when that buyer is the configured recipient.

`POST /orders` accepts `participant_id`, globally unique `id`, `side`, `type` (`LIMIT` or `MARKET`), integer `price`, `quantity`, and optional `instrument_id`; omission selects the primary instrument. For `MARKET`, `price` is required and is the maximum buy price or minimum sell price. The order executes immediately against eligible resting orders and cancels any unfilled quantity. A buy reserves the protection price plus the configured fee allowance for the full requested quantity before matching; unused funds or inventory are released. The same ID can be retried only with identical parameters, type and instrument. `GET /orders/{id}?participant_id=...` returns the accepted command. `POST /orders/{id}/cancel` accepts `participant_id`. `POST /step` advances one virtual second while paused. `POST /play` accepts speed 1, 10 or 100; `POST /pause` accepts an empty object. Speeds are targets; pacing accounts for step processing time and yields after overruns instead of executing a catch-up burst. Playback restarts paused after recovery. `observed_speed_milli` is the average number of virtual seconds advanced per wall-clock second since the latest play command, scaled by 1,000; it is null while paused or during the first second of measurement.

Genesis version 6 can configure `buyer_fee_bps` (0–1000) and `fee_recipient_participant_id`. A nonzero fee requires an existing allocated participant account; zero fees require recipient 0. Buyers pay the execution notional multiplied by the rate, rounded up to the next currency minor unit for each execution. The fee transfers to that participant, including when it is also the buyer or seller. Buy reservations include the price plus the per-unit rounded fee for each unit, which covers any split into partial fills. Snapshots expose the policy and each retained trade's `buyer_fee_minor` and recipient as exact decimal strings. Earlier genesis versions remain zero-fee and retain their serialized form.

Mutations use the server's existing host, origin and schema guards. A full command or order history returns a capacity error; playback exposes both `pacing_error` and a human-readable `pacing_error_message` when a step fails; storage failures do not publish staged state. Current retention and durability limits are documented in `IMPLEMENTATION_PROGRESS.md`.

### Valuation freshness

Company and portfolio values continue to use latest committed executions, including older marks. A mark is `STALE` when its age exceeds 300 virtual seconds; exactly 300 seconds is fresh. Company observations include `price_freshness`, `price_age_ns` (an exact decimal string or null), and `price_stale_after_ns`. Portfolios identify held `stale_instruments` and `unknown_age_instruments`; sector and index observations count stale and unknown-age constituent marks. Untraded instruments remain unpriced. These labels describe execution age, not expected liquidity or a guarantee of realizable value.

### Checkpoint encoding

World checkpoints use a checksummed command journal. Schema version 2 encodes consecutive step commands as bounded runs; each step is replayed individually and retains its revision and virtual-time semantics. Schema version 1 remains readable. Consecutive steps also share an in-memory journal entry. The runtime permits at most 100,000 accepted transitions and 20,000 encoded journal entries; recovery still replays every transition, so this does not provide indefinite history or constant-time recovery. Older builds with a 20,000-transition limit cannot open checkpoints that exceed that limit.

### Integrity check

`GET /integrity` runs a coherent, revision-stamped check of issued supply, account and reservation totals, order-book invariants, and correspondence between resting orders and reservations. `ledger_ok` reports ledger checks; `exchange_ok` covers both ledger and exchange consistency. The report describes that revision and may become stale immediately after it is returned.

### Candle intervals

One-minute OHLCV bars contain committed executions only, including `trade_count`. A bar is `finalized` once virtual time enters a later minute; the current-minute bar is active. Intervals without executions are omitted rather than carried forward. Counts and bars are reconstructed during journal replay and remain subject to the documented retention limit.

### Seed selection

For a newly created world, `--sandbox-seed UINT64` selects its deterministic seed (including zero); omitting it uses the scenario default. A checkpoint retains its original seed. If an explicit seed differs from a recovered checkpoint, startup fails without replacing that checkpoint. The status endpoint returns the seed as an exact decimal string.

### Research history export

`GET /markets/{instrument_id}/history.csv` exports retained, finalized one-minute Sandbox execution bars in the HistoryStore integer OHLCV schema. `open_time_ns` is **virtual**, not an exchange or wall-clock timestamp, and has a constant 2 ns offset to satisfy the research runner’s positive-time requirement. Prices are converted exactly from the world's currency minor units to the research scale of 10,000 units per currency unit; nonrepresentable values are rejected. The response includes world revision, instrument, scale, virtual-time basis and a truncation indicator in `X-Basalt-*` headers. Active candles and empty intervals are omitted; if no finalized bars exist the endpoint returns `HISTORY_EMPTY`. The endpoint downloads a file; it does not automatically register a dataset or launch a backtest. Importing this file does not turn Sandbox data into real-market data.

The native `backtest::sandbox_dataset` adapter converts the same finalized export into ordered backtest events. It returns the source world, revision, seed, instrument, currency, truncation flag and SHA-256, and marks each event as synthetic with virtual-time provenance. It does not select splits or supply execution costs and risk settings; callers must configure those explicitly.

### Sandbox baseline experiment

`POST /markets/{instrument_id}/research/baseline` accepts optional integer `fast_period` and `slow_period` values satisfying 1 <= fast < slow <= 1000 (defaults 1 and 2), plus optional `order_quantity` from 1 to 100 (default 1), `slippage_ticks` from 0 to 10 (default 0), `fee_basis_points` from 0 to 1000 (default 0), and `initial_cash_units` from 1 to 1,000,000 (default 1,000), and runs one bounded, in-memory SMA crossover experiment using at least five finalized one-minute Sandbox bars. It uses the final portion as a test split (the strategy is not trained), the selected order size and initial cash, next-bar-open market fills with the selected adverse tick slippage and a synthetic symmetric per-fill fee, and the engine’s default risk limits. Responses identify the source as synthetic virtual time, include dataset and output hashes, the complete engine manifest and its SHA-256, the checked world revision, truncation, assumptions, warnings and actual engine results. Equity points and simulated fills are returned as arrays using decimal strings for virtual nanoseconds, identifiers, prices, quantities and fees; monetary values use `price_scale` research units per currency unit. The fills are backtest outputs, not Sandbox exchange transactions. Runs do not mutate the world or register a dataset, permit only one concurrent run per server, and cannot be interpreted as real-market performance.

Accepted-order lookup also returns `current_status`, `cumulative_filled`, and `observed_revision` from the same locked runtime observation. These lifecycle fields are reconstructed by journal replay; `accepted_revision` still identifies the original command. A cancelled order may have a nonzero cumulative fill; `cancelled_quantity` is the original quantity less cumulative fills for cancelled orders and zero otherwise. The lookup returns `cancellation_reason` as `SELF_TRADE_PREVENTION` or `UNFILLED_IMMEDIATE` when applicable, otherwise null; the reason survives journal replay.

Order lookup also returns `cumulative_buyer_fee_minor` as an exact decimal string. It accumulates fees assessed to that buy order across all of its executions, including those outside the retained trade window, and is zero for sell orders. The value survives cancellation and is reconstructed on replay. If the buyer is the fee recipient, the assessed amount does not imply a net cash transfer.

The world snapshot's `market_breadth` counts companies whose latest committed execution price rose, fell, or remained unchanged compared with their immediately preceding execution. `unavailable` counts companies with fewer than two retained executions. This is an execution-to-execution observation, not a daily or session return. `stale` and `unknown_age` count directional observations whose latest execution is older than five virtual minutes or has an indeterminate age; these are included in the directional counts. All values come from the same snapshot revision.

Each company also exposes `previous_trade_price` and signed `last_trade_change_minor` for the same comparison. Both are null until the company's market has at least two executions; the change is expressed in currency minor units and inherits the latest trade's reported freshness.

Order submission returns `cancellation_reason: "SELF_TRADE_PREVENTION"` when the incoming remainder is cancelled by self-trade prevention, or `"UNFILLED_IMMEDIATE"` when a protected market order has unfilled quantity. The immediate response reports any executed quantity and zero working remainder in either case. Checkpoints containing protected orders use journal schema 3; existing schema 1 and 2 checkpoints continue to load.

Sandbox baseline responses include selected nonannualized test analytics. `value` is a decimal string or null, `status` explains unavailable values, and `amount_research_units` is an exact integer string or null. Annualized metrics and legacy INR-labelled amounts are not exposed for virtual Sandbox data.

Sandbox baseline `dataset_csv` contains the exact finalized virtual-time candle input used in the run; its bytes hash to `dataset_sha256`. The local result JSON export includes this CSV even if the world later advances. Input remains subject to the reported retained-history truncation.

Research result fee and adverse slippage totals are exact research-unit strings. Fees are charged separately; slippage is already included in simulated fill prices.

Research `empty_intervals_between_bars` counts virtual one-minute intervals without executions between the first and last exported candles. Empty minutes are omitted, so the next-bar fill may occur more than one minute later; the count does not cover time outside the exported range.

Mutation bodies reject duplicate object keys with `DUPLICATE_FIELD`, including equivalent escaped key spellings, before commands or research runs are applied.
