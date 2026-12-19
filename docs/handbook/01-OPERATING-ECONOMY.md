# 8. Follow money through an operating company

Imagine a farm, a shop and one household. The farm pays the household for work. The shop pays the farm to supply an input. The household pays both businesses for services. A share in the farm lets its owner receive a distribution if the board’s rules permit one. Buying a share from another investor pays that investor. The farm receives nothing from that exchange.

## Open two practice worlds

Use the Sandbox world selector and create two volatile worlds. Pick **steady** for one and **equilibrium** for the other. Give them different names, the same seed of 42 and zero warm-up steps. Keep them paused. To launch a single disposable example from a Windows Release build, use the following from the repository root.

```powershell
.\build-genesis-verify\basalt_server.exe --port 8181 --sandbox-volatile --sandbox-scenario equilibrium --sandbox-seed 42 --sandbox-warmup 0
```

Open the local workstation at http://127.0.0.1:8181/ for that command. Use Companies for the operating statements, Events for recent closes and releases, Ownership for accounts and Overview for book quality. If using the selector, verify the active world name after each switch. Volatile runs lose their state on server exit.

The built-in economy has 96 trading accounts and 12 companies. The household and 12 company treasuries are another 13 accounts. Start with the sums. Traders hold 1,000,000 minor units in total, the household has 740,000, and each company starts with 20,000. Together they hold 1,980,000. All shares belong to traders. [Allocation code](../../include/basalt/economy/default_genesis.hpp)

## Work out one close by hand

Here is the smaller example from [the tests](../../tests/test_equilibrium.cpp). The household starts with 600. The two companies have 100 each and the investors have another 200 between them. Ignore dividends for the first calculation.

1. The farm owes 4 for fixed labour. The shop owes 3. Both pay the household. It now has 607.
2. The farm has capacity for eight services. It sells two to the household for 5 each and pays 2 in wages for each. It can still supply six services.
3. The shop wants eight inputs but can buy only six. It pays the farm 30. The farm pays 12 more in wages to make those inputs.
4. The shop pays another 6 in wages. It sells the six finished services for 10 each to the household.

| Account | Cash calculation | Ending cash |
| --- | --- | ---: |
| Farm | 100 - 4 + 10 - 4 + 30 - 12 | 120 |
| Shop | 100 - 3 - 30 - 6 + 60 | 121 |
| Household | 600 + 7 + 4 - 10 + 12 + 6 - 60 | 559 |
| Investors | No payments this time | 200 |

Add the last column. You should find 1,000. The farm earned 20 and the shop earned 21. The household spent 70 on final services. Adding up both companies’ revenue gives 100 because it counts the shop’s input purchase too. That extra 30 tells you about the supply chain. Counting it again as final consumer spending would overstate output.

**Try a shortage.** Reduce farm capacity to two. The direct buyers arrive first, leaving zero units for the shop. Its sales become zero, but it still owes 3 for labour. Find the two capacity checks in [produce](../../src/economy/operations.cpp). Ask how the result could change if a different customer got priority.

## Why equity can be negative

If the farm owes 110 and can pay only 100, it has zero cash and owes 10. Its accounting equity is minus 10. The household has a claim for 10, which it cannot spend. After two more unpaid bills of 110 the claim reaches 230. With a three-period failure rule, the farm closes and the household writes off the claim. The ledger still has the same amount of money.

A failed company can have an old trade price. A trade measures what someone paid. The balance sheet measures resources and obligations. The operator can inspect them side by side. Neither a failure nor a good earnings report edits a market candle.

## Who gets a dividend?

Return to the healthy example. Give the farm ten shares, four held by one investor and six by the other. Set its payout to 100%. Its 20 profit allows 2 per share, so they receive 8 and 12. If four shares are waiting in a sell order, the owner still receives 8. If one was sold before the close, that owner receives 6. With 21 profit and ten shares, 1 would remain with the company.

Find the payment code in [distribute](../../src/economy/operations.cpp). For the timing rule, read [step scheduling](../../include/basalt/economy/runtime.hpp) and then the test named ImageRebuildInterleavesOperatingCashAndExecutedTransfers. Explain why using today’s share ownership for every past dividend would corrupt a restored balance.

## Why a trader might ignore news

A default period ends every 30 virtual steps. Step 30 produces statements. The first release is at 32. An investor with a four-step feed delay and three-step reaction delay is eligible at 39. If that investor acts only every ten steps at phase zero, the first decision using the news is at 40. Another investor may have no earnings feed at all.

**Exercise.** Compare a company at step 30 with its owners’ latest eligible report in Ownership. Advance to 32 and inspect two participants with different delays. Which one could incorporate the report? Read [earnings_at](../../include/basalt/economy/disclosure.hpp) and [the strategy rules](../../include/basalt/economy/mandate.hpp). Explain why the latest eligible period can change even if no order was submitted.

## Read a result critically

An order buys two units at 20 and two more at 23. It pays 86. Four units at the first fill price would have cost 80. The extra 6 spread across four units gives a sweep cost of 1.5 per unit. The signed move between the two prints is +3 for this buyer. You cannot infer whether a different order would have faced the same book later. [Market measures](../../include/basalt/economy/market_quality.hpp)

Run the [paired experiments](../equilibrium/EXPERIMENTS.md). Compare two worlds at the same step. Check how often both sides offered prices and how many observations had fresh marks. A missing profit number can be evidence of a thin market. Write one claim the measurements support and one question that needs another experiment.

[Continue to chapter 9 and reconstruct an actual close](02-FOLLOW-THE-CASH.md).
