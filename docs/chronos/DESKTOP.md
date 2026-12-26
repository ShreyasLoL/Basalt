# Chronos in the BASALT desktop app

Choose **Research Laboratory → Chronos** or open [the local workspace](http://127.0.0.1:8080/?workspace=chronos) with the server running on port 8080. Every experiment runs in its own simulated world. No order or balance carries over to Sandbox or paper execution.

If you are updating a checkout, rebuild the frontend and server together. From the repository root with frontend dependencies installed and CMake configured for a single-configuration Windows build, run

```powershell
npm --prefix frontend run build
cmake --build build --target basalt_server
.\build\basalt_server.exe --port 8080
```

Stop an older server before replacing its executable. With a multi-configuration generator, add `--config Release` to the build and run the executable under `build\Release`.

## Change who buys the last unit

1. Load **Liquidity race** and open **Orders**. Actor 1 offers one unit at 50. Actors 13 and 25 both send bids at 100 ns. Their identical 10 ns transit times put both at the exchange at 110 ns.
2. Select **Run from start**. Under **Execution**, check the buyer. With the supplied tie seed, actor 13 wins. Select **Pin baseline**.
3. Under **Latency**, select **Add participant override**, set **Override actor** to `25` and enter `9` in that actor's **Order transit** field. Leave the shared field at `10`.
4. Select **Run from start** again. **Compare** shows the most recent buyer changing from actor 13 to actor 25. A one-nanosecond lead in arrival time removes the tie.
5. Under **Events**, select a numbered event to see the raw message. Follow its parent to trace the cause. Phase and entity filters apply to the displayed window. Use **Start at revision** and **Go** to jump to another part of the run.

Try **Cancel vs fill** to put a cancellation in competition with a bid. To build your own race, use **Custom session** and schedule instructions in **Orders**. Choose traders assigned to the same instrument. A cancel targets an existing order ID and must come from the owner.

## Advance the clock

**Horizon (ns)** is the last virtual timestamp to include. One second is 1,000,000,000 ns. **Event budget** limits new events in this request. **Trace rows** controls how much detail is returned. Setting rows to zero still runs the simulation.

| Control | Effect |
| --- | --- |
| Run from start | Applies the current World, Latency and Orders settings to a fresh world. |
| Step once | Starts with one event or advances the current checkpoint by one event. When necessary, the horizon advances to the next scheduled event. |
| Resume | Verifies the previous history and continues with its original settings. Increase the horizon if no event is due. |
| Restore checkpoint settings | Discards experiment edits and leaves the three run controls alone. Save a plan first to keep those edits. |
| Stop | Cancels the current request and keeps the last successful result. The server stops cooperatively. |

Latency entries accept a constant (`10`), an inclusive uniform range (`5..15`) or sampled values (`[5, 5, 20]`). Repeated samples add weight. In an override, blank inherits the shared delay and `0` explicitly delivers immediately.

## Compare what happened with what traders knew

Load **Autonomous economy**, set the budget to `100` and run from start. Try **Step once**, then set the budget to `100000` and **Resume**. The default horizon should finish with **24,338 events and 292 trades**.

- **Markets** shows exchange quotes and working orders. **Execution** breaks down transport, queueing and service and lists recent trades.
- **Participants** compares settled balances with each trader's most recently delivered information. A trade can settle before the participant learns about it.
- **Timing** summarizes actual delays. A configured transport time alone cannot tell you how long an order spent waiting for exchange service.

Pin the completed autonomous run, load **Delayed reports** and run from start again. This changes private report delivery from 70 microseconds to 15 seconds. In **Compare**, choose **All four** under **Streams**, set **First seed** to `0` and **Pairs** to `8`, then select **Run pairs**. Each pair uses the same seed for economy, strategy, latency and tie breaking on both sides. **Arrival ties** changes only the tie seed.

Expect 2,383 baseline trades and 1,611 delayed-report trades across the eight pairs. These totals describe [this experiment](RESULTS.md). To enable matched trials, both runs must reach the same horizon. A run that exhausted its event budget may need to be resumed first.

## Save before leaving

**Project library** keeps the last valid draft and up to 12 recent runs in browser storage for this origin. After reload, choose **Restore** to verify and reopen a run. Select **Use as baseline** to compare it with a displayed run. Use **Keep draft** or **Bookmark run** for named records outside automatic rotation. Switch off **Autosave** to stop future automatic captures. Existing records remain until removed or site data is cleared.

Switching port or browser profile changes which library is visible. Use **Plans, checkpoints and exports** for portable backups.

- **Save plan** downloads the editor settings. Open the JSON and run from start to repeat them.
- **Save checkpoint** captures the committed run. On import, the native engine replays and verifies the history before replacing the displayed result. Set the desired horizon to continue.
- **Save comparison** downloads the pinned and current checkpoints with their original horizons. **Open comparison** replays both runs before replacing either displayed result.
- **Export result** includes the current trace window, account details and simulation output. **Export paired study** saves both configurations, seed choices, measurements and digests for up to 24 pairs. These are analysis reports. Export a study before opening an individual seed or replacing either run.

Keep exports private if you want to withhold other simulated accounts or future scheduled instructions.

## Desktop limits

A run supports 12–256 traders, 256 scheduled instructions, 100,000 pending events and 100,000 committed events including replay. Responses show up to 1,024 trace rows per window, the latest 100 fills and up to 500 working orders. A plan or checkpoint import can be up to 64 KiB with 48 KiB of configuration. A comparison file can be up to 144,000 bytes. Use whole-number seeds up to 9,007,199,254,740,991.

The local server accepts one active Chronos request and up to 60 runs per minute. Paging, checkpoint verification and each side of a pair also use requests. If busy, let the current run finish. If a run hits the 20-second cooperative deadline, shorten the horizon or reduce the population. For larger offline studies see the [worker instructions](README.md).
