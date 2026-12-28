# Which code runs when I place an order?

Start with a question you can answer on paper. A buyer has 1,000 cash. A seller owns 10 shares. If three shares trade at 80 each, which balances change? Then ask a harder question. How much can each person still offer on another order?

## Read one test before opening the server

In [test_economy.cpp](../../tests/test_economy.cpp), find `EconomySettlement.PartialFillsTransferBothSidesAndRetainReservations`. It calls the ownership layer directly, so you can ignore networking, matching and simulation time during your first pass. This example has no fees.

| Action | Buyer cash | Cash held for order | Buyer shares | Seller cash | Seller shares | Shares held for order |
|---|---:|---:|---:|---:|---:|---:|
| Opening allocation | 1,000 | 0 | 0 | 0 | 10 | 0 |
| Reserve 800 cash and 8 shares | 1,000 | 800 | 0 | 0 | 10 | 8 |
| Trade 3 at 80 | 760 | 560 | 3 | 240 | 7 | 5 |
| Trade 5 at 100 | 260 | 60 | 8 | 740 | 2 | 0 |
| Release the remaining cash | 260 | 0 | 8 | 740 | 2 | 0 |

After the first trade the buyer can spend 200 elsewhere. The seller can offer two more shares. Held amounts are already included in the totals. Adding them again would count the same money or shares twice.

Open [world.cpp](../../src/economy/world.cpp) and follow `reserve`, `settle`, `release` and `verify_invariants`. Next, read `EconomySettlement.RejectionCannotPartiallyMoveOwnership`. Why must the seller still own all 10 shares after the buyer tries to spend 101 against a reservation of 100?

## Walk back up to the desktop

The example above calls settlement explicitly. A real Sandbox order goes through several more decisions before any cash changes hands.

1. [navigation.ts](../../frontend/src/navigation.ts) turns a URL into a workspace and operating environment. [App.tsx](../../frontend/src/App.tsx) chooses the screen. Find `Sandbox Exchange` in both.
2. [Sandbox.tsx](../../frontend/src/Sandbox.tsx) builds a request with a participant, order ID, side, quantity and price. [sandboxApi.ts](../../frontend/src/sandboxApi.ts) carries the world instance identity. A restored world can reuse a route, so matching the route alone is insufficient.
3. In [http_server.cpp](../../src/server/http_server.cpp), start at `register_routes`. Follow `register_sandbox_command_routes` for writes. Look for the request guard, world selection and input checks before following the command. The desktop reads the new balances through [sandbox_read_routes.cpp](../../src/server/sandbox_read_routes.cpp). To find the trades behind a balance, follow the participant execution route in [sandbox_history_routes.cpp](../../src/server/sandbox_history_routes.cpp).
4. [main_server.cpp](../../src/server/main_server.cpp) shows which runtime the server received. The pacing layer coordinates commands with the running world. For a saved world, follow `DurableWorld::submit_instrument` in [durable_world.cpp](../../src/economy/durable_world.cpp). Pay attention to when a staged change becomes visible.
5. [exchange_world.cpp](../../src/economy/exchange_world.cpp) joins an order to its owner. Find `ExchangeWorld::apply_order`, then follow the call into [multi_instrument_engine.cpp](../../src/core/multi_instrument_engine.cpp). The engine decides which orders matched. The ownership layer transfers the resulting quantities and cash.

Try drawing the same path for a cancellation. Find the test `EconomyOrders.LifecycleSurvivesPartialFillCancellationAndReplay`. Identify what survives in a receipt after a working order disappears.

## Keep the books separate

