# Operating worlds and compatibility

Read the [accounting decisions](MODEL.md) first. The [walkthrough](../handbook/01-OPERATING-ECONOMY.md) uses a smaller ledger. For a concrete configuration, create an equilibrium world and download its initial allocations with the workstation's Genesis link. Preserve integer identifiers exactly when editing JSON, especially seeds above 2^53.

## Version boundaries

| Record | Behaviour |
| --- | --- |
| Genesis 1 through 6 | Existing defaults, events and participant rules. Reject operating policy fields. |
| Genesis 7 | Require autonomous scheduling, model 11, an empty legacy event list, the two fee fields from v6 and a funded economy. The built-in normal world remains unchanged. |
| Exchange image 1 | Legacy worlds only. |
| Exchange image 2 | Require v7 and completed_periods consistent with elapsed virtual time. Rebuild operations before admitting the image. |
| World snapshot over HTTP | The existing GET /api/v1/sandbox/worlds/{world} adds operations schema 1 and participant mandates for v7. History is oldest first. Identifiers in operations are decimal strings. Money is in minor units. Unknown measures are null. |

To move from an old experiment, preserve its checkpoint. Create a separate world using a new preset or supply a complete v7 file with `--sandbox-genesis` and a fresh checkpoint path or volatile mode. Fund the new accounts by reallocating within the issue. Changing only the version is invalid. An existing checkpoint retains its embedded rules. A future change to event or decision semantics must pin another version and preserve this replay path. See [the codec](../../src/economy/checkpoint.cpp) and [admission](../../src/economy/world.cpp).

## Configuring a population

The economy object has household, period_steps (1–3600), failure_periods (1–120), publication_steps (0 through one period) and firms. Each firm tuple follows the company list in order.

```text
[company, treasury, supplierCompanyOrZero, capacity, demand, servicePrice,
 wagePerUnit, fixedLabour, dividendBps]
[participant, intervalSteps, phase, referenceTicks, inventoryLimit, strategy,
 instrument, riskBps, horizon, decisionSteps, feedSteps, sensitivity, reports]
```

The second tuple goes in participants. Supply capital through allocations and additional instrument allocations. One basis point is 1/10,000. A strategy can spend at most the configured fraction of currently free cash on a decision. The ordinary exchange enforces funds, reserved shares, buyer fees if enabled, tick size and bilateral settlement. Autonomous buys respect pending inventory. Informed decisions can use a report after its close step plus publication_steps plus feedSteps plus decisionSteps. Each personal delay can be zero through one period. The next scheduled turn can be later. A disabled feed supplies no earnings.

| Code | Behaviour |
| --- | --- |
| 0 | Noise submits seeded orders around a reference. |
| 1 | Value compares executable quotes with a personal reference. |
| 2 | A market maker supplies inventory-backed quotes. |
| 3 | Momentum follows the last two prints. |
| 4 | Mean reversion trades against deviations from a reference. |
| 5 | Liquidity takers cross visible quotes within protection limits. |
| 6 | Institutions target riskBps of the inventory limit in slices of up to three at acceptable quotes. |
| 7 | Retail accumulates single affordable units or sells above its estimate. |

The [presets](../../include/basalt/economy/default_genesis.hpp) rotate styles over twelve instruments. They disable earnings for noise, momentum and takers. Model 11 takes up to horizon eligible results (1–5), truncates mean profit to integer units, then projects that mean over the same holding horizon. Divide projected earnings times sensitivity (0–10) by 100, truncate toward zero and clamp the change to ±12 ticks. Published failure takes the reference to the three-tick floor. This is a heuristic in company profit units. Large results can saturate it. It implies neither a guaranteed holding time nor a per-share valuation.

## One virtual second

1. [WorldRuntime](../../include/basalt/economy/runtime.hpp) advances a staged copy. At boundaries it calls [close_period](../../src/economy/operations.cpp). The close includes the registered owners at entry. An unpaid labour bill suspends production and input sales. With no outside funding this leads to failure after the configured wait.
2. [Conditions](../../include/basalt/economy/conditions.hpp) use the seed and six-period block. Steady disables disruptions. Other v7 names use a rotating family starting at a seed-selected offset. Within each block the event starts in period two or three and lasts two or three periods. A contraction halves final demand. An outage quarters a supplier's capacity. An expansion raises one firm's capacity and demand by half. Fractions round down. Normal inputs resume automatically. Lost cash and failed firms stay lost.
3. Scheduled participants act by ID. A participant's eligible earnings change a temporary reference. A value-type observation supplies personal constraints, current quotes and past executions. Later IDs can see earlier fills. No participant is passed a company ledger, future close or operator snapshot. Cash credits are observable immediately. Publication delays apply to statements, not to quotes or spendable balances.
4. Orders go through the existing engine. Automatic submissions and cancellations share the unpublished step copy. A failed transaction discards it. Standalone commands retain their own transaction. The operator sees a coherent revision after successful publication. Only genuine fills affect the tape and candles.

For finer timing, the seam is the observation and decision boundary. A future scheduler can assign virtual nanoseconds, sequence and owner to deliveries, decisions and submissions, journal their ordering and persist pending messages. A client would need a restricted observation stream and authenticated order authority. The present local operator endpoint exposes unpublished data and must never serve as that stream. No external client or latency transport is included.

## Recovery cost

[Exchange restoration](../../src/economy/exchange_world.cpp) rebuilds the opening ledger and interleaves closes with settlements in time order, including quiet periods. A fill on the boundary follows the close. Compare reconstructed balances and reservations with the stored state. Reject invalid images. Retain eight closes for five observations plus up to three periods of latency. This display window does not limit reconstruction.

Operating progression and restore share a limit of the smaller of 10,000 closes and floor(20,000,000 / (accounts × instruments)). The 100,000 accepted-order limit and existing journal limits can bind sooner. Compacting renews the journal window only. Use separate worlds for longer research series and report interruptions. Floating-point workstation estimates never feed into replay.
