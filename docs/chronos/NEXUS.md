# Nexus market laboratory

Open **Research Laboratory → Chronos**. The [desktop setup](DESKTOP.md) explains how to start the app. Each run has an isolated synthetic economy. Experiments have no effect on Sandbox accounts or paper orders.

## Demonstration 1 · Does a halt prevent a fill?

1. Load **Liquidity race**. Leave the horizon at 1,000 ns, set **Event budget** to 10 and choose **Run from start**. You now have a checkpoint after ten committed events.
2. Expand **Branch from revision 10**. Keep **Reject new orders at settlement**, actor 0 and a duration of 1,000 events. Choose **Run both futures**. The original continuation becomes the pinned baseline. The intervention becomes the current run.
3. Open **Compare**. The unchanged race completes one trade. The intervention rejects both incoming bids. Click **Find first different event**. The engine committed 15 identical events before the first difference at revision 16. The halted settlement has the outcome `TRADING_HALT`.
4. Use **Plans, checkpoints and exports → Save comparison** to keep both outcomes. Open the comparison to reproduce each side. Each checkpoint is verified before either result replaces the current display.
5. To investigate the original path, find **Run · 10 events** under **Project library**, choose **Restore**, set **Pause on** to **Next fill**, and press **Play**. The original trade occurs at revision 16. Under **Execution**, use **Go to #16** to open that settlement. Choose **Stop before event** to try another intervention.

A revision is a position in committed history. An event ID is assigned when a message enters the queue. A late delivery can have a lower ID than an earlier delivery. The event explorer shows both numbers.

### Trace both legs

Start the original race with a budget of 100,000. Under **Execution**, click the buyer’s order number **#102**. **Events** searches the full committed history, even with no trace rows loaded. The match at revision 16 is scheduled event 17. Open that revision and choose **Find parent #15**. Service began at 110 ns and settlement followed at 130 ns. **Children of #17** shows the subsequent deliveries. Search by order ID **101** to see the seller’s side.

Order matches cover instructions, acknowledgements and private account changes that reference the order. The matching engine can fill a resting order during someone else’s settlement. Follow the parent of its fill report to see the incoming instruction. Searches read up to the displayed checkpoint and return up to 128 matches at a time. **Open** changes the trace window without moving the simulation. **Stop before event** changes the displayed checkpoint.

### Balance the books

Open **Ledger**. Actor 13 spent 50 minor units and actor 1 received 50. Actor 25's unmatched bid leaves 50 reserved. The investor pool still holds 1,000,000 minor units. Adding the household's 740,000 and the twelve treasuries' combined 240,000 gives the 1,980,000 issued at genesis. Counting reservations a second time would overstate the supply. Market 9001 still has 1,980 shares.

The native exchange checks ownership, the order book and each reservation. The desktop separately adds all trader positions, treasury balances and locked resources. **Export ledger** records the totals and reconciliation results for the displayed revision. Marked wealth varies as prices move even if the currency supply stays fixed.

### What a fork guarantees

The desktop adds an intervention to the original configuration and reconstructs the prefix. Before continuation it compares the event count, time, history, exchange, local views, pending queue and service state against the original checkpoint. The new full checkpoint digest changes because the configuration includes a future intervention. Both continuations run through the same absolute horizon, subject to desktop ceilings. If either request fails, the previous pair stays in place.

A fork uses the current checkpoint's settings. Only the horizon control and the new intervention enter this operation. Save draft edits before branching. **Run from start** applies the editor to a fresh world. Changes to ordinary world parameters can affect the entire past. Use **Pin baseline** for those experiments.

## Demonstration 2 · Follow an interrupted supply chain

