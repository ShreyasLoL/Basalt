# Who made money?

## Funding, turnover and attribution

The [scheduler](../../include/basalt/economy/runtime.hpp) supplies a cash budget equal to the integer floor of free cash times risk basis points divided by 10,000. Existing resting commitments reduce availability. Pending buys count toward inventory limits. The conservative per-unit reservation includes the buyer fee. Institutional sizing additionally checks pending units and slices up to three. A high limit is not collateral. There is no borrowing, leverage, short sale or derivative exposure. Individual mandates apply to one instrument even though the opening portfolio can hold all twelve.

[Portfolio analysis](../../scripts/axiom/portfolio.py) reconstructs both sides of every trade from committed receipts, credits dividends to pre-step holders, tracks fees separately and checks reconstructed cash against the sampled ledger. It rejects negative holdings and verifies dividend rates against issuance. Opening lots use the issuer anchor as a cost proxy. Buys change average cost by quantity weighting. Sales realize units sold times price minus average cost per unit. Unrealized gain uses the remaining units at fresh transaction prices. Cost, profit statistics and returns use floating point. Native accounting remains integer. A complete marked valuation must reconcile to the opening proxy plus realized and unrealized gains, dividends and fee receipts less fees paid, within the larger of .001 minor units and one trillionth of wealth.

Turnover divides gross traded value by opening proxy wealth. Exposure is non-cash wealth divided by marked wealth. Position concentration includes cash as one weight alongside the market value of each position. Wealth concentration across traders is the sum of squared wealth fractions (HHI). At equality across N traders it is 1/N. A single owner gives one. The fee sink is outside trader performance and inside conservation.

## Measurement windows

A holding with no trade or a print older than 300 steps invalidates the whole mark unless quantity is zero. No bid liquidation assumption is embedded. Individual peak and drawdown use observed points, with possible unobserved troughs. Maximum drawdown is the largest fraction lost from a prior positive peak. The study's worst drawdown uses the maximum of these individual estimates. Cohort median profit uses the first and last samples where every trader is priced. At least two dates are required. Wealth fractions use the terminal sample only when complete. The last common date of the older Equilibrium report can differ from that terminal date. Exported detail includes at most 100 evenly selected investors, including endpoints. Statistics use all traders.

Net period return is last minus first observed wealth divided by positive first wealth. Dividends remain in the account. There are no exogenous investor deposits or withdrawals during these runs. For a continuous window with positive wealth, compounding subperiod returns telescopes to the same holding-period return as end proceeds divided by start capital less one. This also gives the single-period money-weighted return without intermediate external flows. Do not infer a rate per year. The mean/SD diagnostic uses only returns exactly one sampling interval apart, omits zero starting wealth and returns null with insufficient variation. It assumes no financing benchmark. A positive observed ratio can coexist with a negative endpoint return if missing marks interrupt the path.

## Evidence

In extremes run 0, participant 1 recorded 217 execution sides on 2,000 submissions. Of 600 marks, 235 were missing. From step 20 to 6,000 the investor lost 18,870 (27.02%), although realized trading gain was about 125, dividends 3,477 and turnover 0.183. Unrealized loss relative to opening cost was about 21,842. Final wealth was 50,977, with 72.43% in securities. Peak wealth was 82,416 and maximum drawdown 38.62%. The 359 adjacent returns yielded mean/SD +0.0092. Comparing complete endpoints protects against interpreting this as a profitable strategy.

Each style had 12 traders. These are actual common-window results in minor units. Whole-book exposure to failing issuers affects even traders assigned to other instruments.

| Style | Executed unit share | Passive share | Median wealth change | Final wealth share |
| --- | ---: | ---: | ---: | ---: |
| Noise | 11.50% | 9.90% | −18,495.5 | 12.65% |
| Value | 7.03% | 0% | −18,561.5 | 12.89% |
| Maker | 45.84% | 87.97% | −21,216.5 | 12.11% |
| Momentum | 8.54% | 0% | −19,276.5 | 12.53% |
| Reversion | 10.22% | 0% | −20,649.5 | 12.11% |
| Taker | 7.58% | 0% | −18,182.5 | 12.69% |
| Institutional | 1.73% | 2.13% | −19,281 | 12.41% |
| Retail | 7.57% | 0% | −18,991 | 12.61% |

Market making led transactions and lost the most by median. ID, cadence, starting holdings and signal parameters differ. Attributing a causal performance premium to style would require rotation of assignments over matched histories.

In the six-seed, 600-step ecology comparison, reducing risk to 50 bp produced median 3,749.5 participant-samples unable to afford one visible ask within budget, against zero control. Volume fell from 1,348.5 to 619. The flag ignores willingness, pending actions and inventory room. The 10% fee arm transferred median 8,225.5 and maker median profit fell from 10,214.5 to 9,891.25 with volume unchanged. Concentrating initial cash lifted median top wealth share from 1.05% to 14.65%. Concentrating shares instead produced 85.96% and volume of 316. These large shares reflect initial conditions.

Median worst drawdown reached 29.3% under contraction, 16.22% under expansion and 23.48% with an input outage, against 21.16% in control. In simultaneous distress all twelve firms failed, yet coverage was 69.86% and worst drawdown 80.55%. Quotes are a poor solvency proxy. These short studies do not establish long-term strategy rankings, endogenous inequality or risk calibration.
