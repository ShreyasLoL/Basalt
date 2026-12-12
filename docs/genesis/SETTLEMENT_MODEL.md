# Sandbox settlement model

## Admission

Each order names an instrument and an owner. A sell reserves its full quantity of that instrument. A buy reserves its full quantity times the limit price plus the rounded fee for one unit. This bound covers the worst fee rounding when an order fills one unit at a time. Admission checks price bounds, tick alignment, ownership, and remaining capacity. A protected market order uses the same reservation with an immediate-or-cancel limit. [Order admission](../../src/economy/exchange_world.cpp) · [Fee arithmetic](../../include/basalt/economy/fees.hpp)

## Fill and release

The resting order sets the execution price. For a fill of quantity `Q` at price `P`, the buyer pays `P × Q` minor units and receives `Q` instrument units. The seller receives the notional and delivers the units. The exchange computes the buyer fee on the fill notional and rounds it up to a whole minor unit. It transfers the fee to the configured recipient and returns excess cash reservation for the filled units. If the buyer is the fee recipient, the fee is still recorded and the cash stays with that account.

For example, a two-unit buy at a limit of 60 with a 100 basis point fee reserves 122 minor units. If it fills both units in one execution at 50, the seller receives 100 and the fee recipient receives 1. The buyer's available cash recovers 21 minor units from the original reservation. An unfilled resting remainder keeps its reservation at the original limit. Cancellation releases the remaining reservation, including any immediate-or-cancel or self-trade-prevented remainder. [Ledger settlement](../../src/economy/world.cpp) · [Fee and remainder processing](../../src/economy/exchange_world.cpp)

## Publication and retries

The staged exchange commits only after matching, settlement, fees, receipts, and the invariant checks succeed. The durable runtime saves the resulting transition before confirming it. An exact retry returns the original admission result. Receipt lookup separately reports the latest committed lifecycle, which can include fills or cancellations that happened after admission. [Persistence and recovery](PERSISTENCE_AND_RECOVERY.md) · [HTTP order contract](API.md)

The economy tests verify split rounding, price improvement, partial fills, both counterparties, fee-recipient overlap, protected orders, and failure atomicity. [Native settlement tests](../../tests/test_economy.cpp)
