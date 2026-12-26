# Project Chronos

Chronos runs a deterministic event-driven market in the [desktop workspace](DESKTOP.md) and the offline research worker. Start with [the three-trader race](../../experiments/chronos/race.json). A seller offers one unit. Two buyers send identical bids 99 ns later. Only one can buy it. The input specifies when participants send messages. Exchange priority depends on when those messages arrive.

## Run in the desktop app

Choose **Research Laboratory → Chronos**. Load **Liquidity race**, select **Run from start** and pin the result to compare an alternative. The [desktop guide](DESKTOP.md) covers event stepping, checkpoints, editing orders and running paired trials.

The [Nexus walkthrough](NEXUS.md) adds persistent projects, playback, branching, whole-run event search, balance checks and a supply interruption. Follow the [research guide](RESEARCH.md) for strategy comparisons and the [offline guide](OFFLINE.md) for batch runs and complete receipt history.

## Run the offline worker

Use a configured CMake build directory. The examples use Windows PowerShell with a single-configuration Release build. With Visual Studio add `--config Release` when building and use the executable under `Release`.

```powershell
cmake --build build-genesis-verify --target basalt_chronos_worker basalt_chronos_tests
$worker = '.\build-genesis-verify\basalt_chronos_worker.exe'
$inputFile = 'experiments/chronos/race.json'
$result = Get-Content -Raw $inputFile | & $worker | ConvertFrom-Json
$result.summary
$result.trace | Where-Object phase -eq settle | Select-Object time_ns,entity,trades,slot
$result.observed.waiting
```

With tie seed 42 the seller arrives at 11 ns and rests at 31. Both buyers arrive at 110. Actor 13 completes service at 130 and takes the unit. Actor 25 waits 20 ns and posts a bid at 150. To reverse the result, add `"profiles": [{"actor":25,"paths":{"order":"9"}}]` inside `config`. Actor 25 now arrives at 109, an advantage of one simulated nanosecond. The unchanged service duration still applies. No host clock is used to choose the winner.

[The operating scenario](../../experiments/chronos/operating.json) activates 96 traders and all 12 instruments. Run it through the same pipe. Inspect `summary` for trades, rejects and deliveries, `observed` for experienced timing, and `checkpoint` for a reproducible stopping point. A full operator trace can include other accounts and future inputs. Keep these artifacts private. The desktop uses a guarded local simulation endpoint. It cannot place orders in the live Sandbox or a brokerage account.

## Worker contract

One bounded JSON document enters standard input. Success returns one JSON document. Invalid requests or failed transitions write diagnostics to standard error and exit 2. Check exit status before trusting output.

| Request field | Meaning |
| --- | --- |
| `schema` | Required integer 1. |
| `config` or `resume` | Supply exactly one. A resume value is a previously emitted checkpoint object. |
| `until_ns` | Required absolute inclusive horizon, canonical decimal string. |
| `max_events` | Optional per-invocation event budget, default 2,000,000. The same maximum applies cumulatively including replay. |
| `trace_limit` | Optional number of newly executed events to include. Default 0, maximum 4,096. Trace collection also stops once the size threshold of 8 MiB has been reached. |

The output status `horizon` means no pending event is due through the requested time. `event_limit` means due work remains. Increasing a per-call budget cannot exceed the lifetime ceiling. A checkpoint with two million committed events is terminal for this worker. Pending events after the horizon are normal.

### Config version 1

Only `version` is required. All keys are checked. Input is limited to 2 MiB, 24 nesting levels and 1 MiB for canonical config. Reject duplicate keys, invalid types, unknown fields, negative time, inexact durations and invalid ownership. Client orders use positive JSON-safe integer IDs up to 9,007,199,254,740,991. Research output can include larger 64-bit numbers. Use a lossless JSON implementation for checkpoint round trips.