| Starting point | What the screen is reading | Where to look next |
|---|---|---|
| Economy Sandbox | Accounts and instructions in the selected world | [World selection](../../frontend/src/SandboxWorldSelection.tsx), [exchange](../../src/economy/exchange_world.cpp) |
| Real Markets on the bundled v1 gateway | Platform market and paper-account snapshots. The gateway advertises read-only paper access. | [Dashboard requests](../../frontend/src/api.ts), [platform runner](../../src/platform/platform_runner.cpp) |
| Legacy compatibility mode | A separate single-instrument simulation with integer ticks | [Simulation facade](../../src/server/simulation_facade.cpp), [matching engine](../../src/core/matching_engine.cpp) |
| Research Laboratory → Chronos | A run with its own event queue, simulated exchange and participant observations | [Desktop request](../../frontend/src/chronos/runApi.ts), [simulation](../../src/chronos/simulation.cpp) |

The name “order” appears in several rows. Always establish who owns the state before changing a handler. For example, a failed v1 snapshot should leave the operator disconnected. Retrying their request against the legacy simulation would change the book and potentially the price unit.

## Where do the twelve points on the chart come from?

Open **Real Markets → Charts** and select **SIM:RELIANCE · 9001**. The bundled server starts with 12 seconds of synthetic quotes. The displayed UTC clock belongs to the simulation. Waiting a minute in front of the screen leaves it unchanged. You can also use **Show price history** in Overview or open Instrument Workstation.

Start with **1 second**. Each dot represents one quote. The provider supplies the following prices for 08:00:01 through 08:00:12 UTC on 15 January 2027.

| Second | 01 | 02 | 03 | 04 | 05 | 06 |
|---|---:|---:|---:|---:|---:|---:|
| Price in ₹ | 100.85 | 100.35 | 100.40 | 100.45 | 100.50 | 100.55 |
| Second | 07 | 08 | 09 | 10 | 11 | 12 |
| Price in ₹ | 100.60 | 100.65 | 100.70 | 100.75 | 100.80 | 100.85 |

Now switch to **1 minute**. The first quote is the open and the last one is the close. Both are ₹100.85. The highest price is also ₹100.85, while the lowest is ₹100.35. That explains why you see a thin horizontal body with a long wick below it. Expand **Historical bars (1)** and check all four prices, the 12 quotes and the open status.

The quote at 08:00:12 closed the 08:00:11 second. It could not close the 08:00 minute. A subsequent quote at 08:01:00 would close that minute and start another one. When an entire minute passes without a quote, the history omits it. Select instrument 9002 in the default session and check that the chart and rows clear together. The catalog knows that instrument, but the startup provider subscribed only to 9001.

### Trace the same observation through the code

| Layer | Where to start | What to check |
|---|---|---|
| Provider | [providers.cpp](../../src/market_data/providers.cpp) and [test_platform_runner.cpp](../../tests/test_platform_runner.cpp) | `StartupUsesTwelveOneSecondSyntheticQuotes` checks each quote's price, instrument, sequence and event time. The first price is 1,008,500 integer units. Divide by 10,000 to get rupees. |
| Aggregation | [quote_history.cpp](../../src/platform/quote_history.cpp) and [test_quote_history.cpp](../../tests/test_quote_history.cpp) | `SeparatesInstrumentsClosesOnEventTimeAndOmitsEmptyMinutes` feeds duplicate and interleaved observations into two histories. Find the discarded duplicate and the missing minute. |
| Session | [platform_runner.cpp](../../src/platform/platform_runner.cpp) | `QuoteHistoryMatchesChunkedStartupAndDoesNotAdvanceState` compares 12 steps with 5 followed by 7. It also checks the ledger hash before and after reads. |
| HTTP | [platform_routes.cpp](../../src/server/platform_routes.cpp) and [quote_history_process.py](../../tests/quote_history_process.py) | `PlatformProcess.QuoteHistory` launches two isolated servers. Compare their exact responses with [the API example](../API_SPEC.md). |
| Desktop | [ChartPanel.tsx](../../frontend/src/ChartPanel.tsx), [quoteHistory.ts](../../frontend/src/quoteHistory.ts) and [ChartHistory.tsx](../../frontend/src/ChartHistory.tsx) | Find “never publishes a delayed instrument” in [ChartPanel.test.tsx](../../frontend/src/ChartPanel.test.tsx). The old response arrives after a new selection and a retry. Check which rows reach the chart. |

