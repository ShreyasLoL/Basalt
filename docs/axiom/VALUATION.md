# A trade at two and the meaning of price discovery

## Reconstructing the 96% gap

The frozen benchmark compares the largest absolute trade excursion to the initial issuer reference. The preset tick is one minor BSC unit. A print at two, compared with 50, is 96% below the anchor. It need not be 96% below a company's economic worth.

In [extremes](../../experiments/axiom/extremes.json), run 0, the first failure in the shock world is Forge Equipment, close 171. That statement becomes public at 5,132. Maker 72 reads reports after one feed and three processing steps. Its next eligible decisions use the failure floor, three ticks. At step 5,284 it posts a bid at two. At 5,288 trader 24, an uninformed momentum participant, sells one unit into that bid with a visible ask of four. The resting limit determines the price. These are receipts 8999999947164716 and 8999999947124707. See the matching cycle rows in `0000/0/trace.gz`. Failure neither closes the exchange nor cancels ownership.

Forge first crosses a 50% sampled distance at 5,150, returns within 10% at 5,250 and subsequently reaches the worst print. A single recovery date conceals relapses. The longest consecutive sampled extreme lasts 30 ten-step observations. Atlas and Tidal also pass 50%, each after failure publication. Their worst trades are three. No other market crosses that threshold in this run.

| Seed 42, 6,000 steps | Fills | Worst absolute distance | Adjacent rises ≥30% | Falls ≥30% |
| --- | ---: | ---: | ---: | ---: |
| Original shocks | 10,705 | 96% | 192 | 99 |
| Steady | 9,143 | 96% | 328 | 259 |
| Shocks, reports off | 10,793 | 4% | 0 | 0 |
| Steady, reports off | 10,793 | 4% | 0 | 0 |
| Five-report horizon | 9,420 | 94% | 126 | 80 |
| No opening household cash | 7,020 | 98% | 897 | 787 |
| No opening investor cash | 7,998 | 28% | 60 | 3 |

Neutral v8 reproduces control metrics here. The two no-report arms retain corporate operations. Shared anchors, inventory offsets and noise constrain quotes around 50 when news is ignored. More stability in those trials suppresses information. The observed mechanism combines the failure floor with stale optimistic preferences among uninformed traders. Dramatic changes can alternate between incompatible beliefs in a thin book. A one-tick change at two is already 50%. The evidence supports a model limitation. A forced price band, retroactive delisting or unbacked payout would hide it. No exchange price correction was applied.

## Valuation method

[Discovery](../../scripts/axiom/valuation.py) compares a fresh sampled last price p with each positive reference v using p/v − 1. Opening anchor is issuer ticks times tick size. Book is treasury cash less labour payable per issued share. Earnings and payout proxies multiply the most recently published period's profit or dividend per share by 12 by default. Nonpositive denominators, zero issuance, missing publications and stale marks drop out. Failed firms have no earnings or payout reference. Book excludes franchise value and contingent recoveries. Earnings based on one close can be extremely small. No discount rate, forecast law, bond market or liquidation waterfall identifies a discounted cash flow. These multiples are sensitivity parameters.

Compare adjacent valid samples by change in absolute gap. Ties count as comparisons only. For Forge, 123 moves approached the anchor and 117 moved away. A high price above book can persist simply because the model attributes no capitalized future services to book. Equal-market mean signed gaps in the control were +1.60% to anchor, about +2,081% to book and +23,966% to earnings. Only one instrument supported a payout mean. Do not read these as expected returns. Mean within-market Pearson correlation between latest public profit and marked capitalization was +0.624 and fell to −0.015 with reports disabled. Common trends and long runs of repeated statements affect it.

An event window covers ten steps before publication and ten from publication inclusive. The response compares the last pre-release print with the first subsequent print. Require both sides and the complete window. A volatility comparison additionally needs at least three prints on each side to compute two sample standard deviations of adjacent simple returns. Across 12 markets, 724 of 972 shock windows supported a return and only 23 supported a volatility change. Ordinary windows supplied 985 of 1,416 and 33 respectively. Equal-instrument mean response was −0.37% for shock windows and +0.40% otherwise. Mean change in within-window return SD was −0.053 and −0.015 across eight usable instruments in each group. Before and after fill counts were 1,502/1,504 and 2,067/2,062. Conditions label the economy at the underlying close, including unaffected companies. Windows overlap across companies, traders receive news later and prices can react to constraints before reports. This is an event description with severe selection on activity.

## Patterns and empirical context

The [return analysis](../../scripts/axiom/stats.py) uses sequential executions within each instrument, including multiple executions in a step. Equal-weight lag-one correlations in shocked control were −0.277 for signed returns and +0.213 for absolute returns. Without earnings they were −0.319 and −0.145. Respectively 1.99% and 0.06% lay more than three instrument sample SDs from the mean. Steady reported −0.221, +0.212 and 1.66%. The median of the 66 pairwise correlations of **sampled** same-interval returns was +0.014 in control. A negative signed lag can reflect trade direction bounce. Positive absolute lag is compatible with short bursts. Neither demonstrates sustained momentum, long memory, a fitted power law or exploitable reversal.

A liquidity drought requires three consecutive unpaired samples for a counted recovery. Control had 136 observed returns to paired quotes and a longest unpaired streak of 12 samples. An untraded interval can still have paired quotes. A bubble would require persistent upside detached from a defensible benchmark and an eventual unwind. Here large sampled anchor excursions are concentrated on the downside after insolvency. The evidence does not establish a bubble. The seeded demand, capacity and expansion conditions are exogenous. Priority effects, subsequent fills, clustered depletion and some recoveries occur through interactions. The programmed preference floor makes purely spontaneous crash claims unwarranted.

* [Cont, 2001](https://iopscience.iop.org/article/10.1088/1469-7688/1/2/304/meta) surveys distribution tails and temporal dependence. BASALT's coarse ticks, few assets and finite failure regimes make direct parameter transfer unsafe.
* [Cont, Kukanov and Stoikov](https://arxiv.org/abs/1011.6402) link short-horizon prices to changes in order flow and depth in NYSE data. Our depth imbalance is a sampled stock of orders. A causal replication would require reconstructing event-level flow at the best quotes.
* [Lee, Mucklow and Ready](https://www.acsu.buffalo.edu/~keechung/MGF743/Readings/J1.pdf) study spreads and depth around earnings. BASALT imposes publication times with heterogeneous delays. Its response counts cannot identify real information asymmetry or anticipation.

## Offline comparison

Use a locally authorized, unadjusted single-instrument sequence of positive integer transaction prices at a consistent scale. Provide a UTF-8 CSV with header `sequence,price`, 2–100,000 rows, strictly increasing sequence and at most 18 digits per field. Record origin, permission, symbol, date range, adjustments, filtering and sampling in the source field. Exclude corrections consistently. Do not combine daily closes with execution-clock estimates.

```powershell
python -B -m scripts.axiom.compare out/axiom/verified-extremes.json 9001 out/axiom/basalt-prints.csv out/local-comparison.json --source "BASALT extremes seed 42 instrument 9001 all synthetic prints minor BSC steps 1-6000, local regression"
```

The local round trip exported every fill price from cycle orders in market 9001 of extremes run 0 in arrival order. All 225 transaction prices reproduced the same 224-return summary, lag statistics and tail fraction. The comparator records the input digest and simulation state. No licensed real tape was supplied or downloaded. Real-data comparisons here are qualitative. The round trip checks measurement consistency only.
