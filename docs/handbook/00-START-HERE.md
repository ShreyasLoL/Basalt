# Learn BASALT by following a trade

After the seven exercises below, continue with [8. Follow money through an operating company](01-OPERATING-ECONOMY.md) for the optional Equilibrium scenarios.

The Axiom chapters build from a household budget to repeatable systems experiments. Read them in sequence or choose the question you want to answer.

9. [Where did the money go?](02-FOLLOW-THE-CASH.md)
10. [How did a buyer and seller create a price?](03-READ-THE-BOOK.md)
11. [Did the trader actually do well?](04-MEASURE-WEALTH.md)
12. [How would you know whether the change helped?](05-EXPERIMENTS.md)
13. [Can someone reproduce your evidence?](06-REPLAY.md)
14. [Which code runs when I place an order?](07-SOURCE-MAP.md)

BASALT runs a local artificial economy. Genesis defines what exists at the opening revision. Participants and manual orders create exchange activity. Market prices are observed when an actual trade commits. The Laboratory can replay finalized synthetic market data in a separate backtest.

Work through the chapters in order. Each exercise points to a test or an observation you can reproduce in a disposable Sandbox world. The [API contract](../genesis/API.md) gives the request bodies and response fields. Use [configuration](../genesis/CONFIGURATION.md) for startup and checkpoint options.

## 1. Issuance, ownership, and financial numbers

Every unit in circulation needs a source and an owner. `GenesisConfig` declares issued cash and units for each instrument. `World::create` builds the accounts, validates IDs and metadata, and requires each sum of allocations to equal the relevant issued supply. Cash and price use integer minor units. Multiplying price by quantity produces notional in minor units. Checked arithmetic rejects values that would overflow.

Follow `World::create`, `World::verify_invariants`, and the [checked arithmetic types](../../include/basalt/common/types.hpp). The runtime shares immutable genesis metadata across staged copies. Every staged world still owns its own mutable balances and reservations. The issuance model is finite and fixed at genesis. It has no subsequent corporate actions or monetary expansion.

**Exercise.** In `EconomyGenesis` tests, reduce one allocation without changing issued supply. Trace the rejection, then restore conservation by reallocating those units to another participant. [Ownership implementation](../../src/economy/world.cpp) · [Economy tests](../../tests/test_economy.cpp)

## 2. Reservations and the order book

A resting order is a commitment of resources. A buy reserves the limit price plus a conservative fee allowance for each unit. A sell reserves units of the selected instrument. Availability subtracts reservations from ownership. A second order can spend only what remains. Cancellation releases the outstanding commitment.

`ExchangeWorld::reservation_for_submission` checks admission. `World::reserve` sets aside funds or units before `MultiInstrumentEngine::submit_order` can match. The engine maintains separate books by instrument and consumes the best opposite price first, in resting order sequence within each price. A protected market order uses immediate-or-cancel with a price limit. It can fill against the book within that bound and cancels its remainder. Public depth is aggregated, and the workstation bounds how many price levels it shows.

**Exercise.** Open a two-participant world. Place a sell for four units, watch the owner's available inventory fall by four, and then cancel it. Follow the same operation through `World::release`. [Exchange](../../src/economy/exchange_world.cpp) · [Matching engine](../../src/core/multi_instrument_engine.cpp) · [Fee bounds](../../include/basalt/economy/fees.hpp)

## 3. Settlement and atomic publication

A fill moves cash from buyer to seller and instrument units from seller to buyer. At zero fees, a four-unit execution at 50 minor units debits the buyer and credits the seller by 200. A buy limit of 60 reserves 240 before matching. On a full fill at 50, the 40-minor-unit price improvement becomes available again. With fees enabled, the exchange transfers the rounded assessment to the configured recipient and releases the excess reservation.

`ExchangeWorld::submit_instrument` stages the reservation, matching, fills, fee transfer, and receipt updates. It publishes the staged state only after all operations succeed. `DurableWorld::submit_instrument` also writes the checkpoint before publishing a confirmed commit. Staging keeps rollback local to the operation. It costs copying and serialization. The alternative of mutating live state would require a reliable reversal for every intermediate operation.

**Exercise.** Read the initial two-order exchange in the startup integration test. Before running it, calculate both cash balances, both asset balances, and the final reservations. After restart, retry an already accepted order and check that the revision and trade count stay fixed. [Settlement path](../../src/economy/exchange_world.cpp) · [Durable publication](../../src/economy/durable_world.cpp) · [Restart integration](../../tests/genesis_startup_check.py)

## 4. Virtual time, decisions, and price discovery