The Sandbox has [another aggregation function](../../include/basalt/economy/bar_aggregation.hpp). It combines existing traded minutes into longer intervals with volume and trade counts. The platform starts with quote observations. Its count tells you how many prices arrived, which says nothing about how many shares changed hands.

Both resolutions retain the latest 300 occupied buckets independently. Find `DistinguishesEvictionFromALimitedReadAtTheRetentionBoundary`. Asking for one row leaves the other 299 available. Recording a new bucket when storage is full removes the oldest one. Restarting rebuilds the startup history from the deterministic provider.

With a Release build configured with `BASALT_ENABLE_PROCESS_TESTS=ON`, run the checks from the repository root.

```sh
ctest --test-dir build -C Release --output-on-failure -R "QuoteHistory|PlatformRunnerIntegrationTest"
npm --prefix frontend test -- src/ChartPanel.test.tsx src/quoteHistory.test.ts
```

## Why can I see a running strategy but no pause button?

Open **Research Laboratory → Strategy Lab** against the bundled server. The synthetic strategy has a lifecycle state. A separate field tells the desktop whether the server accepts commands. You can trace those two facts independently.

1. Find `platform.run(12)` in [main_server.cpp](../../src/server/main_server.cpp). The server processes a short synthetic session at startup. Reading its strategy state does not schedule another tick.
2. Compare `/api/v1/strategies` and `/api/v1/health` in [platform_routes.cpp](../../src/server/platform_routes.cpp). The strategy can be `RUNNING` while `strategy_commands_available` is false. [The API guide](../API_SPEC.md) lists the features this server offers.
3. In [gatewayCatalog.ts](../../frontend/src/gatewayCatalog.ts), follow a strategy row from JSON to the display fields. Try to explain why two strategies with the same ID would make a pause command ambiguous. Then find the read-only view in [GatewayResearch.tsx](../../frontend/src/GatewayResearch.tsx).
4. Compare that path with [paperSnapshots.ts](../../frontend/src/paperSnapshots.ts). What would happen if a request for account 1 returned the balance of account 2? Find the test that supplies this reply in [store.test.ts](../../frontend/src/store.test.ts).

Use `StrategyInventoryIsReadOnlyAndLeavesThePaperLedgerUntouched` in [test_http_server.cpp](../../tests/test_http_server.cpp) to check your answer about side effects. It compares the ledger before and after the requests.

## How can a fast benchmark lose events?

In **Research Laboratory → Benchmarks**, run **market data burst** with 100 events. Repeat with **slow consumer**. Both runs attempt 100 events. The second leaves a queue of 64 undrained during the timed loop. Once it fills, the remaining 36 events cannot enter. The throughput calculation still counts each attempt.

Find `run_event_bus` and `summarize` in [benchmark_runner.cpp](../../src/bench/benchmark_runner.cpp). Predict the accepted and dropped counts for 50 events before trying it. Follow the counters through [the server response](../../src/server/benchmark_metrics.hpp), [the desktop checks](../../frontend/src/researchResults.ts) and [the results table](../../frontend/src/Benchmarks.tsx). An older gateway can omit these counters. Missing counts tell you nothing about how many events were delivered.

To check both exercises without a provider account, use a Release build and run

```sh
ctest --test-dir build -C Release --output-on-failure -R "StrategyInventory|SourceInventory|BenchmarkReportsBackpressure"
```

## What happens if two requests arrive together?

Imagine you are archiving world A while a second window steps world B. Start in [world_registry_routes.cpp](../../src/server/world_registry_routes.cpp) at the `Delete` handler. Find the point where it releases `worlds_mutex_` and the point where it takes the lock again. The server can prepare A's checkpoint in between while B keeps accepting commands.

