# What changes when companies trade services?

The experiment pairs the same population, seed, balance sheets, trading rules and operating policy with and without seeded shocks. Both groups trade real orders in the synthetic exchange. Steady still has expenses, production and finite buyers. A control can run short of funds.

## Reproduction

Use a Windows Release build from the repository root. Adjust the executable path for another CMake generator. The script uses Python's standard library. Keep seeds as strings when loading CSV into a spreadsheet.

```powershell
cmake --build build-genesis-verify --target basalt_world_bench --parallel 3
$bench = ".\build-genesis-verify\basalt_world_bench.exe"
python scripts/equilibrium_experiment.py --bench $bench
python scripts/equilibrium_experiment.py --bench $bench --seeds 42 --steps 6000
python -B tests/test_equilibrium_experiment.py
foreach ($case in @("12 1200","48 1200","192 1200","384 600","768 300","1200 120")) {
    $count, $steps = $case.Split(" ")
    python scripts/equilibrium_experiment.py --bench $bench --seeds 42 --traders $count --steps $steps
}
```

For a single run, use `& $bench --economy equilibrium 42 96 3000`. The [harness](../../src/bench/equilibrium.hpp) starts at step zero without warm-up. No manual commands occur, so revision equals elapsed steps. Each 30 steps and at the end it checks ownership and exchange integrity and samples all twelve markets. A failed step or integrity check stops the run. After timing it restores an image and compares the operating history. Timing includes sampling and excludes construction, final image recovery, file storage and the network.

## Reading the columns

* Volume is the sum of increases in lifetime traded units. Idle measures the fraction of instrument intervals with no new volume. Paired measures the fraction of instrument snapshots with both bids and asks, even if both belong to one maker. Mean spread uses paired observations only. Mean depth sums both displayed sides per observation.
* Max deviation is the largest absolute fractional distance of sampled executions from the initial reference of 50 in these unit-tick presets. It does not measure peak-to-trough loss. The tape flag shows whether a sampled market lost older prints from the retained window.
* Terminal statistics use the last retained executions in each market (up to 1,000). Volatility is the sample standard deviation of consecutive simple returns in basis points. Sweep cost weights the extra cost against the first retained fill of each incoming order by units. Signed move averages consecutive price differences multiplied by +1 for an incoming buy and −1 for a sell. The latter is a market impact proxy affected by the spread and prior activity. Each statistic is averaged over eligible markets with its own count. A missing value differs from a measured zero.
* Total trader wealth uses cash including reserves and exchange-marked holdings. Exclude household and treasury accounts. Skip the entire observation if anyone lacks a complete valuation or any required mark has unknown age or is older than 300 virtual seconds. Marked and missing samples reveal coverage. First and last mark are the comparable steps within a run. Min and max P&L measure individual changes in minor units between these observations, including distributions and unrealized gains. Worst drawdown is the greatest individual fall from a running peak divided by that peak. Fewer than two observations leaves these measures blank.
* Wealth HHI sums squared wealth shares at the last complete observation. Equal shares give 1/N. Top share is the largest. Mean sales HHI averages squared-share sums over positive final-sales periods. Intermediate billing is excluded. Leader style uses the strategy codes in [the architecture](ARCHITECTURE.md). Each execution contributes two filled sides, measured in units from all order receipts. The largest style share measures participation, not investment performance.
* [Review flags](../../scripts/equilibrium_experiment.py) use idle ≥50%, paired <25%, absolute price deviation ≥90%, top wealth share >5/N, leading style >50%, any failed firm, fewer than two complete marks or a final comparable mark over 300 steps behind the end. Failure flags require the terminal columns. They never change orders. An absence of flags cannot establish stability. The ±12-tick preference clamp and bounded strategies already restrict excursions.

## Three paired seeds

[Measured CSV](runs.csv) includes these Windows Clang Release observations and the 12-trader control. Here MAX means 18446744073709551615. Each main run has 96 traders, 3,000 steps and 100 closes.

