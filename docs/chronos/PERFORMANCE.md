# Chronos host performance

Windows x64, Clang Release, three repetitions, median host times measured with `steady_clock`. Builds and tests were running on the same host during parts of this campaign. Values are indicative and should be compared on the same machine. A nanosecond of virtual time has no fixed relationship to a nanosecond of CPU time.

```powershell
cmake --build build-genesis-verify --target basalt_chronos_queue basalt_chronos_fanout
1..3 | ForEach-Object { .\build-genesis-verify\basalt_chronos_queue.exe }
1..3 | ForEach-Object { .\build-genesis-verify\basalt_chronos_fanout.exe }
```

## Nexus whole-process benchmark

The [offline benchmark](OFFLINE.md) starts a fresh Release worker for each sample. It runs one warmup and five timed repetitions per case. The full output, including measurements, must equal the warmup. Trace collection is disabled. Times include process startup, simulation, checkpoint construction and JSON transfer.

| Scenario | Committed events | Minimum ms | Median ms | Maximum ms |
| --- | ---: | ---: | ---: | ---: |
| Operating economy | 24,338 | 606.122 | 664.955 | 679.324 |
| Supply outage | 24,439 | 583.516 | 611.743 | 639.701 |

These numbers describe one Windows x64 host and worker `6371359a9a8355869f65cff5786972e158dd4ab244cf19c5abf8ac3f279083a2`. The observed timing difference is insufficient to infer that an outage generally speeds up simulation. A desktop request also builds operator projections. Playback and seeking reconstruct prefixes, so repeated small steps cost more than one long run.

## Calendar selection

[Queue benchmark](../../bench/chronos_queue.cpp) holds the population of pending events fixed and performs 200,000 pop-and-insert pairs with integer gaps of 0 to 63 ns. Initial construction is excluded. Both candidate queues use the same event payload and key. Each run checks an order-sensitive checksum.

| Pending | Binary heap µs | Ordered multiset µs | Common checksum |
| ---: | ---: | ---: | --- |
| 96 | 24,942 | 44,761 | 13998237375300779267 |
| 4,096 | 38,954 | 63,275 | 11647545564151614116 |
| 65,536 | 83,099 | 130,114 | 10034250507278555088 |

The contiguous heap had lower medians at all depths. Arbitrary deletion by ID was unnecessary because cancels are financial instructions. Full snapshots can become stale without invalidating unrelated heap entries. This benchmark isolates queue operations and excludes simulation dispatch, checkpointing and failure preparation.

## Shared market snapshots

[Fan-out benchmark](../../bench/chronos_fanout.cpp) submits and cancels a single unit 50 times on instrument 9001. Each of the 100 publications is shared by all its subscribers. The benchmark checks pointer identity, exact counts and final exchange invariants. Timings aggregate only the named dispatches. Settlement includes preparing successors. Market delivery covers consuming each queued snapshot. Allocation and measurement costs are included. Clock reads, service, send, acknowledgements and private reports are separate from these totals where outside the measured dispatches.

| Traders | Subscribers | Deliveries | Peak pending | Settlement before µs | Settlement after µs | Delivery after µs |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 24 | 2 | 200 | 104 | 14,388 | 5,150 | 69 |
| 96 | 8 | 800 | 110 | 28,420 | 13,590 | 279 |
| 960 | 80 | 8,000 | 182 | 281,345 | 127,137 | 4,430 |
| 9,987 | 833 | 83,300 | 935 | 2,818,870 | 1,686,449 | 74,117 |

The first implementation staged an exchange clone, then invoked an operation that staged another copy. The preview methods introduced in `3e1cee5` use the existing unpublished transaction path once. A failed candidate is discarded. A successful candidate is swapped only after all delivery events fit. This preserves post-trade checks and rollback when a subscriber queue is full.

At 9,987 traders, preparation and validation still dominate. The worker also pays for event encoding, history digests, sorting pending work and final exchange-image validation. One accepted order can fan out to hundreds of market events plus private reports. A single quote object avoids copying the book per observer, while queue memory still scales with the number of outstanding deliveries. This workload is 100 changes with autonomy disabled. It establishes neither sustained throughput for 9,987 competing strategies nor a real-time latency guarantee.
