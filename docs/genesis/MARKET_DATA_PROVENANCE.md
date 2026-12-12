# Market data provenance

## Sandbox observations

The Sandbox order book shows orders committed by participants or the operator. Bid and ask prices describe current commitments. Last price describes the latest settled execution. One-minute candles aggregate committed executions in virtual time. An untraded minute has no candle. Marked portfolio values and company capitalizations use actual last trades. A mark older than five virtual minutes is labelled stale. Company reference prices and scenario inputs are separate configured values. [Exchange aggregation](../../src/economy/exchange_world.cpp) · [Company observations](../../include/basalt/economy/company_observation.hpp) · [Price freshness](../../include/basalt/economy/price_freshness.hpp)

Public market reads identify the world, instrument, and revision. Historical series can omit older observations past retention limits. Index and sector history carry earlier retained constituent closes when necessary and disclose that carried prices can be stale. [API](API.md) · [Indices](INDICES.md)

## Laboratory inputs and results

An export contains finalized one-minute candles and identifies its source world, revision, instrument, seed, currency, and truncation status. CSV prices use an exact fixed-point research scale. A documented two-nanosecond offset keeps virtual candle timestamps positive for the research runner. The JSON bundle includes the dataset digest and instrument metadata. A digest identifies the bytes. It does not establish who produced a bundle.

The baseline uses a separate dataset and test ledger. Its result identifies its inputs, cost assumptions, and fill model. The exchange trades in the source dataset and the simulated fills in the result represent distinct events. The registry integration compares the exported dataset byte for byte with the baseline input and compares Sandbox snapshots before and after the run. [History export](../../include/basalt/economy/history_export.hpp) · [Baseline implementation](../../src/backtest/sandbox_history.cpp) · [Process integration](../../tests/genesis_world_registry_check.py)

## Real Markets

The local paper fixture can provide synthetic platform events, and market rows may lack a source when no event exists. Data Sources and market views surface source and quality. The Sandbox ledger and its prices stay separate from the platform's paper accounts. [Environment isolation](ENVIRONMENT_ISOLATION.md)
