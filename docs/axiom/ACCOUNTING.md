# Why the steady household ran out of cash

## Observed bookkeeping

At 318672b the operator partitions 1,980,000 integer minor units among investors (1,000,000), the household (740,000) and twelve issuers (20,000 each). Investors own 1,980 BASALT shares and 10,000 shares in each of eleven other issues. Reserved assets and cash remain owned. Admission sums allocations. The engine matches existing orders, transfers stock and cash bilaterally and credits any rounded buyer fee to a funded non-operating recipient. Cancellation releases only the unused promise. Marks can change without any change in money. There are no deposits, credit lines, naked sales, external customers or financial claims on inventories.

[Production](../../src/economy/operations.cpp) commits delivered services. Current labour and old arrears go to the household. The buyer pays the producer. A downstream producer consumes one upstream unit instantly and debits supplies against the supplier's receipt. Goods cannot be stockpiled. The household's labour receivable equals unpaid corporate liabilities. A write-off cancels both claims without a cash transfer. At the third missed bill in these presets the issuer ceases production. There is no asset auction, redemption or automatic delisting. Existing shares can trade. A dividend is a treasury-to-holder transfer using pre-step ownership, including reserved shares. Whole-per-share rounding retains residual profits. The trading pool cannot spend those payments on consumption under v7.

The [independent checks](../../include/basalt/economy/circulation.hpp) use changes in balances, rather than just trusting receipt amounts. Paid labour equals current wages and fixed labour plus prior claims less closing claims and write-offs. Company cash changes by consumption less paid labour and dividends. Investor cash changes by dividends. Internal supplier bills cancel. Each issuer separately reconciles the change in cash less payables to profit plus relief less dividends. Equity is separate from market capitalization.

## Reproduction

All 20 baseline cases matched every shared economic field, excluding flags and time. The frozen Clang benchmark SHA-256 was `c66a02bcc23fd8a133e09a4536e800dde4876e3d05843f3820ce2085b138624f`. At 61e4187 we recorded every close of the two 6,000-step seed-42 runs using the original 96 traders.

```powershell
$worker = ".\build-genesis-verify\basalt_axiom.exe"
foreach ($name in "steady","equilibrium") {
    & $worker preset $name 96 | & $worker run 6000 30 0 | Set-Content -Encoding utf8 "build-genesis-verify/$name.jsonl"
}
```

| Through period 200 | Final consumption | Labour paid | Inputs billed | Dividends | Relief | Household | Treasury total | Investor total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Steady | 4266208 | 3526318 | 1483230 | 277200 | 14665 | 110 | 702690 | 1277200 |
| Shocks | 4572736 | 3833755 | 1621890 | 273240 | 7374 | 1019 | 705741 | 1273240 |

In a normal early period, 30,320 of consumption exceeds 22,920 of labour by 7,400. This drains about one hundredth of opening household cash per close. Positive margins redistribute money to holders and companies. Neither has an obligation to spend surplus on households. The steady household has 74,000 at period 90 and 271 at 100. The shock household has 214,484 and 169,410 respectively. Lower spending during contractions can delay exhaustion, even when producer profits suffer. This paired observation alone does not identify a separate effect of each shock family.

## Every first failure

All began at 20,000. Each row reports peak closing cash, start of the last uninterrupted loss spell, cash and revenue in the period just before the first missed bill, first miss, failure period and uncollectible amount. Supplier 0 means a primary producer. No series was inferred from final balances. See [issuer calculations](../../scripts/axiom/corporate.py).

| Run | ID | Supplier | Peak | Loss from | Cash | Revenue | Miss | Failed | Relief |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Steady | 11 | 0 | 40000 | 101 | 972 | 40 | 141 | 143 | 2028 |
| Steady | 12 | 0 | 39814 | 101 | 186 | 20 | 141 | 143 | 2814 |
| Steady | 6 | 0 | 40000 | 101 | 184 | 190 | 152 | 154 | 2816 |
| Steady | 9 | 6 | 35000 | 101 | 405 | 0 | 179 | 181 | 945 |
| Steady | 10 | 12 | 34915 | 101 | 15 | 0 | 179 | 181 | 1335 |
| Steady | 4 | 0 | 40000 | 101 | 528 | 550 | 180 | 182 | 2472 |
| Steady | 8 | 11 | 35000 | 101 | 55 | 0 | 180 | 182 | 1295 |
| Steady | 7 | 4 | 35000 | 101 | 390 | 0 | 183 | 185 | 960 |
| Shocks | 12 | 0 | 35320 | 128 | 890 | 220 | 169 | 171 | 2110 |
| Shocks | 11 | 0 | 35280 | 174 | 316 | 40 | 176 | 178 | 2684 |
| Shocks | 6 | 0 | 31800 | 155 | 420 | 110 | 180 | 182 | 2580 |

The seven primary failures sell at 10 with unit wage 4, capacity normally 210 and planned household demand 80. They require 167 units to cover 1,000 overhead. Direct demand alone cannot do this. The final 40 of revenue for firm 11 covers four units, yielding 24 before overhead and a loss of 976. It pays its remaining 972 against three bills of 1,000. The four downstream failures sell at 22 with input 10 and wage 7, and need 90 sales to cover 450 overhead. All four lose their single supplier. Their pre-miss production and input expense are zero. Their loss spells already began during rationing. Supplier loss prevents a rebound but cannot explain the entire loss spell. None of these eleven failures was caused by running out of issued shares or a bookkeeping discrepancy.

## Intervention decision

Test rotating first access to household spending separately from a labour profit share. The first redistributes scarce orders. The second gives workers part of profitable production as a same-period cash bonus, reducing retained surplus before dividends. Neither creates currency. Test temporary disruptions, issuer cost pressure and maker withdrawal through versioned rules. Keep service expiry and single-supplier exposure visible. Inventory turnover, leverage and recovery via refinancing are undefined. The causal tests must include controls without a rule change.