| Mechanism | What it protects | When it ends |
|---|---|---|
| Registry mutex | A change to the shared list of active, pending and archived worlds | When that short critical section finishes |
| Selection lease | The runtime used by a request that already selected a world | When the request releases its shared owner |
| [World reservation](../../src/server/world_reservation.hpp) | A claim on an ID while work continues outside the mutex | When the request publishes its change or leaves early |
| [File lock](../../src/persistence/exclusive_file_lock.cpp) | Exclusive access by cooperating processes to the same registry, checkpoint or research archive | When the owner closes its handle |

If a command already has a lease on A, archiving returns `WORLD_BUSY`. If archiving reserves A first, a later command cannot acquire a lease. Read `ArchiveKeepsOtherWorldsAvailableAndRejectsNewLeases` in [test_http_server.cpp](../../tests/test_http_server.cpp). The test holds the archive operation at a known point, sends requests to both worlds, then restores A and checks its revision.

For the reverse journey, compare [creating a world](../../src/server/world_creation_routes.cpp) with restoring a saved checkpoint. Both operations reserve an ID before expensive work. In [test_world_registry.cpp](../../tests/test_world_registry.cpp), trace what would happen if an old request released that ID twice, just after a new request claimed it.

Finally, follow [the desktop selector](../../frontend/src/SandboxWorldSelection.tsx) through a server restart. [Registry validation](../../frontend/src/sandboxWorldRegistry.ts) checks the identities in the new list. The selector also checks which request is still current, so a late reply from the old server cannot clear a new selection.

## Follow one saved experiment

Suppose you download a research result and import it tomorrow. How does Basalt know which bytes arrived, which world the result belongs to, and whether the experiment still produces the same trades?

1. **File transfer.** Start at `importRun` in [SandboxResearch.tsx](../../frontend/src/SandboxResearch.tsx). [researchUpload.ts](../../frontend/src/researchUpload.ts) sends up to 16 KiB per request. A 16,385-byte file therefore needs two acknowledgements. The first reports 16,384 bytes received. The second reports 16,385 and marks the upload complete.
2. **Assembly.** [research_import.cpp](../../src/server/research_import.cpp) accepts a repeated chunk if its bytes match. It checks the completed file against the supplied SHA-256 digest. A match establishes that the bytes agree with that digest. Anyone who can replace both can produce another matching pair.
3. **World and replay.** In [research_routes.cpp](../../src/server/research_routes.cpp), find `replay_saved_research`. Compare the checks on world identity, input events, assumptions and displayed results. A file can arrive intact and still contain misleading figures.
4. **Storage.** The server adds its import findings to the bundle before saving it. [research_archive.cpp](../../src/server/research_archive.cpp) derives the saved run ID from those stored bytes. The uploaded file digest and saved run ID can therefore differ. [sandboxResearchResult.ts](../../frontend/src/sandboxResearchResult.ts) checks the fields the desktop will display.

Try [the upload tests](../../frontend/src/researchUpload.test.ts) and [the native transfer tests](../../tests/test_research_archive.cpp). Then find `RejectsAmbiguousWorldOwnershipWithoutDeletingTheBundle` in [test_http_server.cpp](../../tests/test_http_server.cpp). Explain why choosing the last of two conflicting `world_id` fields could allow the wrong world to delete a run.

## What survives when I reopen a race?

Open [race.json](../../experiments/chronos/race.json). One seller offers a single share at 50. Two buyers send orders at 100 nanoseconds. Both orders take 10 nanoseconds to arrive. At revision 13 the clock reads 110 and `busy` is 2. Both orders have arrived, but neither buyer has completed a trade. Saving only the account balances here would lose the race.

1. In [replay.cpp](../../src/chronos/replay.cpp), follow how the native worker records the event count, clock, pending work and digests. The configuration and revision tell it how to reconstruct the run. The other fields give it something to check against.
2. In [files.ts](../../frontend/src/chronos/files.ts), follow `readFile` into [checkpoint.ts](../../frontend/src/chronos/checkpoint.ts). A file with a missing queue digest fails here. A plausible but incorrect digest still needs a replay.
3. Compare [RunFiles.tsx](../../frontend/src/chronos/RunFiles.tsx) with [recover.ts](../../frontend/src/chronos/recover.ts). A portable checkpoint asks the server to verify it without advancing. A browser bookmark also remembers the original horizon and asks for the last page of events. Both paths compare the reconstructed checkpoint before replacing the editor.
4. Open [worker.test.ts](../../frontend/src/chronos/worker.test.ts). Predict what happens if the service queue is lost at revision 13. The test resumes the saved experiment and compares its checkpoint, summary and observations with a run that never paused.

