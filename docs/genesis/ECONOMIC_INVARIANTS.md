# Sandbox economic invariants

## Ownership

- The sum of cash held by all accounts equals the issued currency supply. Fees are transfers inside that supply.
- For each instrument, the sum of owned units equals its issued quantity. Reserved units are included in ownership.
- Cash and inventory reservations never exceed the amount owned. Available balances are ownership minus reservations.
- An account's reservation totals equal the sum of individual reservations for that account and instrument. Each reservation identifies an existing participant, instrument, and order. Arithmetic rejects overflow.

`World::create` proves opening allocations. `World::verify_invariants` independently totals ownership and reconciles reservations. [Ownership implementation](../../src/economy/world.cpp)

## Matching and settlement

Every resting order has a matching working-order entry, reservation, and accepted receipt. Instrument, participant, side, price, and remaining quantity must agree. Working buy reservations equal remaining units multiplied by the maximum reserved cash per unit. Working sell reservations equal remaining units of that instrument. A fill moves units to the buyer and cash to the seller. A buyer fee moves cash to the designated recipient, and any excess buy reservation is released. A cancellation releases the unfilled reservation.

The exchange stages its updates privately and checks the ledger and matching engine before publishing. Recovery additionally validates the serialized image and reconstructs history indexes. The integrity endpoint returns ledger and exchange results along with the observed revision. [Exchange implementation](../../src/economy/exchange_world.cpp) · [HTTP contract](API.md)

## Verification coverage

The economy tests exercise insufficient capital, insufficient inventory, cancellation, partial fills, price improvement, fees, and self-trade prevention. The five scenario stress cases check ledger and exchange invariants at every hundredth step and verify continued operation after replay and image recovery. The multi-world registry process test sums each reported open order's reservations and reconciles the totals with the owner balances in an actual server snapshot. These checks cover the recorded fixtures and observation intervals. [Economy tests](../../tests/test_economy.cpp) · [Registry integration](../../tests/genesis_world_registry_check.py) · [Determinism coverage](DETERMINISM.md)