Virtual time lets the simulation reproduce an identical sequence without relying on wall-clock timing. One successful step adds one virtual second. The pacing worker requests steps at a target rate. A committed order adds a revision without advancing the virtual clock. A revision-conditional step checks the caller's observed revision before applying the next tick.

`WorldRuntime::step_impl` walks participants in deterministic order. Their schedule uses interval and phase. Each decision gets an observation of its own available resources and its instrument's live best quotes and recent execution prices. Seed-derived choices use stable numeric inputs. Matching during a tick can affect observations of participants scheduled later in that tick. Strategies are bounded rules. They have access to a limited observation and can produce orders that rest without producing a trade.

**Exercise.** Run a fixed seed twice with the same step sequence and compare resulting receipts and accounts. Then change the seed and identify which decisions can change while conservation still holds. [Step and replay](../../include/basalt/economy/runtime.hpp) · [Pacing worker](../../src/economy/paced_world.cpp) · [Strategies](../../include/basalt/economy/participant_strategy.hpp) · [Scenario inputs](../genesis/SCENARIOS.md)

## 5. Executions, candles, and research

A limit quote expresses willingness to trade. An execution records the price at which cash and units changed hands. The exchange uses committed executions to update one-minute open, high, low, close, and volume. The next virtual minute finalizes the preceding candle. A minute without a trade has no observed candle. Historical capitalization may carry a prior retained close into a later observation and discloses the possibility of stale marks.

The Laboratory baseline reads a world snapshot, exports finalized candles, and runs an SMA crossover against a separate research dataset. Its fills and equity belong to the research run. The execution model and data provenance are visible with the result. Retention bounds limit how far back a chart or export can see.

**Exercise.** Pause a populated world after at least five minutes containing trades. Export the selected instrument's history and run the Laboratory baseline for that instrument. Compare its dataset hash to the export and check that the paused revision is unchanged. [Exchange aggregation](../../src/economy/exchange_world.cpp) · [History export](../../include/basalt/economy/history_export.hpp) · [Laboratory runner](../../src/backtest/sandbox_history.cpp) · [Index methodology](../genesis/INDICES.md)

## 6. Journals and recovery

Recovery needs an initial state and an unambiguous record of later transitions. `WorldJournal` records accepted commands, including runs of consecutive steps, and can start from a validated state image. `CheckpointWriteCache::build` encodes the base and command suffix. `CheckpointStore` writes bounded bytes with a checksum and atomically replaces the persisted file. `load_checkpoint` validates the format and invokes `WorldRuntime::replay`. Replay requires exactly one revision change per command.

A genesis-only journal is compact until commands accumulate. A state image bounds replay work at the cost of a larger payload. Compaction renews the command window. It keeps accepted order receipts, whose lifetime capacity is 100,000. The checksum detects corruption. It does not authenticate the file's origin. Use a private directory and a trusted checkpoint. An uncertain durable replacement requires reopening before further commands.

**Exercise.** Use the checkpoint export from a disposable world and reopen a copy with `basalt_server --sandbox-restore PATH`. Compare its revision, balances, and a known order receipt. Advance one step in each world and compare results. [Checkpoint codec](../../src/economy/checkpoint.cpp) · [Checkpoint store](../../src/persistence/checkpoint.cpp) · [Recovery implementation](../../src/economy/durable_world.cpp)

## 7. HTTP, frontend state, and an end-to-end trace

The browser can lose a response after the server has committed. An accepted order therefore has a stable identifier and a receipt. Scoped requests bind to the selected world route and can include the server instance precondition. The Sandbox frontend tracks world and revision, preserves instrument-specific drafts, and uses subsequent snapshots for positions, reservations, and trades.

1. In the Sandbox order ticket, use the ask as the buy limit and set a unique order ID. Submit through `Sandbox` and `fetchSandbox`.
2. The HTTP order route selects the world, checks the request, and calls `submit_instrument` or `submit_protected`. The runtime stages and commits the exchange transition.
3. The frontend refreshes the world snapshot. Follow the buyer and seller balances, reserved amounts, and committed execution. If the response is ambiguous, the receipt lookup uses the original order and participant IDs.
4. Switch to Laboratory and inspect the same market. The catalog is read separately and the baseline uses a fresh snapshot as research input. Switch back to the paused Sandbox and verify the revision is the same.

**Exercise.** Trace a filled order and a rejected order with the browser's network panel. Compare the response, follow-up snapshot, and receipt. The interfaces are local research controls. Participant IDs identify accounts in the simulation and confer no authentication. Real Markets shows source availability separately. [HTTP routes](../../src/server/http_server.cpp) · [Sandbox workstation](../../frontend/src/Sandbox.tsx) · [Scoped reads and mutations](../../frontend/src/sandboxApi.ts) · [Receipt view](../../frontend/src/SandboxOrderLookup.tsx)
