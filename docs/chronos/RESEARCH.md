# Designing a Nexus study

## Keep the comparison reproducible

Export the results you want to keep before changing the run or its horizon. A quiet market can have the same checkpoint at two different horizons. A different strategy or seed may trade during that interval, so the desktop clears the previous study and sweep when the run horizon changes.

Paired studies, sweeps and forward evaluations share the local limit of 60 runs per minute. When the server refuses a trial for reaching that limit, the desktop keeps completed trials in memory, waits one minute and retries that trial once. You can stop during the wait. Stopping discards the unfinished batch. Use the [offline cache](OFFLINE.md) to resume studies across sessions.

When checking the results, distinguish the following events.

- **Rejected** counts instructions that failed at settlement, including a halt or a late cancellation.
- **Overloaded** counts arrivals refused because the service queue was full. The reason breakdown includes both these refusals and settlement failures.
- **Withdraw**, **liquidate** and **spread filter** describe policy decisions. Inspect them in the event log. An actor can decide to withdraw without sending an order.

Older reports sometimes counted those policy decisions in the rejection breakdown. If an archived campaign includes those entries, verification with the corrected worker can report a measurement mismatch despite the same checkpoint digest. Keep the old report and run a fresh campaign into a new output file.

## Compare strategies

Run **Autonomous economy**. Under **Strategies**, use **Add strategy rule** to select one decision policy per actor. The eight choices are noise, value, market making, momentum, mean reversion, liquidity taking, institutional and retail. All use the native decision engine. Rules preserve the assigned instrument and wake schedule.

- **Risk** controls the fraction of available cash supplied to the strategy. 3,000 basis points gives it 30%. The exchange independently enforces ownership and reservations.
- **Report periods** and **Sensitivity** control the weighting of up to five trailing results when reports are enabled. A policy can ignore some inputs.
- **Max spread** sets a gate on entries. Zero switches the gate off. A positive setting requires a two-sided quote within the threshold in the trader’s frozen observation. The trader can still cancel. Check for `SPREAD_FILTER` under **Events**.

For one direct comparison, pin the original run, change one setting and run from start. Review **Compare** to confirm the changed inputs. If a run stopped on an event budget, use **Resume** until both arms reach the same horizon.

## Sweep a parameter

In **Sweep**, pick the participant and a strategy tournament, risk setting or latency path. A latency sweep changes the selected actor's override. For numeric parameters enter two to eight distinct whole numbers separated by commas. For example, compare report delays of `70000, 1000000000, 15000000000` ns. Leave other settings unchanged. **Run sweep** runs each variant with three common seeds.

The first two seeds determine the order by summed actor P&L. The third is held out of ranking. One held-out observation provides little evidence of generalization. Choose fresh seeds after using a result to revise your settings. **Load** copies a variant to the editor with the original run's seeds. Use **Export sweep** to retain the individual trial seeds, configurations, P&L, trade and rejection counts and checkpoint identities.

### Walk-forward evaluation

Expand **Walk-forward evaluation** and choose **Test forward windows**. Each variant uses the original seed settings at four successive quarters of the requested horizon. At each of the first three cuts, the policy with the highest cumulative P&L is selected. A tie goes to the first input. The next quarter's change in the selected world's P&L is measured separately. The export includes every cut and checkpoint digest.

The trials are independent economies. The procedure never transfers positions or cash between them. Summing quarter changes would misrepresent a portfolio that switched strategies.

## Interpret matched pairs

Under **Compare**, select 1–24 consecutive seeds. **Arrival ties** replaces only the tie seed. **All four** replaces economy, strategy, latency and tie seeds with the same integer within each pair. Check the other inputs first. Changing several settings between the arms makes it harder to attribute the effect.

For each outcome, subtract the baseline count from the current count for each seed. A reported mean of +4.5 trades means 4.5 more trades per simulated economy on average. Some seeds may show fewer trades.

| Statistic | Interpretation |
| --- | --- |
| Mean and median | Average and middle paired changes |
| Median interval | Central order statistics with at least 95% binomial coverage under independent sampling. Fewer than six trials cannot give a finite interval with this method. |
| Mean / SD | Mean paired change divided by the sample standard deviation. Undefined at zero variance. |
| Sign p | Two-sided exact binomial test of equally likely positive and negative differences, conditional on nonzero pairs. All ties leave no test. |
| Holm p | Adjusted sign-test probability for the family of displayed metrics. All-tied metrics still count toward the family size. |
| Correlation | Pearson correlation between two series of changes. A constant series has no coefficient. |

The desktop requires all five outcomes for each arm of every seed pair. Missing counts would silently change the family of tests, so an incomplete response stops the study. The five outcomes are trades, rejections, instructions sent, decisions and skipped wakes. The offline report uses a different family of seven metrics, so its adjusted values may differ.

These are exploratory diagnostics. Seeds from one deterministic model do not establish external validity. Pick the primary outcome before running a study and check fresh seeds before drawing conclusions. The Holm correction covers the metrics in one report. It does not account for repeated studies or model selection.

### Investigate a single seed

Use **Verify seed** beside a trial. The desktop reconstructs both arms from the original configurations and the selected streams. It checks both digests and requires completed horizons. **Save verified comparison** preserves that pair while retaining the study on screen. **Open seed** replaces both displayed runs and the editor settings. Export your study first.

Under **Compare**, expand **Inspect changed inputs**. Paths use zero-based list positions. An absent setting may inherit a default. Select **Find first different event** and compare both raw event records. A change in outcomes can begin well after a changed parameter first takes effect.

Export the paired study before switching runs. **Save comparison** preserves the two checkpoints. The paired report separately records the study settings, statistics and trial digests. [Offline campaigns](OFFLINE.md) allow larger samples and independent verification.
