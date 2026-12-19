# Calibration decision and independent evaluation

**Retain the Equilibrium presets.** The optional redistribution policy materially changes outcomes. It fails the liquidity criterion and does not rescue companies under the combined stress. Preserve it as an experiment.

## What was decided in advance

The [protocol](DESIGN.md) specified a multi-objective screen. After 84 training runs, the [decision at f8ec171](TRAINING.md) locked rotating first access plus a 50% worker share of positive surplus. Validation uses seeds 101, 202, 307, 409, 503, 607, 709 and 811, with no overlap with training. Evaluation uses trading enabled, 96 traders, 6,000 steps, 200 closes and samples every 30 steps. The holdout crosses lower initial purchasing power (430,000) with fixed expenses increased by 45% at periods 30–119. It uses the same evaluation seeds. It is a new scenario, not eight additional independent seed draws. Follow-up ablations and factorial trials are exploratory.

## Medians across eight seeds per cell

| Scenario and arm | Failed | Final sales summed | Paid labour | Units traded | Paired samples | Largest anchor gap | Worst drawdown |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Steady original | 8 | 4,266,208 | 3,526,318 | 9,134.5 | 59.06% | 98% | 65.48% |
| Steady candidate | 0 | 6,056,884 | 5,319,386 | 7,374.5 | 48.56% | 28% | 8.90% |
| Shocks original | 3.5 | 4,519,969 | 3,780,120.5 | 10,469.5 | 58.00% | 98% | 46.56% |
| Shocks candidate | 0 | 5,522,092 | 4,987,397 | 10,063.5 | 48.75% | 28% | 24.42% |
| Combined control | 10 | 3,427,118 | 2,997,505 | 9,311 | 52.15% | 98% | 71.79% |
| Combined candidate | 10 | 3,699,293 | 3,476,394 | 9,047 | 50.88% | 98% | 73.33% |

Final sales exclude intermediate input transfers. The frozen single seed 42 had failures 8 and 3, and a 96% gap in both scenarios. Different seeds can reach one tick, yielding 98%. [Price mechanism](VALUATION.md) and [supply mechanisms](SUPPLY.md) explain these observations. A lower gap largely reflects fewer reported failures. Neither the book nor the exchange clamps prices toward the opening anchor.

## Paired evidence

The change is candidate minus control **within the same seed**. Parentheses are exploratory percentile intervals for the mean difference. They need not equal a difference of medians.

* Steady has exactly one distinct operating path per arm. Sales rose by 1,790,676 and failures fell by eight in every comparison. No interval is justified for identical paths. Mean two-sided coverage fell 10.45 percentage points (−11.28 to −9.72). Median traded volume fell 19.27%, close to the 20% flag.
* Under shocks, failures declined by 3.5 on average (−3.875 to −3.125). Sales rose by 1,001,365.5 (960,373 to 1,042,160). Coverage fell 8.79 points (−9.91 to −7.79). Every evaluated seed lost more than five points in each ordinary scenario. Trading volume fell by 424.875 units on average (−509.39 to −335.25).
* Combined stress gave mean extra sales 259,770 (221,896 to 286,703) with zero difference in failures in every pair. Mean worst drawdown changed by +1.13 points (−0.21 to +2.52), and individual changes ranged from −1.78 to +4.04. Redistributing surplus cannot help much when the surplus disappears.

The median number of complete mark dates out of 200 was 50 in both steady arms and 88.5 versus 133 with shocks. Only one shocked candidate run and no other ordinary validation run had complete terminal trader marks. Final wealth concentration therefore cannot establish a candidate advantage. Drawdowns observed over incomplete paths can miss losses. A daily-looking curve would overstate the information available.

## How to read the statistics

[Statistics](../../scripts/axiom/stats.py) operate on finite observations. Quantiles interpolate between sorted values at index p(n−1). Sample variance uses n−1. The interquartile range is Q3 minus Q1. Zero denominators, insufficient variance, fewer than three matched points for Pearson and unsupported valuations return null. Conditional instrument metrics average the valid instrument means within a run, equally weighted. Their companion fields ending in `_markets` give instrument coverage. Count fields usually sum, and maximum excursions and worst drawdown use extremes. See [market measures](MARKETS.md) and [portfolio windows](RISK.md).

The Monte Carlo unit is a complete seeded run. Report means estimate expectations over the chosen seed set. Effects store matched differences, their mean and median, fraction positive, and mean divided by sample SD where defined. Missing pairs do not become zeros. The bootstrap draws n matched differences with replacement 2,000 times using Python Random seeded with 181 over sorted seed tokens. Interpolate the 2.5th and 97.5th percentiles of the means. With fewer than five values or a constant sample, suppress the interval. The bootstrap stream is separate from world generation. Study seeds are deterministic choices. Their structural dependence, small sample and finite scenarios limit generalization. No claim of statistically significant differences follows from the many metrics and interventions. No correction for multiple testing was applied. New selections require fresh evaluation seeds.

## Separate questions

| Claim | What these experiments support |
| --- | --- |
| Software correctness | Observed tests, stress limits and process recovery cover the exercised paths. They cannot prove absence of defects. |
| Accounting | Native invariants, matched receipts, dividend reconstruction and reconciled closes support conservation. Market wealth is allowed to change. |
| Reproducibility | Matched frozen rows, state digests and selected restores support repeatability within [specified bounds](TRUST.md). |
| Performance | [Measured horizons](PERFORMANCE.md) depend on cadence, population and retained state. |
| Economic coherence | Constrained exchange and causal cash flows coexist with one household, fixed supplier links, priority bias and no liquidation. |
| Empirical resemblance | Some clustered movement and illiquidity occur. No quantitative fit to real data. |
| Prediction | No real-world forecasting evidence. |

[Study identities](reference/studies.csv) · [Medians](reference/medians.csv) · [Paired effects](reference/effects.csv) · [Performance](reference/resources.csv). Empty fields denote missing estimates. Use the full snapshot to audit each denominator.
