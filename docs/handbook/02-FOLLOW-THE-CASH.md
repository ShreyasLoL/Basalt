# 9. Can everyone get richer in a closed world?

Start with a pencil. Draw three boxes headed households, businesses and investors. Write 740,000, 240,000 and 1,000,000 inside. Each number counts tiny money units (100 make one BSC). There are exactly 1,980,000 units. Imagine physically moving coins between the boxes. If a supplier and a shop both belong to the businesses box, paying an invoice inside it cannot change the total in the box.

Now put 1,980 ownership certificates for Basalt Materials next to the coins. The market might price them at 50 apiece today and 40 tomorrow. At 50, all the certificates together have a quoted worth of 99,000. At 40, it is 79,200. The missing 19,800 of **market value** never had to be a pile of coins. It was an estimate based on the price at which a small quantity changed hands. A mass sale might realize much less.

This distinction lets you explain BASALT to someone who has never invested. A simulated economy can lose wealth without losing a single unit of currency. It can also run out of customers with cash while remaining perfectly balanced.

## The first month, without a real calendar

One operating period is 30 simulation steps by default. It need not correspond to a month. Here is the actual first close of the seed-42 Equilibrium study. Basalt Materials sells a service to the household and an input to Slate Systems. Each delivered service disappears when used. Capacity is a limit on work, so unused capacity cannot be sold out of a warehouse later.

```mermaid
flowchart LR
 H[Household] -->|240 × 20| M[Materials]
 H -->|260 × 32| S[Systems]
 S -->|260 × 20| M
 M -->|3,000 wages + 2,200 fixed| H
 S -->|1,820 wages + 450 fixed| H
 M -->|1,980 dividend| I[Shareholders]
```

**Revenue** is what comes in from sales. **Profit** is what remains after costs. Materials uses 500 of its 600 available units, or 83.33%. It collects 4,800 directly and 5,200 through Systems. Producing each unit costs six in wages. A fixed payroll bill of 2,200 arrives even if nobody buys. Its operating profit is therefore 10,000 − 3,000 − 2,200 = 4,800. Profit divided by revenue is its margin, 48%.

Systems collects 8,320 from the household. Each of its 260 units costs 20 for the input and seven for labour. Its profit is 8,320 − 5,200 − 1,820 − 450 = 850. Margin is about 10.22%. If you counted the 5,200 invoice as additional household consumption, you would count the input twice.

A dividend distributes part of profit to the owners. Materials can budget half of 4,800, or 2,400. Divide by 1,980 shares, keeping only whole minor units. Each share gets one and 420 of that budget stays in the company. Closing cash becomes 20,000 + 4,800 − 1,980 = 22,820. Systems earns a profit too, but its budget cannot pay even one unit per share. It retains all 850.

Across all twelve firms, the household spends 30,320 and receives 22,920. It ends at 732,600. Companies end at 245,420. Investors end at 1,001,980. Sum these three numbers. Check that the 11,200 in supplier payments did not change your answer.

## When cash and profit disagree

Consider an illustrative company with 400 in cash, a fixed bill of 1,000 and no sales. It pays 400. The remaining 600 is a **payable**, money owed. Its bank balance is zero but its net assets are −600. Its loss was 1,000. The household has a claim for 600, not 600 it can spend. If the company misses three consecutive bills in this preset, it stops operating. The remaining debt and matching claim are written off together. The removal of a claim does not give cash to either party.

A rough **runway** divides cash by how much cash was lost in the latest period. With 4,700 left and a loss of 450 per period, a firm can cover ten more full bills, then part of an eleventh. The model's failure rule includes missed payments, so running out of cash and failing occur at different times. If cash is rising, this calculation has no useful denominator.

## Why a supplier matters

Try the [supply plan](../../experiments/axiom/supply.json). In run 19 the sole supplier of Systems stops at period 10. Systems has cash and customers but cannot deliver. Materials fails in period 32. Systems survives until 73 on earlier savings. In run 43 the cut lasts five periods and both restart at 15. The order of events helps you distinguish a supplier problem from an independent drop in demand. Compare against run 7, which has the same seeded background conditions.

**Engineering notes.** Read [produce and operate](../../src/economy/operations.cpp). A C++ reference like `World&` lets the function change the staged world. A `const FirmPolicy&` gives read-only access without copying a policy. The minimum of several integer limits decides how much can actually be delivered. Look for the check on the supplier's payroll and the transfer of its invoice. Then follow [circulation](../../include/basalt/economy/circulation.hpp). It compares changes in balances with the reported flows. If the code only added the amounts it intended to transfer, it could miss a transfer posted to the wrong account.

**Exercise.** A primary firm earns 10 per unit, pays four for labour and owes 1,000 fixed. Compute the smallest whole number of sales needed to avoid a loss. Its household demand is only 80. Where can additional orders come from? Divide 1,000 by six and round up to get 167. The shortfall is 87 input orders. If its only downstream customer is short of cash, the supplier is vulnerable too.

[Continue to the order book](03-READ-THE-BOOK.md) · [Actual failure records](../axiom/ACCOUNTING.md)
