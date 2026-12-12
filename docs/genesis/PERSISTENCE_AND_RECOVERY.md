# Sandbox persistence and recovery

## Checkpoint contents

A checkpoint stores genesis and an ordered command journal, with an optional validated base image. The image captures the ledger, reservations, engine state, receipts, retained observations, revision, and virtual clock at a single transition boundary. Consecutive steps can be encoded as a run. Compaction builds a new base image from the committed state and starts a fresh journal window. [Runtime image and journal](../../include/basalt/economy/runtime.hpp) · [Encoding and replay admission](../../src/economy/checkpoint.cpp)

## Commit outcomes

| Outcome | Runtime behavior |
|---|---|
| Mutation and durable replacement succeed | The staged state becomes the committed world. |
| Admission, settlement, or replacement fails before publication | The prior world remains in use. |
| Replacement is visible but durability cannot be confirmed | The runtime exposes the visible staged state with storage uncertainty and blocks further mutations until reopen. |
| A matching order ID and parameters already have a receipt | The existing result can be returned without another settlement or checkpoint write. |

A durable world holds an exclusive checkpoint-path lock during normal use. Exact order retry is scoped to the original participant, instrument, side, type, price, and quantity. A different command with the same order ID is rejected. A client that lost a response can inspect the accepted-order receipt. Step clients can also supply an expected revision. [Durable publication](../../src/economy/durable_world.cpp) · [API](API.md)

## Reopen and validate

Reopening verifies the file header, bounded lengths, and checksum. The loader checks the world checkpoint version, decodes its state, and replays the command suffix. A recovered runtime starts paused. Invalid checkpoints are kept for diagnosis. The checksum can detect corruption. It cannot authenticate the source. [Checkpoint store](../../src/persistence/checkpoint.cpp) · [Determinism](DETERMINISM.md)

Use the normal startup command to reopen the default world. Use `--sandbox-restore PATH` to resume a downloaded world by its embedded identity. The server writes subsequent commands to that path. Start from a copy in a trusted private directory when preserving the original download. A volatile world can export a recoverable checkpoint before shutdown. [World lifecycle](WORLD_LIFECYCLE.md) · [Startup configuration](CONFIGURATION.md)

The process integration checks cover lock contention, on-disk corruption, restart, exact retry after settlement, and continued execution after reopening an exported checkpoint. The economy tests separately exercise injected replacement failures and uncertainty, bounded journal rollover, and a full receipt history. [Startup checks](../../tests/genesis_startup_check.py) · [Registry checks](../../tests/genesis_world_registry_check.py) · [Native economy tests](../../tests/test_economy.cpp)
