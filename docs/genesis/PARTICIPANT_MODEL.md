# Sandbox participant model

Participants own separate cash and instrument allocations. A configured participant selects one instrument and a schedule defined by an interval and phase in virtual seconds. Other accounts can hold and trade assets without an autonomous strategy. The default world has 100 allocated accounts, with six strategy families distributed across twelve markets. The genesis and participant model versions are stored with the world and determine validation and replay behavior. [Genesis configuration](CONFIGURATION.md) · [Default population](../../include/basalt/economy/default_genesis.hpp) · [Ownership model](../../include/basalt/economy/world.hpp)

## Decision rules

| Family | Decision at a scheduled visit |
|---|---|
| Noise | Draws a reproducible side and limit within two ticks of its configured reference. |
| Market maker | Quotes one unit on each funded side and shifts both prices according to held inventory. |
| Momentum | Uses the direction of the last two completed executions and crosses an available quote in that direction. |
| Mean reversion | Uses the latest completed execution relative to its reference and requires an executable quote at or inside that reference. |
| Value | Uses its own reference as a limit when a visible opposite quote is strictly more favorable. |
| Liquidity taker | Draws a reproducible side and attempts to cross a visible quote within its two-tick protection band. |

The decision functions receive the strategy's own parameters and available resources, the two latest executions, and the current best quotes. They cannot query other accounts or future events. A scenario event that is active for the selected instrument can adjust the effective reference, jitter and cadence before a decision. The researcher interface has separate access to inspect accounts and configured events through the local Sandbox API. [Decision functions](../../include/basalt/economy/participant_strategy.hpp) · [Scenario inputs](SCENARIOS.md) · [Researcher API](API.md)

## Scheduling and settlement

A world step visits due participants in ascending ID order. For each one it cancels live orders created by that participant's prior scheduled visits, reads the staged market and computes new decisions. Earlier participants in the same step can change the next participant's observations through real fills and cancellations. The scheduler leaves manual orders in place. From model 10, an autonomous buy considers both settled inventory and the remaining quantity of that account's same-instrument working buys when checking the configured inventory limit. Manual submissions use the exchange's admission and reservation checks. [Step implementation](../../include/basalt/economy/runtime.hpp) · [Inventory-risk projection](../../include/basalt/economy/participant_risk.hpp)

An autonomous decision is an order intent. The same exchange used for manual orders reserves ownership, matches eligible orders and settles both sides. A failed participant cycle leaves the staged exchange unpublished. Strategy references and scenario parameters influence order placement. Market prices and historical observations come from completed executions. [Settlement model](SETTLEMENT_MODEL.md) · [Market observation provenance](MARKET_DATA_PROVENANCE.md)

## Exercise

Open a disposable default world, pause it and inspect one account with a scheduled strategy. Compare its schedule, position, open orders and reservations with the selected book. Step through its next scheduled visit and verify which reservations were replaced, whether another account settled a fill, and how its observation revision changed. Run **Check ledger and exchange integrity** after the transition. The native suite covers resource exhaustion, quote replacement, deterministic replay, pending-buy limits and extended conservation across presets. [Economy tests](../../tests/test_economy.cpp) · [Determinism](DETERMINISM.md)