1. Load **Autonomous economy**, run it through the default horizon and pin the result.
2. Load **Supply outage**, then run from start. Only company 1's capacity changes, falling to zero for operating periods 2 and 3.
3. Under **Companies**, select Basalt Materials and compare output, cash, profit, dividends and payables before, during and after the interruption. Look at downstream companies too. The operator can inspect statements before the simulator delivers them to traders.
4. Open **Compare → Company outcomes** to see changes between matching periods. **Participant P&L** identifies traders whose marked gains changed. These are simulated outcomes. A different number of trades alone does not demonstrate a better economy.
5. Choose **All four** streams, first seed 0 and 16 pairs. With the supplied plans the totals are 4,799 baseline trades and 4,871 during the treatment runs. The treatment had more trades in 13 pairs and fewer in three.

Production factors use basis points. A value of 10,000 preserves the level. A value of 2,500 keeps one quarter. The engine applies factors during the selected company closes. Zero capacity limits production, while existing payment and failure rules determine whether the firm survives. Each world has one operating window. Its first close occurs at 30,000,000,001 ns.

### Event interventions

Under **Shocks**, add up to 16 windows. A start after revision N covers the next L commits from N+1 through N+L. The count covers the entire calendar, including unrelated actors. Windows in different futures can therefore span different amounts of virtual time. Actor 0 means all actors.

| Intervention | Effect |
| --- | --- |
| Halt or freeze purchases | Reject new instructions or purchases at settlement. Cancellation remains available. |
| Withdraw | At autonomous decisions, cancel existing automatic orders and refrain from entering new ones. |
| Liquidate | After outstanding automatic orders clear, offer the free inventory visible to the trader at one tick. Ownership checks still apply. Execution depends on buyers. |
| Delay quotes or reports | Add time to new notifications at scheduling. Messages in flight keep their delivery times. |
| Slow exchange service | Extend service duration at admission. Overlapping extra delays add together. |

## Navigate and preserve a run

- **Step once** commits a single event. **Play** advances the selected number of events per frame. Frames use paced local requests, so the simulation clock is independent of wall time. **Pause** keeps the latest published frame.
- Choose a breakpoint for fills, rejected orders, service waits, decisions, closes or a fall of at least 10% between the two most recent trade prices at settlement. The price check runs once per completed settlement.
- **Rewind** returns to revision zero. **Back one** moves one revision earlier. Drag **Recorded revision** and choose **Seek** to reconstruct an exact cut. Restoring a checkpoint in a new workspace reconstructs the history up to that checkpoint.
- **Project library** stores the latest valid draft and up to 12 recent runs in browser storage on this origin. Reopen them explicitly after reload. Use **Keep draft** or **Bookmark run** to create named saves outside automatic rotation. Search by name, population, scenario or digest. The autosave switch affects future writes. It leaves existing records intact.
- Anyone with access to this browser profile may see these experiments. Changing port, profile or machine changes the storage location. Clearing site data removes the library. Keep file backups of important experiments. An incomplete draft or storage failure leaves a warning.

## Read the market and participant views

**Charts** combines a company map, up to 120 active one-minute OHLC candles, volume, depth, liquidity and cash flows. Inactive minutes are omitted. The map compares the first displayed open to the latest close. Depth uses at most 500 displayed working orders. The network shows up to 12 buyer–seller pairs within the latest 100 fills across the exchange. Edge width reflects gross cash transferred before fees.

**Participants** marks every asset at the last traded price or its initial reference if no trade occurred. Opening wealth uses initial references. Reservations remain part of total wealth. The passive comparison holds the initial portfolio fixed at current prices without hypothetical dividends. Selecting **Load actor history** samples the portfolio in a single replay, with at most 162 observations. Brief changes can fall between samples. **Reported cash** is the last balance the trader received. Compare it with **Settled cash** to study delayed information.

The chart identifies the largest observed decline in wealth from an earlier peak and the first later sample to regain it. Select the peak, low or recovery to move the chart cursor. **Reported minus settled cash** is positive when the trader believes it has more cash than the exchange records. The largest discrepancy is measured in absolute units. These indicators describe sampled points. Brief changes can occur between them.

See [strategy and statistical workflows](RESEARCH.md) for sweeps, uncertainty and replication. See [offline operations](OFFLINE.md) for longer studies and complete receipt history.
