# Chronos 1 experiment record

All times in these experiments are simulated. The original economic presets and matching engine are unchanged. The [worker guide](README.md) explains how to run each input.

## Nexus replication record

Use the [offline campaign commands](OFFLINE.md) to reproduce these synthetic experiments. The host fingerprint and runtimes are separate from the campaign digest. Independent Clang and MSVC Release workers agreed on every outcome.

| Inputs | Seed range | Matched streams | Baseline trades | Treatment trades | Pairs higher / lower / tied |
| --- | --- | --- | ---: | ---: | --- |
| [Race](../../experiments/chronos/race.json) and [halt](../../experiments/chronos/halt.json) | 0–63 | Arrival ties | 64 | 0 | 0 / 64 / 0 |
| [Operating](../../experiments/chronos/operating.json) and [supply outage](../../experiments/chronos/supply.json) | 0–15 | All four | 4,799 | 4,871 | 13 / 3 / 0 |

The halt applied after revision 10. It left the resting offer intact. Both new bids reached settlement during the halt and were rejected. The first differing event was revision 16 in the default race. The paired study recorded 128 additional rejections across 64 races. Its digest was `7f8db3cc6d1f3ffde4d4fe27542eb58dbff59fe2c150ec4153fb651075137c8b`.

The outage removed capacity at company 1 in periods 2 and 3. The mean paired change was +4.5 trades and the median was +5.5. The individual 95% median interval was +2 to +7. Removing each seed in turn gave means from +4.00 to +5.13. The two-sided sign test gave p = 0.02127, rising to 0.1276 with Holm adjustment across the seven offline outcomes. The experiment measures trading activity, which by itself says little about output, profits or welfare. Its digest was `ff0fe5f7d8117588808ab8578b716367b12a24902d275d0c9c249c99ded11207`.

The supplied single-run plans retain their original seeds. Those two runs generated 292 and 307 trades respectively. The campaign replaces the seeds in each plan, which explains why the totals differ.

## Who gets the last unit?

[Race input](../../experiments/chronos/race.json) uses a 36-trader world with autonomy disabled, a one-unit sell at 50 and two one-unit buys at 50 on instrument 9001. The buyers have the same opening cash, assigned inventory and instruction time. Their strategies are dormant. The offer is already resting before either bid.

```mermaid
sequenceDiagram
    participant A as Buyer 13
    participant X as Exchange
    participant B as Buyer 25
    Note over X: Seller rests one unit at 31 ns
    A->>X: Send 100, arrive 110
    B->>X: Send 100, arrive 110
    Note over X: Seed 42 awards buyer 13 the first slot
    Note over X: At 130 the unit fills, then the second slot runs
    Note over X: At 150 buyer 25 rests a bid
    X-->>A: Private report after execution
    X-->>B: Private reservation report
```

Run a matched triple for each tie seed 0 through 127. The control uses 10 ns on both routes. Each treatment changes only one buyer's transmission time to 9 ns. The experiment does not depend on receiving the earlier sale quote. These are precommitted manual orders.

| Faster route | Buyer 13 wins | Buyer 25 wins | Second buyer waits |
| --- | ---: | ---: | ---: |
| Neither | 58 | 70 | 20 ns |
| Buyer 13 | 128 | 0 | 19 ns |
| Buyer 25 | 0 | 128 | 19 ns |

Both participants can win equal arrival ties. This finite sample does not establish perfect fairness. The one-nanosecond advantage wins by entering the queue first, although the service duration is 20 ns. A separate cancellation regression swaps insertion order within each of 64 seeds. The same instruction wins under both orderings.

```powershell
$worker = '.\build-genesis-verify\basalt_chronos_worker.exe'
python -B scripts/chronos_race.py $worker --jobs 1
python -B scripts/chronos_race.py $worker --jobs 4
```

Each scheduling mode produced 384 rows with the same ordered SHA-256 of `dfd08fd946d507284f3dd49fb48f401638c47aa8e78c4451a4b7ea2acfccaf55`. A three-worker repeat after removing the second exchange clone matched it as well.

## Slow reports and autonomous trading

[Operating input](../../experiments/chronos/operating.json) ran 96 traders for 240 seconds of virtual time with seed 42. There were 24,338 events, eight closes, 1,653 completed decisions, 914 accepted orders, 359 successful cancellations and 292 trades. Two cancellation requests encountered already inactive orders. A total of 1,273 market snapshots produced 10,184 deliveries. The peak pending count was 271. At the horizon 214 events were still pending, including future wakes and publication of the eighth close.

| Measured quantity | Observations | Minimum ns | Maximum ns |
| --- | ---: | ---: | ---: |
| Market dissemination | 10,184 | 40,010 | 79,994 |
| Strategy computation | 1,653 | 20,000 | 70,000 |
| Service | 1,275 | 10,000 | 10,000 |
| Queue waiting | 1,275 | 0 | 125,000 |
| Send to completion | 1,275 | 55,000 | 185,000 |
| Quote age at observation | 1,629 | 999,745,000 | 5,999,925,000 |

The quote-age sample excludes empty initial views. A fast market feed can still leave a trader using a seconds-old observation when no newer quote has been published.

```powershell
python -B scripts/chronos_pressure.py $worker
```

For each seed 0 through 7, set the four seed inputs to that seed in both worlds. Change only the private execution report path. All 16 runs complete eight periods. Results are aggregate counts at the common horizon.

| Report delay | Decisions | Skipped wakes | Sent | Trades | Cancels succeeded | Cancels too late |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 70 µs | 13,224 | 0 | 10,168 | 2,383 | 2,769 | 73 |
| 15 s | 9,847 | 3,389 | 5,234 | 1,611 | 641 | 944 |

Trades fell in every pair. Actors wait for their own reports before starting a new decision. A stale working-order list can still prompt a cancel after another actor has filled that quote. All rejections were `NOT_WORKING`. The end-of-run population of pending events can differ. The 15-second case deliberately stresses the policy beyond the maker cadence. These results apply to the chosen agents and synthetic conditions. Ordered row digest `accdbb3535c80a67e9e30117f1b1e54dad5c5a6b996231100e7992e9bd8f61a2`.

See [host benchmarks](PERFORMANCE.md) for actual elapsed times and [verification](VERIFICATION.md) for replay and regression checks.
