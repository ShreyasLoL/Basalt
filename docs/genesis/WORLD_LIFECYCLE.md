# Sandbox world lifecycle

## Create and select

The default world comes from default genesis, a scenario preset, or an explicit genesis file. By default the server opens a checkpoint in its verified private directory. Use `--sandbox-volatile` for a world held in memory. Startup can warm up a new world before it becomes visible. Reopening a checkpoint resumes its recorded revision and virtual time.

The workstation can create additional worlds from inline or uploaded genesis or from a named scenario. There can be up to eight additional active worlds. Creation is paused and reports its applied warm-up. Durable creation requires a configured world directory. The browser selects a world by route and server instance. The HTTP `active` alias continues to address the default world. [Configuration](CONFIGURATION.md) · [Scenario presets](SCENARIOS.md) · [HTTP API](API.md)

## Run, pause, and inspect

| Status | Meaning |
|---|---|
| `PAUSED` | No paced steps are scheduled. A manual step can advance one virtual second if admission succeeds. |
| `RUNNING` | The pacing worker requests steps at the selected 1×, 10×, or 100× target. Observed speed can be lower. |
| `PAUSED_ERROR` | An automatic step failed. The last committed revision remains available along with the pacing error. |
| `RECOVERY_REQUIRED` | A checkpoint replacement could not be confirmed. Reopen the world before further mutations. |

Pause serializes with the pacing worker. An acknowledged pause leaves a stable clock until another step or play command. Orders can still change the revision while the clock is paused. A manual step can include an expected revision to prevent competing calls from both applying at that revision. [Pacing implementation](../../src/economy/paced_world.cpp) · [HTTP status and controls](API.md)

## Retention, compaction, and restart

Durable worlds save accepted changes and roll over a full command journal using a validated state image. A paused volatile world can compact its journal in memory. Compaction preserves the current revision, holdings, open orders and receipts. Each world can admit up to 100,000 distinct orders over its lifetime. The limit includes unfilled protected orders with accepted receipts. When it is reached, a new order is rejected and an autonomous step requiring new orders can stop. Exact order retries, receipt lookup, and otherwise valid cancellations still work.

The registry removes additional volatile worlds from the current server. Deleting a durable world through the registry archives its checkpoint for explicit restore. Restored durable worlds retain their economic identity. A restarted server has a fresh instance ID and clients rediscover the route. A checkpoint download can also be reopened independently with `--sandbox-restore PATH`. Use a separate copy when preserving the downloaded revision. [Durable runtime](../../src/economy/durable_world.cpp) · [Registry integration](../../tests/genesis_world_registry_check.py)
