# The trading population and its risks

## What each rule knows

[The runtime](../../include/basalt/economy/runtime.hpp) closes business first when due. It processes traders by ID. Each scheduled trader cancels its previous automatic quotes and sees the then-current book in its assigned instrument, the last two executions, its tick size, budget, remaining holdings and position limit. Earlier decisions in the same step can change those inputs. There is no auction to remove priority effects. Pending buys consume inventory room. Sells require unreserved units. No borrowing occurs. The noise and taker rules use the operator's deterministic stream internally. This observation structure is private.

A trader starts with reference 50. Report readers can use only published profits after feed and decision delays. The last one to five eligible reports yield a truncated integer mean. Multiply by horizon and sensitivity, divide by 100 and clamp the tick adjustment to ±12. Failure drives the adjusted preference to the lower bound of three ticks. Neither preference is an exchange price. See [disclosure](../../include/basalt/economy/disclosure.hpp), [mandates](../../include/basalt/economy/mandate.hpp) and [decision functions](../../include/basalt/economy/participant_strategy.hpp).

| Code | Goal and default information | Action and limitation |
| --- | --- | --- |
| 0 Noise | Uninformed flow | One random side at reference ± up to two ticks. Can rest and supply depth. Weak response to actual news. |
| 1 Value | Buy cheaply or sell richly relative to reports | One unit at reference against a strictly better quote. Needs cash at its limit even if first execution is cheaper. |
| 2 Market maker | Earn spread with inventory control, reads reports | One bid and ask a tick from preference. Shift both up one below half inventory limit, down one above. Each side requires backing. Can trade through a rival quote and lose on a repricing. |
| 3 Momentum | Follow transaction direction without reports | Take one visible unit after a rise or fall. Two unequal prints required. Spread bounce can reverse this signal quickly. |
| 4 Mean reversion | Anticipate return to informed reference | Trade one against a compatible quote when last execution differs from reference. No trade without a print. |
| 5 Liquidity taker | Uninformed urgency | Random side, take one unit only inside its directional two-tick tolerance. Can starve after distress. |
| 6 Institutional | Move toward inventory target using reports | Fractional target based on risk budget and inventory limit. Rebalance up to three units at a qualifying touch. A distant target does not guarantee executable liquidity. |
| 7 Retail | Accumulate or take gains using reports | Buy one at or below preference or sell one to a bid above. No long-term optimization. |

Default maker cadence is six steps, other styles 12–24. Staggered phases reduce simultaneous replacement. The 96-trader preset has eight traders per symbol and twelve per style. A changed style can change cadence, phase and information use together. Capital and stock weighting leave inventory ceilings fixed. These constraints make composition experiments interventions on a package of behaviours. No rule was given priority, new money, foresight or a special fill. The evidence favors retaining the original rules as controls. More sophisticated forecasting, dynamic switching and competitive quoting remain unvalidated.

## Execution measurements

[The tape](../../scripts/axiom/tape.py) captures accepted orders before bounded exchange history can roll off. It joins each fill to its incoming and resting receipt and checks residual quantity, opposed sides, distinct owners, price priority against the resting limit, buyer cost and cumulative totals. Fill probability is orders ever executed divided by submitted orders, including still-open orders in the denominator. Partial frequency counts first executions smaller than the original quantity, even if later completed in the same step. First-fill delay uses only filled orders. Remaining orders are censored. Cancellation counts are orders, rates per step. Order-to-trade uses fill events.

A paired observation requires positive bid and ask with ask greater than bid. Quoted spread is ask minus bid, normalized spread divides by midpoint and multiplies by 10,000. Depth sums observed quantities on both sides, imbalance is bid minus ask quantity divided by combined depth. A zero denominator is missing. Idle means no executed units since the previous sample. A stale print is older than 300 steps. A never-traded instrument is counted separately. Across completed study exports there were zero locked or crossed **sampled** books. That statistic alone cannot rule out transient errors.