| Config | Default and constraints |
| --- | --- |
| `scenario`, `population` | `equilibrium` or `steady`, default equilibrium with 96 traders. Range 12 to 9,987. |
| `autonomous`, `cadence_ns` | True and `"1000000000"`. The positive cadence unit scales preset participant intervals and phases. |
| `economy_seed`, `latency_seed`, `strategy_seed`, `tie_seed` | Independent unsigned 64-bit integers, each defaulting to 42. |
| `capacity`, `cascade` | Maximum pending events and dispatches at one timestamp. Both default to 100,000 and accept 1 to 1,000,000. |
| `service_limit` | Includes the current service and all waiting instructions, default 1,024, range 1 to 100,000. |
| `defaults` | Nine paths, each defaulting to zero. |
| `profiles` | Array of unique `actor` and `paths` objects. An override replaces only the paths named. |
| `commands` | Sealed list of up to 10,000 timed commands. No commands by default. |
| `windows` | Up to 16 event interventions. Required fields are `actor`, `after`, `length`, `effect` and `extra_ns`. See [halt.json](../../experiments/chronos/halt.json). |
| `production` | One operating intervention. Set `firm` to 1–12 or 0 for all, `start` and `periods` to 1–10,000. The capacity, demand and overhead multipliers use 10,000 for unchanged. See [supply.json](../../experiments/chronos/supply.json). |
| `rules` | At most one policy override per actor. Specify `actor`, `strategy` (0–7), `risk_bps` (0–10,000), `reports` (boolean), `horizon` (1–5), `sensitivity` (0–10) and `max_spread` (0 disables the filter). |

The intervention types are `halt`, `buy_freeze`, `withdraw`, `liquidate`, `reports`, `quotes` and `service`. The final three require positive extra nanoseconds. The other four require `"0"`. Choose actor 0 to apply a window to all traders. An `after` value of 10 and a `length` of 5 applies to the next five committed events, revisions 11 through 15. The [timing rules](SEMANTICS.md) explain when each effect takes hold.

Paths are `public`, `market`, `observe`, `compute`, `order`, `service`, `cancel`, `report` and `ack`. Each accepts a fixed duration such as `"10"`, inclusive jitter such as `{"min":"5","max":"15"}`, or a table such as `["5","5","20"]` with 1 to 256 entries. All units are virtual nanoseconds. `observed` counts completed intervals only. A null sum means the accumulated duration exceeded the unsigned 64-bit total. Quote and news age measure publication to observation at the start of a completed decision.

Each command needs `actor`, `send_ns`, `action` and `order`. Buy and sell additionally need integer `price` and `quantity`. Use lowercase actions `buy`, `sell` or `cancel`. Actor IDs start at 1. Each commands its own assigned instrument, with actors 1, 13 and 25 sharing 9001. A cancel refers to the original ID. Creation IDs must be unique across the manifest. Repeating an experiment reconstructs the same independent world. Appending new commands to a checkpoint is unsupported.

## Resume at a service boundary

```python
import json
import subprocess
from pathlib import Path

worker = Path("build-genesis-verify/basalt_chronos_worker.exe").resolve()
def run(spec):
    return json.loads(subprocess.check_output([worker], input=json.dumps(spec).encode()))

spec = json.loads(Path("experiments/chronos/race.json").read_bytes())
whole = run(spec)
cut = run(dict(spec, until_ns="120"))
continued = run(dict(schema=1, resume=cut["checkpoint"], until_ns="1000"))
assert whole["checkpoint"] == continued["checkpoint"]
assert whole["observed"] == continued["observed"]
```

The worker records every external order and cancellation in the sealed configuration. Horizon and trace settings are observation controls. Recovery re-executes the exact committed event count from genesis, including cuts within a timestamp. It validates the input checksum, ledger and exchange image, ordered history, sorted pending payloads, participant views, service count and tail. This is linear prefix replay. The checkpoint is compact but startup cost grows with elapsed activity. Checksums detect corruption and drift. They do not authenticate an untrusted source. Only run locally trusted bounded experiments.

Read [timing rules](SEMANTICS.md), [verification and measurements](RESULTS.md), [the original temporal audit](TEMPORAL-AUDIT.md) and [the receipt capacity investigation](CAPACITY.md) for details.