| Seed | Conditions | Units | Paired | Spread | Volatility, bps | Signed move | Fresh samples | Worst drawdown |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | Steady | 5,280 | 53.6% | 3.92 | 703 | 1.14 | 43 | 6.2% |
| 0 | Shocks | 6,236 | 54.3% | 3.71 | 730 | 0.83 | 78 | 25.5% |
| 42 | Steady | 5,316 | 52.8% | 3.93 | 733 | 1.16 | 50 | 6.1% |
| 42 | Shocks | 6,321 | 50.9% | 3.50 | 754 | 0.85 | 71 | 25.3% |
| MAX | Steady | 5,260 | 54.8% | 3.75 | 689 | 1.09 | 44 | 5.6% |
| MAX | Shocks | 6,246 | 53.6% | 3.45 | 753 | 0.85 | 82 | 23.6% |

All three shock runs traded more units and showed larger sampled drawdowns. Their comparable windows lasted longer. For seed 42 the last complete valuation was at 1,500 in steady and 2,400 with shocks. Comparing their P&L as if both ended at 3,000 would be misleading. Seed 0 with shocks had individual changes from −8,673 to −3,879. Marked wealth can fall for everyone while cash is conserved.

All six runs measured zero sweep cost. Small orders rarely need several price levels here. The independent two-level test measures a nonzero 1.5. No company failed in these six runs. The steady household ended with just 271 of its initial 740,000, consistent with initial net spending of 7,400 per period and eventual rationing. Profits can accumulate in treasuries and investor accounts without returning to consumers. Treat depletion as an economic limitation. A new recycling or spending rule would require its own funded transfer model and version.

## Following the same seed for another 100 periods

The 6,000-step rows in [runs.csv](runs.csv) extend the 96-trader seed-42 experiment. Both simulations completed and passed the harness integrity and recovery checks.

| Conditions | Units traded | Household cash | Failed firms | Mean sales HHI | Last comparable step |
| --- | ---: | ---: | ---: | ---: | ---: |
| Steady | 9,143 | 110 | 8 of 12 | 0.241 | 1,500 |
| Shocks | 10,705 | 1,019 | 3 of 12 | 0.187 | 6,000 |

Both runs recorded a maximum deviation of 96% and truncated trade histories. A failed firm loses its operating capacity while its stock can still trade. The published failure signal takes informed references to three ticks. The exact execution still depends on a willing counterparty. The steady drawdown statistic covers only the early part of the run. It cannot describe the later failures. The shock run's sampled worst drawdown reached 46.1%.

An earlier 100% absolute-deviation screen could miss almost complete losses at positive prices. The review threshold was lowered to 90% after observing this limitation. All saved flags were recomputed with the revised rules, including stale windows and failures. This is exploratory screening. Neither measurements nor simulation rules were changed to obtain these flags.

## Where activity broke down

[Population CSV](population.csv) records the same model before the extra terminal columns were added. Each row below uses seed 42 with shocks. Counts above 192 use shorter horizons because the observed cost per step rises sharply. The paired control rows are in the files.

| Traders | Steps | Units | Paired | Idle | Maker share | Elapsed s |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 12 | 1,200 | 0 | 16.7% | 100% | — | 0.14 |
| 48 | 1,200 | 564 | 29.4% | 51.7% | 38.0% | 0.90 |
| 96 | 3,000 | 6,321 | 50.9% | 4.0% | 45.8% | 9.55 |
| 192 | 1,200 | 5,780 | 77.1% | 2.7% | 49.9% | 11.15 |
| 384 | 600 | 6,115 | 92.5% | 2.9% | 53.3% | 22.64 |
| 768 | 300 | 5,965 | 98.3% | 1.7% | 54.0% | 42.39 |
| 1,200 | 120 | 3,449 | 100% | 0% | 52.1% | 41.36 |

At 12 traders each instrument has one scheduled agent. Self-trade prevention leaves no counterparty. At 48 the rotating assignment supplies only four styles per instrument. Neither population had a complete common valuation. At 384 and above, makers exceeded half the filled sides in both scenarios. Their two-sided quoting and six-step schedule give them more opportunities than the other styles. Investigate cadence and composition independently before attributing this to skill. Increasing count changes per-person endowments too. These are single local timings with variable background load and unequal horizons. They do not establish a maximum capacity or a scaling law.