To run this exercise from the repository root in PowerShell, point the test at a built worker. For a single-configuration Windows build in `build`, use

```powershell
$env:BASALT_CHRONOS_WORKER = (Resolve-Path build/basalt_chronos_worker.exe).Path
npm.cmd --prefix frontend test -- src/chronos/worker.test.ts
```

For a Visual Studio Release build, use `build/Release/basalt_chronos_worker.exe`. Frontend-only runs skip the worker tests when the variable is unset. The CI matrix supplies the worker for each build.

If a local draft is unreadable, the project library protects the original text. Download it before confirming removal. **Retry draft save** writes the current editor contents. It cannot reconstruct a damaged draft.

## Why can a plan fail before the first trade?

In the liquidity race, turn off autonomous strategies and count the three scheduled instructions. The calendar needs four slots at startup. The fourth holds the next operating close. Enable autonomous strategies and the 36 traders each need a wake event. Now the minimum is 40. Try setting **Pending events** to 39. The editor can explain the shortfall before starting the server request. A calendar that fits at startup can still fill later when a trade generates several reports.

Trace one setting through these functions in order.

| Function | Question it answers |
|---|---|
| [`isConfig`](../../frontend/src/chronos/config.ts) | Does the saved JSON use the right fields and types? A delay range saved as `{"min":"5","max":"15"}` becomes `5..15` in the editor. The editor shorthand belongs only in the form. |
| [`buildPlan`](../../frontend/src/chronos/plan.ts) | Can this particular combination of settings run? Look for `initialEvents` and compare its calculation with the native constructor. |
| [`Simulation::Simulation`](../../src/chronos/simulation.cpp) | Which events does the engine actually put on the calendar? Count the calls to `queue_.seed` that execute for this plan. |
| [`execute`](../../frontend/src/chronos/runApi.ts) | Do the returned settings, event count and clock match the request? Could an event still be due before the horizon? |

For a second exercise, pause at revision 13 and resume with a budget of two. The latest possible returned revision is 15. The next event can share the current timestamp, so two additional events need not advance the clock by two nanoseconds. Find the simultaneous-event case in [checkpoint.test.ts](../../frontend/src/chronos/checkpoint.test.ts).

## Go deeper

In Chronos, compare `Simulation::settle` with `Simulation::notify`. The exchange can have completed a fill while a trader still sees an earlier balance. Read `Chronos.ExchangeActsOnlyAtCompletionAndParticipantsLearnLater` in [test_chronos.cpp](../../tests/test_chronos.cpp) and mark the instants when the exchange, seller and market observers learn about the trade.

For the native build, use [CMakeLists.txt](../../CMakeLists.txt) to find which library owns a source file. [BasaltTests.cmake](../../cmake/BasaltTests.cmake) lists test executables, linked libraries and process checks. From a checkout already built in `build`, run a focused selection with

```sh
ctest --test-dir build -C Release --output-on-failure -R "EconomySettlement|Chronos.ExchangeActsOnlyAtCompletion"
```

For the desktop, read [navigation.test.ts](../../frontend/src/navigation.test.ts), [api.test.ts](../../frontend/src/api.test.ts) and [PaperOrders.test.tsx](../../frontend/src/PaperOrders.test.tsx). Run them from the repository root with

```sh
npm --prefix frontend test -- src/navigation.test.ts src/api.test.ts src/PaperOrders.test.tsx
```

When you can trace a successful fill, a rejected order, and a delayed report without losing track of who owns each balance, move on to [branching and comparing runs](../chronos/NEXUS.md).
