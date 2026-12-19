# 11. Did the trader actually do well?

Imagine you own a stall. You have cash in a drawer and goods on a shelf. Looking only at the drawer makes every purchase appear to be a loss. Looking only at your shelf makes every sale appear to destroy wealth. You need an estimate of both. A portfolio is a collection of holdings. To **mark** it is to assign each holding a price at a particular time.

## Three answers to “what is one share worth?”

A hypothetical firm has cash of 1,100, unpaid bills of 100, 100 shares, profit of 40 in the latest period and a distribution of 20. Its latest market price is six.

| Question | Calculation | Per share |
| --- | --- | ---: |
| What cash remains after liabilities? | (1,100 − 100) / 100 | 10 |
| What if I value twelve periods of current earnings? | 12 × 40 / 100 | 4.80 |
| What if I value twelve periods of current distributions? | 12 × 20 / 100 | 2.40 |

Relative to those three estimates the very same price is 40% below book, 25% above the earnings estimate and 150% above the payout estimate. The earnings and payout multiples simply express assumptions. A professional discounted cash-flow estimate would need forecasts of payments, uncertainty and how much the investor discounts future money. BASALT does not supply a unique answer. If a company reports zero profit, division by the earnings estimate cannot tell you a percentage. A blank is the correct result.

**Price discovery** asks how information becomes reflected in transactions. To measure it you need timestamps as well as prices. A statement closes at 30 and becomes public at 32. A rule that used those figures at 31 would have access to the future. This is look-ahead bias. The [analysis code](../../scripts/axiom/valuation.py) uses an ordered search for the latest publication at or before the sample. The [trader's code](../../include/basalt/economy/disclosure.hpp) additionally checks its own delays. A researcher can later identify the worst trade of the run. A trader at step 31 cannot.

## Follow one portfolio

Start with cash 100 and two units costing 10 each. Opening wealth is 120. Buy two more at 12 with a fee of one. Cash falls to 75 and average purchase cost is 11 per unit. Sell one at 15. You realize a trading gain of 15 − 11 = 4. You have 90 cash and three units. If the latest price is 13, your remaining units have gained six relative to cost. This is an **unrealized** gain. Your total wealth is 90 + 39 = 129. Check the change independently using 4 + 6 − 1 = 9. The gain is 7.5% of opening wealth.

Now reserve all 90 cash in a bid. You still own 90, yet cannot place another funded bid. An account can appear wealthy but have no deployable cash. A withdrawal of 90 would be entirely different. The synthetic runs allow no outside withdrawals or deposits. Dividends remain investment income. This example is exercised by [the portfolio tests](../../tests/test_axiom_portfolio.py).

## How bad did it get?

A path of 100 → 130 → 91 → 110 ends with a 10% gain. From its peak of 130 it fell by 39, or 30%. This peak-to-trough loss is a drawdown. Someone needing money at the trough would tell a different story from someone reporting only the finish. If the price at 91 was never observed, the sampled drawdown would look much smaller.

Multiply successive wealth ratios 130/100 × 91/130 × 110/91. The intermediate numbers cancel, leaving 1.10. Adding the three percentage changes produces a different number. This is why time-weighted performance compounds. With outside contributions one would separate returns around each contribution. Here no such contributions exist. A gap in prices still prevents a reliable calculation of variation inside the gap.

The actual control's first maker in the 6,000-step extremes study has missing valuations on 235 of 600 sample dates. The rule can trade one symbol while owning shares of others that have gone quiet. A gap in any held asset matters. Ask which dates were common to all traders before comparing two styles.

## How concentrated is wealth?

Four people sharing equally have fractions 0.25 each. Square each fraction and add. The result is 0.25. If the split changes to 0.7, 0.1, 0.1, 0.1, the result is 0.52. This concentration measure is called the Herfindahl–Hirschman index. The largest shares matter more because they are squared. Having fewer investors mechanically raises the equal-share floor. Compare populations of similar size or report that floor.

**Exercise.** In the ecology study, compare control and ownership. The median top trader owns about 1.05% of terminal wealth in control and 85.96% with concentrated ownership. Did trading create that inequality? Read the starting allocations. Now ask why a maker providing almost 88% of passive units in the long shocked run could still lose more than the median participant of every other style.

**Engineering notes.** The [portfolio observer](../../scripts/axiom/portfolio.py) keeps balances in integer minor units and uses fractional estimates for cost basis and risk. Trace `Investor.fill`, `sample` and `summary` in that order. They answer what changed hands, what we could value then and what we can infer afterward. The observer has no method to submit orders.

[Continue to controlled experiments](05-EXPERIMENTS.md) · [Detailed risk assessment](../axiom/RISK.md)
