# 10. How a price appears

You own three shares and would sell them for at least 52 each. I am willing to pay 50. We can both announce our terms. Nobody has traded. A bid is an offer to buy. An ask is an offer to sell. An order book remembers offers still available. The last trade could have been yesterday at 65. All three prices can be true at once.

BASALT has no person at a control panel deciding the next transaction price. A trader chooses a limit, the most a buyer will pay or the least a seller will accept. Orders that cannot meet wait in the book. A new order that can meet an existing offer trades at the resting order's price. Better prices go first. At a given price, earlier orders have priority.

## Buying across several levels

Here is a small invented book. Read from the middle outward. Each block is one unit.

```text
 Sellers     55   ■ ■ ■ ■
             53   ■ ■ ■
 Best ask    52   ■ ■
             ─────────────
 Best bid    50   ■ ■ ■
 Buyers      49   ■ ■ ■ ■ ■
```

The spread is 52 − 50 = 2. The midpoint is 51. Depth at the best ask is two units. Depth on the entire displayed ask side is nine. A buyer who needs four units sends a limit of 53. It reserves 212 with zero fees. The exchange fills two at 52 and two at 53. The buyer spends 210 and receives four shares. Two reserved money units become available again. One ask at 53 remains.

The average execution price is 52.50. Relative to the first executable ask, the buyer paid an extra 0.50 per unit. That is slippage. Relative to midpoint, the buyer paid 1.50 per unit. Double that cost to express it as an effective full spread of three. Here both fills are the same size, so averaging fills gives the same result as weighting by quantity. This need not hold elsewhere.

Imagine the midpoint 30 steps later is 52. The buyer's signed midpoint move or impact estimate is +1. The realized spread is twice (52.50 − 52), or one. Check the identity 3 = 1 + 2 × 1. Other participants and news could have moved the book during those steps. The comparison measures the move after this trade. It cannot tell us exactly what would have happened if the buyer had stayed home.

**Try it.** What if the buyer limits the price to 52? Two units execute, the remaining two wait as a bid at 52 and 104 remains reserved. A cancellation now releases the remaining 104. An immediate transaction at 53 would have violated the buyer's limit. Compare this example with [the execution tests](../../tests/test_axiom_tape.py). They also cover a one-sided book. Without a bid, the midpoint and spread are undefined.

## Why anyone provides liquidity

Suppose you are willing to buy at 49 and sell at 51. You make it easier for others to trade immediately. If both orders fill in that order and there are no fees, the round trip earns two. Now suppose your purchase fills just before bad news. The next buyer only offers 30. Your willingness to hold the share is risky. A market maker does this repeatedly, shifting offers down as it accumulates stock so that buyers are more likely to take some away.

In BASALT, a maker needs actual cash for the bid and stock for the ask. A value trader might wait until the ask falls below its estimate. A momentum trader sees two consecutive prints at 52 and 50 and tries to sell. A mean-reversion trader who thinks 52 is reasonable might buy instead. Neither knows who will arrive next. The [eight-rule guide](../axiom/MARKETS.md) explains exactly how the rules differ.

A quiet market is ambiguous. The participants might agree on value. They might also lack cash, information or a counterparty. With twelve traders across twelve symbols the experiment recorded zero fills. Even one trader posting both sides cannot trade against itself. A split-second look at a book can therefore be misleading.

## A real trade in the synthetic world

Forge Equipment fails. Its owners still hold shares. The company releases the report at step 5,132. A report-reading maker later bids two. A momentum trader hits that bid at 5,288. The shares had started with an assumed price of 50. Calculate (2 − 50) / 50 = −0.96. This is where the famous 96% deviation comes from. It describes a change from an opening assumption. The exchange never computed what Forge ought to be worth.

**Engineering notes.** [ParticipantObservation](../../include/basalt/economy/participant_strategy.hpp) uses `std::optional` for a price that might not exist. A missing ask is different from a free share. Follow [the decision loop](../../include/basalt/economy/runtime.hpp) through cancellation, observation, strategy choice and submission. The trace takes the best quote immediately before each individual order. A maker can submit two orders and the first can change what the second encounters. A quote captured only once at the end of the step would give a misleading trading cost.

**Experiment.** Run the [dominance plan](../../experiments/axiom/dominance.json) with the [research instructions](../axiom/RESEARCH.md). Compare run 0 with 12. Both use seed 0. During steps 90–179 makers withdraw in run 12. Check two-sided samples and conditional spread together. Explain why a perfectly ordinary average spread can appear alongside a severe liquidity drought.

[Continue to valuation and portfolio risk](04-MEASURE-WEALTH.md)