For aggressor sign s (+1 buy), price p and pre-order midpoint m, effective spread is 2s(p−m). Realized spread uses the first sampled midpoint q in [trade step + 30, trade step + 30 + sample interval). Impact is s(q−m). Effective equals realized plus twice impact **on the same observations**. Unpaired books and missing future midpoints shrink different denominators. These are descriptive signed changes. The causal impact of an absent order is unknown. Slippage averages quantity-weighted adverse differences from the pre-order executable touch. After an order takes at least two units against a paired book, resilience is time to the first later spread no wider than before, searching ten samples. Missing recoveries are censored.

In [extremes](../../experiments/axiom/extremes.json) run 0, 36,329 orders yielded 10,705 fills and 15,143 cancellations. Equal-weight instrument means give 57.44% ever filled, 0.36% first partially filled, depth 1.985, effective spread 2.664, realized 0.167 and impact 1.224. Only one market supplied a recovery-time estimate of 20 steps. Results with a ten-step grid differ from the frozen 30-step grid.

## Does providing most liquidity mean winning?

Frozen 384-trader seed 42 at 600 steps had maker execution-side shares 51.96% steady and 53.25% shocked. A side counts once per buyer and seller. In [dominance](../../experiments/axiom/dominance.json), six shocked seeds, 300 steps and five-step samples give these medians. Volume share counts units on both sides. Passive share counts only the resting side.

| Case | Submitted % | Units % | Passive % | Paired % | Spread | Fills |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 62.13 | 52.31 | 86.81 | 90.14 | 3.78 | 3,031.5 |
| Maker cadence 18 | 41.93 | 37.65 | 64.92 | 58.54 | 5.93 | 1,835.5 |
| Withdrawal | 57.68 | 46.32 | 77.49 | 62.78 | 3.78 | 2,333.5 |
| Everyone every 12 | 41.68 | 38.41 | 68.57 | 55.28 | 5.38 | 2,738 |
| Makers start without cash | 57.15 | 42.90 | 72.45 | 71.94 | 6.49 | 2,420 |

Slowing makers cut paired mean unit share by 14.65 percentage points (95% interval −14.89 to −14.35) and two-sided coverage by 31.99 points (−33.96 to −29.70). In pause run 12, seed 0, paired samples went from 190/204 before step 90 to 3/216 during withdrawal, then 263/300 from 180. Sampled interval volumes were 749, 270 and 1,321. The interval ending at 90 includes earlier steps. The shock is imposed. The return of quotes is a measured response. Spread conditional on having two sides can hide a collapse.

[Ecology](../../experiments/axiom/ecology.json) at 96 participants for 600 steps supports the competition explanation. With no makers, paired availability was 0.97%, with twice the nominal share 86.60%, against 62.15% in control. All makers achieved 99.86% and 12,182.5 median cancellations. All noise reached 50.49%. Faster makers raised cancellations from 1,352 to 5,885. Synchronization alone reduced paired coverage to 53.54%. A feed delay of 30 steps produced 62.71%. Makers depend on posting more frequently and on few rival suppliers. Reducing their share mechanically sacrifices depth. Spread comparisons are conditional and cannot prove excess profits.

## Thin markets

Frozen 48-trader shock run had 29.375% paired observations and no common valuation date. In [liquidity](../../experiments/axiom/liquidity.json), four seeds at 300 steps, paired medians rose from 16.67% to 22.78%, 33.33%, 62.08% and 83.06% for 12, 25, 48, 96 and 192 traders. At 12, one trader per instrument cannot self-match. Two quotes from that trader do not create a counterparty. All six compositions produced zero median fills there.

At 25, alternating maker and taker styles gave 93.61% paired and 122.5 fills against 22.78% and 39.5. Idle intervals still reached 66.25%. At 96 that mix gave makers 81.58% of volume. Faster decisions for everyone increased 25-trader fills to 127.5 while coverage fell to 16.11%. Concentrating ownership cut fills to 11. Fees of 1,000 bp left control volume unchanged in these short cases. Use composition as a test fixture where deliberate coverage matters. These four-seed results cannot support a new population default.
