# BASALT Performance and Benchmark Methodology

## Instrumentation model

Capture eleven monotonic timestamps without changing business state: T0 frame received, T1 decoded, T2 validated, T3 instrument-resolved, T4 normalized, T5 deduplicated/quality-checked, T6 event enqueued, T7 strategy/risk decision complete, T8 paper execution report, T9 ledger/store commit, T10 WebSocket publish. Derive stage and end-to-end latency from nanosecond counters. Record clock source/resolution and dropped span count. Instrumentation is bounded and can be sampled; never label timing as exchange latency unless provider timestamps support that interpretation.

For local book benchmarks, pre-generate all commands, reserve latency buffers, warm up, time only command execution, then compute p50/p90/p95/p99/p99.9 and throughput. Keep workload seed, compiler/version/flags, OS, CPU, thread configuration, operation count, book depth, implementation and result hash. Validate equal trades, cancels and final snapshots for vector/map/arena books. Report actual measurements and rerun on target hardware; numbers are not guarantees.

## Sandbox world benchmark

Build the Release target `basalt_world_bench` and run `basalt_world_bench 200 1000 100`. Its first three bounded arguments select full world steps, matched and settled order pairs, and snapshots. A default 100-participant, 12-instrument volatile world receives 20 unmeasured warm-up steps. Its timed steps include participant decisions and resulting exchange activity. Snapshot timing copies the resulting world state. The advanced engine submits prebuilt pairs after 20 unmeasured pairs and validates one execution per pair. The separate two-account settlement workload includes both submissions, reservations, matching, bilateral settlement, and in-memory journal updates. The final invariant checks run outside the measured intervals. All four timings exclude persistence, JSON serialization, HTTP and browser rendering.

Run `basalt_world_bench --scheduler 2000` to measure scheduling in isolation from order admission. It uses the same participant model, schedules, 100 accounts, and twelve instrument definitions in two volatile worlds with zero issued resources. Each world receives 20 warm-up steps. Scheduling runs in the first world and is disabled in the reference world. The scheduled workload includes staging, observation, and strategy decisions. Both worlds must reach the expected revision with zero accepted orders and passing ledger and exchange checks. This configuration measures the cost of scheduled decisions when they produce no orders.

On December 13, 2026, three sequential runs of each command on Windows x64 with Clang 22.1.8 Release and an Intel Core i5-12450HX returned these total wall-clock ranges. The host was unpinned.

| Workload | Operations per run | Total range (ms) |
|---|---:|---:|
| Scheduling enabled, zero orders | 2,000 steps | 137.902–200.327 |
| Scheduling disabled, same resources | 2,000 steps | 0.0365–0.0695 |
| Full default-world simulation | 200 steps | 562.584–707.959 |
| Snapshot copies | 100 snapshots | 7.047–12.923 |
| Advanced engine only | 1,000 matched pairs | 0.328–0.720 |
| Exchange with ledger settlement | 1,000 settled pairs | 84.299–100.773 |

An optional fourth argument enables 1–200 checkpoint-backed scheduler steps in a newly created temporary directory, after the same 20-step warm-up. It measures each command through checkpoint serialization, durable file flush and replacement, then separately measures reopening and journal replay. The reopened revision and invariants are checked, and the benchmark removes only its own checkpoint files and empty directory. No user-supplied checkpoint is modified. HTTP and browser timing remain excluded.

The same optional workload compares five complete image-backed checkpoint rewrites with and without a warmed encoding cache. Both paths write, flush and atomically replace a full checkpoint; the cached path avoids revalidating and reparsing the unchanged base image. Recovery and invariants are checked after the measurement. One unpinned Windows x64 Release run of `basalt_world_bench 1 1 1 20` measured 99,641,700 ns uncached and 16,917,300 ns with the warmed cache. This single-host comparison includes storage latency, uses one unchanged image after 40 scheduler steps and one order, and is not a performance guarantee or an end-to-end trading measurement.

The optional workload also times 1,000 identical accepted-order retries and 1,000 rejected cancellations, comparing each with an equivalent volatile world that clones before the operation, reproducing the main work of the former durable paths. Neither retry nor rejected cancellation writes a checkpoint; this comparison is not a measurement of successful-order persistence. The references do not include every lock and status check from the former durable wrapper.

One local Windows x64 run on 2026-12-02, using Clang, Ninja and CMake Release with the arguments above, measured 469,195,800 ns for 200 scheduler steps, 5,917,100 ns for 100 snapshots, and 61,737,500 ns for 1,000 settled order pairs. This is a single unpinned run with no CPU model recorded, not a performance guarantee or an isolated matching-engine benchmark.

A separate run with `10 1000 100 10` measured 22,313,100 ns for ten volatile steps after warm-up and 205,179,200 ns for ten checkpoint-backed steps from the same initial configuration. Reopening and replaying the resulting revision 30 took 46,760,200 ns. These are one-shot observations with differing storage and operating-system cache effects, not a controlled estimate of persistence overhead or a guarantee.

After the retry fast path, one run of the same workload measured 60,900 ns for 1,000 durable retries and 68,117,500 ns for the clone-before-retry reference. The result applies to this warm-up and order history on this machine; it is not a latency guarantee or a claim about new orders.

After cancellation prevalidation, a separate run measured 98,200 ns for 1,000 rejected durable cancellations and 74,921,800 ns for the clone-before-cancellation reference. It used the same bounded local workload and does not measure successful cancellations or disk writes.

The optional durable workload also compares rejected unfunded orders with a reference that clones a volatile world before attempting the same rejection. One unpinned Windows run of `basalt_world_bench 1 1 1 1` measured 268,000 ns for 1,000 durable rejections and 65,289,000 ns for the clone-before-order reference. The reference uses the current preflight inside the cloned world and omits some wrapper overhead; neither path writes a checkpoint. This is not a measurement of accepted orders or a latency guarantee.

The optional fifth argument creates 1–2,000 non-crossing resting buy orders across 99 funded participants. It measures 100 rounds of per-participant scans, grouping a full working-order snapshot, and grouping IDs directly from the engine's working-order registry. It compares each participant's ordered ID list and checks final exchange integrity. For example, `basalt_world_bench 1 1 1 1 500` uses 500 orders.

| Resting orders | Repeated scans | Snapshot grouping | Direct ID grouping |
|---:|---:|---:|---:|
| 500 | 41.85 ms | 8.89 ms | 6.48 ms |
| 2,000 | 139.26 ms | 19.67 ms | 10.90 ms |

These are individual Release runs on Windows. The timed sections exclude order creation, scheduler decisions, settlement, and persistence. A real tick may schedule fewer participants.

### Stress run across a full journal

Run `basalt_world_bench 10000 20000 1000 200 2000` to exercise 10,000 simulated steps, 20,000 order pairs, 1,000 snapshots, 200 durable steps with recovery and a book of 2,000 resting orders. These workloads run separately.

Each settled pair consumes two journal entries. The settlement benchmark compacts its checkpoint between pairs 10,000 and 10,001. The reported settlement time includes that work. For this run, expect one compaction and 40,000 submissions. The benchmark checks the final revision and both ledger and exchange integrity. A shorter run of exactly 10,000 pairs fills the journal without triggering compaction.

## Sandbox loopback HTTP reads

Run `python scripts/benchmark_sandbox_http.py --server build-genesis-verify/basalt_server.exe` with a Release server. The script starts its own volatile loopback process and warms the default 100-participant, 12-instrument world through 120 actual virtual steps. It interleaves the four routes sequentially, discards 20 warm-up requests per route, and reports nearest-rank percentiles over 500 measured requests per route. Each sample opens a new TCP connection and reads the complete body. Timing includes HTTP request handling, projection, serialization and loopback transfer. JSON validation, browser rendering, concurrent readers, writes and disk persistence are outside this workload. The script checks that each observation has the same revision, response bytes stay constant, and ledger and exchange integrity agree before and after the run.

Two December 12, 2026 runs on Windows x64 build 26300 used an Intel Core i5-12450HX, Clang 22.1.8 Release and Python 3.13.15. The ranges below are the two per-run percentiles in milliseconds. Timing includes host scheduling on an unpinned local machine.

| Route | Response bytes | p50 ms | p95 ms | p99 ms |
|---|---:|---:|---:|---:|
| World status | 911 | 7.316–8.255 | 20.913–25.450 | 23.649–26.599 |
| Instrument and company catalog | 2,071 | 16.325–16.342 | 17.496–17.545 | 18.449–22.728 |
| Primary market observation | 9,315 | 16.551–16.744 | 17.961–17.999 | 18.280–18.708 |
| Full coherent snapshot | 232,484 | 22.791–23.404 | 29.195–30.656 | 31.359–31.896 |

## Workstation interaction timings

On December 13, 2026, the production workstation ran in the Chromium-based in-app browser on the same Windows host against a paused, checkpoint-backed Release server. The browser runner discarded two warm-up actions and timed ten consecutive actions with its wall clock. For instrument selection, it alternated BASALT and SLATE and waited for the matching instrument heading. For manual stepping, it waited for the next exact committed revision to appear in the workspace. Samples include browser automation, locator checks and their transport. The step also includes the checkpoint-backed server command and snapshot refresh. These are end-to-visible-state timings from one browser session, without a paint trace or input-to-paint measurement.

| Interaction | Minimum ms | p50 ms | p95 ms |
|---|---:|---:|---:|
| Select instrument to its visible heading | 43 | 45 | 63 |
| Step to the next visible committed revision | 287 | 298 | 309 |

## Twelve deterministic workloads

1. Balanced buy/sell flow.
2. Buy-heavy accumulation.
3. Sell-heavy accumulation.
4. Aggressive matching / sweeps.
5. Cancellation-heavy.
6. Wide price distribution.
7. Concentrated levels / long FIFO queues.
8. Bursty arrivals with deterministic burst schedule.
9. High active-order count and deep cancellation.
10. Fifty-instrument shard dispatch.
11. Market-data burst with decode/normalize/fanout.
12. Slow-consumer backpressure and UI coalescing.

Run each with fixed seed and explicit count. Report warm-up separately from timed duration. Do not include random generation, logging, JSON, HTTP or result formatting in the CLOB hot-loop timing. Pipeline benchmarks report both total and per-stage distribution and queue high-water marks. Backpressure tests report replacement/drop/gap counts explicitly.

## Phase 0 baseline

Captured 2026-11-06 in the provided Windows x64 workspace using CMake 4.3.1, Ninja generator (invoked through CMake), Clang 22.1.8 targeting x86_64-pc-windows-msvc, Release, 50,000 commands/profile. Direct ninja command was not on PATH; CMake's generated Ninja build succeeded. Build completed all 22 target steps. CTest passed 18/18. Baseline timing output:

| Workload | Implementation | Ops/s | Avg ns | p50 | p95 | p99 | p99.9 |
|---|---|---:|---:|---:|---:|---:|---:|
| Balanced | Map/list | 5,203,563 | 177 | 200 | 300 | 500 | 1,500 |
| Balanced | Vector | 874,432 | 1,125 | 800 | 2,700 | 3,500 | 14,900 |
| Buy-heavy | Map/list | 5,009,368 | 183 | 100 | 300 | 500 | 7,700 |
| Buy-heavy | Vector | 161,713 | 6,160 | 4,000 | 19,600 | 29,000 | 59,600 |
| Sell-heavy | Map/list | 2,155,182 | 440 | 200 | 600 | 1,000 | 28,400 |
| Sell-heavy | Vector | 178,939 | 5,565 | 4,100 | 17,400 | 22,800 | 36,700 |
| Aggressive | Map/list | 4,413,686 | 210 | 200 | 400 | 600 | 1,700 |
| Aggressive | Vector | 2,182,224 | 441 | 300 | 1,100 | 1,300 | 1,600 |
| Cancel-heavy | Map/list | 5,188,929 | 176 | 200 | 300 | 400 | 2,200 |
| Cancel-heavy | Vector | 845,250 | 1,164 | 1,000 | 2,500 | 2,900 | 8,900 |
| Concentrated | Map/list | 5,326,629 | 172 | 100 | 400 | 500 | 2,100 |
| Concentrated | Vector | 1,221,493 | 800 | 600 | 2,000 | 2,400 | 3,900 |
| Wide | Map/list | 4,191,361 | 222 | 200 | 400 | 600 | 2,500 |
| Wide | Vector | 363,099 | 2,734 | 2,200 | 6,700 | 10,400 | 23,100 |

One machine, one run, timer granularity and current compiler build only. Use fresh samples for comparisons; do not use this table as a production target. A temporary loopback server smoke succeeded after an elevated local run: root and GET /api/state returned 200; POST order, DELETE cancel, simulation step, reset/seed and a two-row benchmark response succeeded. The prompt's /api/seed and /api/simulate aliases returned 404; the repository's documented equivalents are /api/reset with seed_demo and /api/sim/step.

## Arena acceptance

ObjectPool<Order> has explicit capacity, freelist, generation/debug checks and deterministic exhaustion error. Pool ownership is per book/shard; nodes are returned on fill/cancel/reset. No iterator or handle may outlive its node. Benchmark latency and allocation count versus existing map/list and vector books, but retain standard-container implementation as correctness fallback. Do not call an arena faster unless measured parity runs support that claim.

The ordinary three-book workloads size each arena to the workload's total command count so they remain correctness-parity runs. Capacity pressure is separate: `basalt_bench --arena-pressure --orders 10000` attempts 10,000 non-crossing buy orders against a 2,500-node pool and reports 2,500 successful allocations plus 7,500 deterministic `POOL_EXHAUSTED` outcomes. It intentionally does not compare final state with unbounded standard books.

Two focused microbenchmarks are available from `basalt_bench`: `--microbench fixed-math` compares seeded `ratio_bps` inputs against the former 10,000-step loop and checks matching checksums, while `--microbench event-log` measures append throughput with the stream kept open and the durable OS flush performed after every append. Both default to 1,000 operations; pass `--orders N` to change the count. EventLog runs are capped at 10,000 durable appends. These are local observations, not performance guarantees.

Phase 3 measurements on the same Windows 10.0.26300.0 / 12th Gen Intel Core i5-12450HX / Clang 22.1.8 Release host used 1,000 operations for each microbenchmark. Fixed math completed in 4,000 ns for the O(1) helper (checksum 15,081,119) and 3,566,400 ns for the legacy loop (same checksum). EventLog append completed in 9,738,620,200 ns total, or about 9.74 ms per durable append; payloads were prepared before timing and each append included stream flush plus OS durable flush. The 10,000-attempt arena pressure run used capacity 2,500, reported 2,500 allocations and 7,500 exhaustions, and measured 6,788,866 operations/second in this run. Timer granularity and storage flush latency dominate these host-specific values; rerun before drawing comparisons.

## Phase 9 measured Release run

Command: `basalt_bench --orders 10000` (fixed seed 42; 10,000 operations per order-book profile, 10,000 canonical market-data events per bus profile). Warm-up uses a separate 10,000-command sequence per order-book workload and is excluded from timed samples. The three order-book implementations were compared on full trade records, cancel count and final per-instrument snapshots; all parity checks passed. The pooled arena reports successful node acquisitions, peak simultaneously active nodes, capacity and exhaustion count. Standard-container allocation counts are not instrumented.

Environment observed for this run: Windows 10.0.26300.0, 12th Gen Intel Core i5-12450HX, 12 logical processors, CMake 4.3.1, Ninja, Clang 22.1.8, Release `-O3 -DNDEBUG`, `std::chrono::steady_clock`. Percentiles are measured single-run sample results from this host, not service guarantees. The event-burst profile passed 10,000/10,000 events with queue high-water 10,000; the slow-consumer profile accepted 64, reported 9,936 backpressure drops and reached queue high-water 64. The event-bus timings include raw event construction, normalization/validation, and durable enqueue. Full T0–T10 collection is provided by the bounded `PipelineTelemetry` recorder; the integrating application supplies each stage timestamp.
```text
Environment: Windows, Clang 22.1.8 (https://github.com/llvm/llvm-project ca7933e47d3a3451d81e72ac174dcb5aa28b59d1), hardware threads=12, steady_clock, seed=42
BASALT benchmark | operations per profile: 10000
Workload                       Implementation                        Ops/s    Avg ns    p50 ns    p90 ns    p95 ns    p99 ns   p99.9 ns   Accepted   Dropped  Q high  Pool alloc  Pool peak   Pool cap Pool errors
------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
1. Balanced Market Flow        StandardOrderBook (map/list)        1814388       525       300       600       800      2000      41100          0         0       0           0          0          0           0
1. Balanced Market Flow        BaselineOrderBook (vector)          1160847       836       600      1300      1500      2300      46200          0         0       0           0          0          0           0
1. Balanced Market Flow        ArenaOrderBook (pooled nodes)       3181572       292       200       400       500      1300      13100          0         0       0        5426       1350      10000           0
2. Buy Heavy                   StandardOrderBook (map/list)        2594303       363       200       400       600      1700      26400          0         0       0           0          0          0           0
2. Buy Heavy                   BaselineOrderBook (vector)           462969      2131      1700      3600      4200      8500      76900          0         0       0           0          0          0           0
2. Buy Heavy                   ArenaOrderBook (pooled nodes)       2579380       363       200       400       600      1300      26000          0         0       0        7549       5445      10000           0
3. Sell Heavy                  StandardOrderBook (map/list)        2174338       408       200       500       600      1900      29400          0         0       0           0          0          0           0
3. Sell Heavy                  BaselineOrderBook (vector)           446249      2197      1500      3800      4500      8100      55400          0         0       0           0          0          0           0
3. Sell Heavy                  ArenaOrderBook (pooled nodes)       2444151       385       200       400       600      1900      28000          0         0       0        7576       5484      10000           0
4. Aggressive Matching         StandardOrderBook (map/list)        1882849       507       300       600       800      1900      33300          0         0       0           0          0          0           0
4. Aggressive Matching         BaselineOrderBook (vector)          1787662       534       300       600       800      2000      30100          0         0       0           0          0          0           0
4. Aggressive Matching         ArenaOrderBook (pooled nodes)       2035623       464       300       500       700      1900      28600          0         0       0        5503        524      10000           0
5. Cancel Heavy                StandardOrderBook (map/list)        2513131       372       300       500       600       900      19000          0         0       0           0          0          0           0
5. Cancel Heavy                BaselineOrderBook (vector)          1122347       866       600      1200      1400      2300      39300          0         0       0           0          0          0           0
5. Cancel Heavy                ArenaOrderBook (pooled nodes)       3410060       270       200       300       400       800      11200          0         0       0        5028        872      10000           0
6. Concentrated Levels         StandardOrderBook (map/list)        1820300       519       300       600       800      2500      40500          0         0       0           0          0          0           0
6. Concentrated Levels         BaselineOrderBook (vector)          1509388       637       400      1100      1200      1800      24200          0         0       0           0          0          0           0
6. Concentrated Levels         ArenaOrderBook (pooled nodes)       2212487       427       200       500       700      1800      28600          0         0       0        5444       1495      10000           0
7. Wide Distribution           StandardOrderBook (map/list)        1682963       568       400       700       900      2400      36400          0         0       0           0          0          0           0
7. Wide Distribution           BaselineOrderBook (vector)           515496      1912      1300      3200      3900      8500     119700          0         0       0           0          0          0           0
7. Wide Distribution           ArenaOrderBook (pooled nodes)       1722060       553       300       600       800      2100      54000          0         0       0        5644       1758      10000           0
8. Bursty Arrivals             StandardOrderBook (map/list)        1921303       495       300       600       800      1900      39100          0         0       0           0          0          0           0
8. Bursty Arrivals             BaselineOrderBook (vector)          2492895       376       200       400       500      1500      25500          0         0       0           0          0          0           0
8. Bursty Arrivals             ArenaOrderBook (pooled nodes)       2558919       362       200       500       600      1400      12300          0         0       0        5022         52      10000           0
9. High Active Order Count     StandardOrderBook (map/list)        2182929       433       200       400       500       700      47100          0         0       0           0          0          0           0
9. High Active Order Count     BaselineOrderBook (vector)           194002      5117      3800      8300     10000     27300     152600          0         0       0           0          0          0           0
9. High Active Order Count     ArenaOrderBook (pooled nodes)       2778241       333       200       300       400       600      22400          0         0       0       10000      10000      10000           0
10. Fifty Instrument Shards    StandardOrderBook (map/list)        2448700       377       200       400       500      1500      31800          0         0       0           0          0          0           0
10. Fifty Instrument Shards    BaselineOrderBook (vector)          2669015       350       200       300       500      1600      26600          0         0       0           0          0          0           0
10. Fifty Instrument Shards    ArenaOrderBook (pooled nodes)       2983828       309       200       300       400       700      21700          0         0       0       10000      10000      10000           0
11. Market Data Burst          BoundedMarketEventBus                440492      2212      1600      2100      2300      7000     117300      10000         0   10000           0          0          0           0
12. Slow Consumer Backpressure BoundedMarketEventBus                478126      1988      1600      2200      2300      4900     103900         64      9936      64           0          0          0           0
```

## Phase 6 SPSC queue comparison

`basalt_spsc_ring_benchmark` compares the bounded ring with a capacity-matched mutex/condition-variable deque using one producer and one consumer, 250,000 messages and capacity 1,024. It timestamps each message before enqueue attempts and measures through consumer dequeue; producer backpressure and consumer scheduling are included. The ring endpoints yield while full/empty; the mutex queue blocks on condition variables. Three consecutive runs on this Windows x64 Clang 22.1.8 Release workspace measured:

| Queue | Throughput range | p50 latency | p95 latency | p99 latency | p99.9 latency |
|---|---:|---:|---:|---:|---:|
| SPSC ring | 17.44–18.64 million msg/s | 45.5–52.5 µs | 57.2–63.2 µs | 61.3–467.8 µs | 777.4–1,404.9 µs |
| Mutex deque | 8.24–8.62 million msg/s | 57.3–78.2 µs | 146.1–155.0 µs | 179.8–235.6 µs | 230.6–324.4 µs |

The ring had roughly twice the throughput and lower p50/p95 in these samples. Its p99 varied widely, and its p99.9 was worse in all three runs than the mutex samples. These are single-host microbenchmark observations, not production guarantees. The original benchmark included thread startup in throughput timing and did not model the bus's condition-variable wake path or event payload allocation; use the production event-bus benchmark and target-host measurements before making a latency claim.

## SPSC peer-position experiment

The producer publishes a new head with a release store after writing a slot.
The consumer acquires that head and can read all slots up to that boundary.
It only needs another acquire when it reaches the cached head. The producer
uses the same rule in reverse for the released tail. A stale position can
make the queue look empty or full early. Each endpoint refreshes before
returning failure. Only the owning thread ever touches its plain cached
position. This relies on exactly one producer and one consumer.

The counters were already separated by 64-byte alignment. The experiment
reduces reads of the opposite counter without relaxing publication or
changing queue capacity. It does not measure cache misses directly.

### Paired results

[Linux GCC 15.2](https://github.com/ShreyasLoL/Basalt/actions/runs/50649889454/job/156288825129)
and [Windows MSVC 19.52](https://github.com/ShreyasLoL/Basalt/actions/runs/50649889454/job/156288825445)
used the same revised harness for both headers. Each cell shows the median
of 15 per-run values, original → cached. One warm-up pair was discarded.
Each run transfers 250,000 messages and checks FIFO order. Timing starts
after the consumer signals readiness. The producer timestamps each message
before its first push attempt. Waiting for space counts toward latency.

| Host and placement | Slots | Million messages/s | P50 µs | P99.9 µs |
|---|---:|---:|---:|---:|
| Linux, default | 1,024 | 13.88 → 17.09 | 5.77 → 59.40 | 80.79 → 76.05 |
| Linux, separate cores | 1,024 | 13.03 → 16.92 | 71.66 → 60.43 | 92.99 → 78.16 |
| Linux, default | 256 | 13.13 → 16.74 | 17.00 → 15.01 | 31.67 → 27.63 |
| Linux, default | 64 | 12.59 → 15.70 | 4.48 → 3.76 | 14.88 → 14.05 |
| Windows, default | 1,024 | 19.47 → 34.56 | 0.80 → 28.70 | 50.90 → 52.10 |
| Windows, default | 256 | 18.49 → 27.32 | 9.70 → 9.20 | 28.90 → 28.40 |
| Windows, default | 64 | 17.23 → 25.56 | 3.10 → 2.30 | 17.30 → 12.70 |

At 1,024 slots on Windows, per-run P99.9 ranged from 8.6–318.6 µs
originally and 41.5–66.8 µs with caching. A narrower range on one host
does not establish a lower tail. The historical Windows millisecond spikes
did not reproduce in this comparison. A producer that gets ahead of its
consumer can improve throughput while increasing queue residence time.
This benchmark does not separate that effect from scheduling. Pinning
did not consistently help. Smaller queues can increase backpressure
and drop events in workloads with a timeout. Keep deployed capacities
unchanged until the event bus is measured with realistic payloads,
wakeups, fill levels and drop rates.

### Reproduction

The cached ring was removed from this draft. To reproduce the historical comparison,
use experiment commit 6c26628985df22be5e9cff137a18f2f56fc8fa53 for both builds,
changing only the queue header.
From the repository root on Linux:

```sh
mkdir -p build/original/basalt/common
git show d9b09f0c2f43bca1f584b254fe5deb0d82139790:include/basalt/common/spsc_ring_buffer.hpp > build/original/basalt/common/spsc_ring_buffer.hpp
g++ -std=c++20 -O3 -DNDEBUG -pthread -Ibuild/original examples/spsc_ring_benchmark.cpp -o build/base
g++ -std=c++20 -O3 -DNDEBUG -pthread -Iinclude examples/spsc_ring_benchmark.cpp -o build/candidate
build/base 1024
build/candidate 1024
```

Repeat at 256 and 64. Alternate which binary runs first for each pair.
On Linux, two optional CPU numbers after the capacity pin the producer and
consumer respectively. Choose allowed CPUs on distinct physical cores.
The default is unpinned. The [experiment workflow](https://github.com/ShreyasLoL/Basalt/blob/9d8792082a900013acba1a8f8f93ea6781bf5920/.github/workflows/spsc-experiment.yml)
records the exact matrix, compilation commands and aggregation.

## Durable market event bus: follow-up to the ring experiment

**Decision:** leave the live queue and wait policy unchanged pending workload-specific review.
Caching peer positions increases raw ring throughput, but in this bus the saturated
P99.9 worsened on both runners. The bus also takes mutexes and notifies condition
variables, and its canonical trade payload is larger than the ring benchmark message.

For the historical cached-ring comparison use 6c26628985df22be5e9cff137a18f2f56fc8fa53. Build the Release target `basalt_market_bus_benchmark` and run it without arguments
for CSV. The benchmark uses the real durable publish/pop path with synthetic events,
not an exchange feed, quote coalescer, strategy, or disk sink. Each trial attempts
65,536 trades across 50 instruments. Accepted sequence IDs must match delivered IDs
in order after draining. Rejections must equal the bus's timeout counter.
Producers do not retry. A timeout here is a rejected publication, not silent loss
of an accepted event.

- Steady: one attempt every 4 µs. Burst: 512 attempts every 2.048 ms. Both target
  250k/s with catch-up after overruns. The final burst has no trailing pause.
- Saturation: producer runs without pacing. Slow: same, with a consumer that
  yields for 250 µs after every 128 deliveries. Only slow_wait requests a 1 ms
  publish budget. Other profiles use zero.
- Delivery time starts immediately before publish and ends on pop, including
  backpressure for accepted events. Publish durations include rejected attempts.
  The 10 µs threshold is a stall indicator, not a count of condition-variable waits.
- Sample approximate depth after every 32 attempts. Columns d0–d9 give mean sampled
  depth per successive tenth of producer elapsed time (-1 means no observations).
  Samples include a mutex read and are weighted by attempts, not wall time.
  The full-sample percentage is not the fraction of time spent full.

### Hosted measurements

[Linux raw trials](https://github.com/ShreyasLoL/Basalt/actions/runs/50653445859/job/156299969298)
and [Windows raw trials](https://github.com/ShreyasLoL/Basalt/actions/runs/50653445859/job/156299969500).
[Reproduction workflow](https://github.com/ShreyasLoL/Basalt/blob/1333808dff924144e0bf8d9c3e2d5c790ff0b320/.github/workflows/spsc-experiment.yml).
One warm-up then eight measured rounds, alternating order. Original → cached,
1,024 slots. Rates and P99.9 are medians of runs. Timeout percentages pool
all 524,288 attempts per variant and row. Compare within a host only.

| Host / load | Delivered thousands/s | P99.9 µs | Timeout % |
|---|---:|---:|---:|
| Linux / steady | 250.0 → 250.0 | 16.7 → 16.1 | 0.00 → 0.00 |
| Linux / burst | 251.7 → 251.7 | 59.4 → 49.9 | 0.00 → 0.00 |
| Linux / saturation | 2393.8 → 2497.3 | 138.0 → 410.4 | 0.00 → 0.00 |
| Linux / slow | 437.8 → 438.8 | 2385.3 → 2389.4 | 2.96 → 2.97 |
| Linux / slow_wait | 434.2 → 438.0 | 2619.9 → 2617.9 | 0.00 → 0.00 |
| Windows / steady | 249.9 → 249.9 | 41.4 → 50.0 | 0.00 → 0.00 |
| Windows / burst | 251.4 → 251.4 | 184.4 → 170.5 | 0.00 → 0.00 |
| Windows / saturation | 1061.3 → 1120.1 | 1371.0 → 1408.4 | 19.25 → 18.39 |
| Windows / slow | 342.3 → 356.1 | 3278.0 → 3125.9 | 87.14 → 86.82 |
| Windows / slow_wait | 365.2 → 378.5 | 3182.9 → 3098.3 | 0.00 → 0.00 |

Burst P99.9 improved in only 5/8 Linux and 4/8 Windows pairs. In saturation it
improved in only 3/8 on either host. These comparisons do not establish a
portable latency win. At 64 slots the cached slow_wait median P99.9 fell to
276 µs on Linux and 349 µs on Windows. Under Windows bursts the smaller cached
queue rejected a median 1,862.5 attempts per trial versus zero at 1,024.
A smaller queue leaves less room to absorb bursts.

Median of mean sampled depths in successive time bins, Linux saturation:

| Ring | 10% | 20% | 30% | 40% | 50% | 60% | 70% | 80% | 90% | 100% |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Original | 75 | 90 | 31 | 21 | 26 | 21 | 17 | 25 | 17 | 46 |
| Cached | 44 | 209 | 273 | 306 | 458 | 523 | 601 | 658 | 711 | 819 |

An expired condition-variable wait may still unlock and reacquire the mutex.
In Linux slow trials the cached bus had a median publish P99 of 57.52 µs.
A separate experimental immediate rejection after a failed push cut this to
0.36 µs but increased median rejections from 1,951.5 to 60,800 per run.
The unpaced producer attempts more messages before the consumer can drain.
Do not interpret a faster rejection as improved goodput.

### Cache evidence and limits

[Instrumentation and Cachegrind logs](https://github.com/ShreyasLoL/Basalt/actions/runs/50653691912/job/156300757311).
In a separate Linux saturation pass at 1,024 slots, peer loads inside try_push
and try_pop fell from 133,049 to 6,389. This excludes stats and wait predicates.
Both versions delivered 65,536 messages. Loads do not equal cache misses.

The runner reported no supported perf cache events. Cachegrind modeled a
32 KiB, eight-way L1 data cache and 8 MiB, 16-way last level with 64-byte
lines. A single thread filled then drained full batches (65,536 total events).
Modeled L1 data misses were 990,315 → 990,442 at 1,024 slots and
589,771 → 591,819 at 64. This changes batch size with capacity. It does
not model inter-core coherence. The canonical event alone occupied 416 bytes.

An experimental 8-byte counter alignment instead of 64 changed Linux cached
saturation throughput from 2.50 to 2.39 million/s, yet reduced median P99.9
from 410 to 55 µs. Actual placement was not guaranteed. Queue buildup can
confound any apparent coherence benefit. Keep the current alignment and
measure hardware cache-to-cache transfers on a supported physical host.

## Opt-in consumer batching

The final draft keeps the original ring and single-event method. The new
`pop_durable_batch(output, maximum_wait)` accepts a caller-owned span, waits
only for the first event, and drains available events up to the span size.
It releases the mutex during the drain and notifies the single producer once
after a nonempty drain. Only process the returned prefix. A zero-length span
returns zero without touching the queue. The same consumer must own both APIs.
This does not switch existing applications to batching.

Run the Release executable `basalt_market_bus_benchmark 4` for a limit of four.
Omit the argument for the ordinary single-event API. The CSV includes
the limit, nonempty call count, policy and per-phase counts and P99.9
in microseconds (zero counts and -1 latencies outside the mixed profile). Latency is sampled per event
when the consumer processes it, including any earlier work in that batch.
Queue depth excludes events already moved into the consumer buffer. The
slow consumer still pauses every 128 events regardless of batch size.

### Comparison against main

[Reproduction workflow](https://github.com/ShreyasLoL/Basalt/blob/3a356348b277076e9c6ee1178dc1f2caa11e6dce/.github/workflows/spsc-experiment.yml)
with [Linux](https://github.com/ShreyasLoL/Basalt/actions/runs/50656761533/job/156310313701)
and [Windows](https://github.com/ShreyasLoL/Basalt/actions/runs/50656761533/job/156310313366)
raw output. The control uses the bus source, declaration and ring from
d9b09f0c2f43bca1f584b254fe5deb0d82139790. Each host ran a shuffled order
(seed 2026) of six configurations per round: main, the draft single-event
control, and limits 4, 8, 16 and 64. Discard one warm-up round, then compare
12 rounds using the workloads above. Each variant attempted 786,432 events
per workload and capacity. Rates and latencies are medians of per-run
statistics. Rejection rates pool all attempts. Rows below compare main to
limit four at 1,024 slots; no peer-position cache in either.

| Host / workload | Delivered thousands/s | P99.9 µs | Rejected % | Lower P99.9 rounds |
|---|---:|---:|---:|---:|
| Windows / steady | 250 → 250 | 40.9 → 39.2 | 0 → 0 | 5/12 |
| Windows / burst | 251 → 251 | 165.6 → 64 | 0 → 0 | 12/12 |
| Windows / saturation | 1252 → 1284 | 278.6 → 59.7 | 0.393 → 0 | 12/12 |
| Windows / slow | 373 → 438 | 2894.4 → 2391.1 | 89.005 → 88.962 | 12/12 |
| Windows / slow_wait | 390 → 441 | 2954.3 → 2577.6 | 0 → 0 | 12/12 |
| Linux / steady | 250 → 250 | 17.4 → 18.2 | 0 → 0 | 6/12 |
| Linux / burst | 252 → 252 | 83.5 → 34.9 | 0 → 0 | 12/12 |
| Linux / saturation | 1544 → 1889 | 687.3 → 28.6 | 0 → 0 | 12/12 |
| Linux / slow | 403 → 438 | 2609.2 → 2416.5 | 2.937 → 2.804 | 10/12 |
| Linux / slow_wait | 402 → 442 | 2817.5 → 2578.2 | 0 → 0 | 12/12 |

### Interpretation

- Bursts: four gave consistent improvement with modest buffer space. Eight
  was slightly faster at Linux P99.9 (32.7 vs 34.9 µs), while 64 was slower
  (55.2 µs). Four is a candidate, not a universal optimum.
- Saturation: in the final tenth of Linux producer runtime, median sampled
  depth fell from about 998 to 13 events. A shorter backlog is consistent
  with the drop in delivery latency. Linux publish P99 rose from 2.05 to
  3.49 µs. Host scheduling and executable layout can affect the control:
  Windows single-event rejections were 0.393% on main and 2.844% on the
  draft, despite unchanged single-event source. No causal diagnosis yet.
- Steady traffic showed no consistent tail benefit. With long consumer
  pauses and zero wait, Windows still rejected nearly 89% of attempts.
  The 1 ms profile avoided observed rejections here by blocking the
  synthetic producer. That guarantee does not extend to external feeds.
- Do not reduce capacity based on latency alone. In Windows bursts with 64
  slots even limit four rejected 2.252% of attempts.
- Earlier [factorial trials](https://github.com/ShreyasLoL/Basalt/actions/runs/50655926140)
  combined batching and caching. The [follow-up](https://github.com/ShreyasLoL/Basalt/actions/runs/50656317364)
  revealed sensitivity to the single-event refactor. Both experimental changes
  were removed before the final comparison. Validate on target hardware with
  realistic per-event processing before changing any consumers.

### Adaptive batching under changing traffic

[Workflow at the measured commit](https://github.com/ShreyasLoL/Basalt/blob/b111ab6ed4a6c0fa8157d46f5d895c05c6a2379b/.github/workflows/spsc-experiment.yml)
with [Linux](https://github.com/ShreyasLoL/Basalt/actions/runs/50659136738/job/156317762750)
and [Windows](https://github.com/ShreyasLoL/Basalt/actions/runs/50659136738/job/156317763020)
raw logs. Repeat the Release benchmark with arguments `1`, `4`, `8`,
`depth` and `fill`. This separate trial compares policies in one executable
per host. Each round shuffles the five arguments (seed 2026). Discard the
first round and take medians across the remaining 12.

- `depth` samples the mutex-protected bus statistics before each call.
  Below 10% occupancy it pops one event. At 10%, 25%, 50% and 75% the
  limits increase to 4, 8, 16 and 32.
- `fill` starts at four, doubles after a full drain and halves after a
  half-full or smaller drain, bounded between two and 32.
- `mixed` alternates 4,096 evenly paced submissions and 4,096 in groups
  of 512, eight cycles at a target of 250,000 attempts/s with zero wait.
  Phase follows submission sequence. Both policies are benchmark-only.

Median per-run delivery P99.9 in µs at 1,024 slots. Each cell shows
**overall / steady phase / burst phase**. Overall uses all delivered
events in a run. Published events passed FIFO and accounting checks.
No mixed attempts were rejected at this capacity across 7,864,320 attempts.

| Limit or policy | Linux | Windows |
|---|---:|---:|
| Single | 60.91 / 21.00 / 63.40 | 59.05 / 35.50 / 62.30 |
| 4 | 32.61 / 22.01 / 34.10 | 39.85 / 30.20 / 42.15 |
| 8 | 32.65 / 21.93 / 34.21 | 36.60 / 32.30 / 36.75 |
| Depth | 69.89 / 21.47 / 72.57 | 56.30 / 31.65 / 57.75 |
| Fill | 42.20 / 23.08 / 45.03 | 34.90 / 28.90 / 35.40 |

Four beat single-event delivery in 11/12 Linux and 12/12 Windows rounds.
Depth averaged roughly one event per call on both hosts. Its first
threshold requires 103 queued events and sampling adds a lock. This trial
cannot separate those costs. Fill beat four in 1/12 Linux and 9/12 Windows
rounds. Keep four as a simple starting point for burst-oriented callers.
Test eight on the deployment host before choosing a limit.

At 64 slots, four rejected 19 mixed attempts on Linux and 2,107 on Windows
out of 786,432 each. At 1,024 slots with a slow consumer, four rejected
2.616% and 86.962% respectively with zero wait. A 1 ms budget brought both
to zero in these runs. Adaptive batching cannot guarantee delivery when
a consumer falls behind. Hosted runner timing varies across experiments.

### Windows laptop follow-up and adoption decision

Tested the benchmark sources at c689e1982a9e308050ab93a44ae7af227a40f80e
on a Ryzen 3 3200U (two cores, four logical processors) with Windows and
MSYS2 UCRT64 GCC 15.2, C++20, `-O3 -DNDEBUG -pthread`. The host was shared
with other desktop tasks. Compare within an experiment. Local probe results
below are summaries of separate diagnostic builds. No profiling hooks ship
in the bus.

#### Validate the candidate on a second workload sample

Run `basalt_market_bus_benchmark` once per setting in shuffled order per
round. At 1,024 slots, the first sweep (one warm-up, seven measured rounds,
1/2/4/8/16/32/64/depth/fill) favored 32 on mixed traffic. A separate ten-round
comparison of 1/4/32 reversed the ranking. Each cell is the median per-run
delivery P99.9 in µs.

| Profile | Single | 4 | 32 |
|---|---:|---:|---:|
| Mixed, first sweep | 492.2 | 340.2 | 236.1 |
| Mixed, follow-up | 238.8 | 325.6 | 288.1 |
| Burst, follow-up | 426.7 | 365.6 | 255.0 |
| Saturation, follow-up | 281.7 | 431.9 | 393.9 |
| Slow with 1 ms budget, follow-up | 3,695.1 | 2,978.7 | 2,780.0 |

Four beat single in 3/10 mixed rounds and 6/10 burst rounds. No mixed or
burst attempts were rejected at this capacity in the follow-up. Under
saturation, 32 increased median delivery rate from 771k to 974k/s while
increasing tail latency. Under slow zero-wait load, four rejected 6 of
655,360 attempts, far below the hosted Windows result. A zero budget still
runs the synchronization and deadline checks. Producer speed, scheduling and
runtime differ between machines. The timeout fraction depends on the offered
load. All accepted events passed FIFO and timeout accounting checks.

#### Separate stalls from queue residence

A Windows-only diagnostic sampled `ReadThreadProfilingData` on the
consumer after each successful retrieval. For each event, measure from
before publish (before retries on the raw ring) to retrieval. Timestamp
after successful push to obtain a conservative lower bound on post-push
delay. A gap is the interval between consecutive successful consumer returns.
Count a dominant gap when its overlap after push accounts for at least
half the event's latency. Check whether the consumer context switch count
increased across that gap.

Twelve shuffled rounds after one warm-up, 1,024 slots, 250,000 sequence IDs
per raw ring trial and 65,536 mixed attempts per bus trial. Pool events at
or above the nearest-rank P99.9 position in each trial, taking exactly
`floor(delivered / 1000) + 1` events. Several events can share one stall.

| Unpinned path | Tail events | ≥half after push | Dominant gap | Dominant gap with switch |
|---|---:|---:|---:|---:|
| Raw ring, yield on retry | 3,012 | 2,999 | 1,433 | 1,183 |
| Bus single | 792 | 790 | 266 | 266 |
| Bus limit 4 | 792 | 732 | 529 | 511 |
| Bus limit 32 | 792 | 765 | 765 | 721 |

For four, 296 of 529 dominant gaps spent at least half their wall time
inside the condition-variable wait including reacquisition, and 57 spent
at least half in explicit mutex acquisition. These spans include scheduling
time and can begin before the event arrives. Normal blocking also switches
threads. The data locate delay in consumer progress and backlog but cannot
isolate preemption, wake-up delay or lock contention. Sampling adds overhead.

With four and a separate timestamp-only build (12 measured rounds), median
mixed P99.9 was 1.09 ms under OS scheduling, 11.72 ms on sibling processors
0/1 and 12.36 ms on separate cores 0/2. Avoid hard-coded affinity. In nine
raw-ring trials per placement, packing both counters into one cache line
changed median throughput from 5.44 to 6.62 million/s unpinned and 4.64 to
4.23 million/s on 0/2. Windows reported zero configured hardware counters.
These timings cannot identify coherence traffic or cache misses.

#### Check the original ring observation without profiling

In a local variant of `basalt_spsc_ring_benchmark`, shuffle three cases
within each round at 1,024 slots. Keep the ring and mutex deque algorithms
unchanged and add a ring case replacing both retry yields with x86 PAUSE.
After one warm-up, medians across 12 rounds were as follows.

| Case | Million messages/s | P99.9 µs |
|---|---:|---:|
| Ring with yield | 5.46 | 2,918.9 |
| Ring with PAUSE | 6.48 | 3,386.6 |
| Mutex deque | 4.25 | 1,052.4 |

The deque beat the yielding ring on P99.9 in 10/12 rounds. PAUSE beat
yield in 6/12. The worst round exceeded 250 ms for both the yielding ring
and deque. Keep those outliers in the results. A retry change alone did
not consistently resolve the historical tail problem.

In a separate capacity check, shuffle `basalt_spsc_ring_benchmark 64`,
`256` and `1024` in each round using the unmodified executable. Discard one
warm-up and measure 12 rounds. All 250,000 messages per trial were delivered
in order. The producer retries until accepted.

| Slots | Million messages/s | Median P50 µs | Median P99.9 µs | Lower P99.9 vs 1,024 |
|---|---:|---:|---:|---:|
| 64 | 7.64 | 4.95 | 117.6 | 12/12 |
| 256 | 7.86 | 21.1 | 210.4 | 11/12 |
| 1,024 | 7.79 | 76.4 | 1,167.8 | Reference |

Capacity is a reproducible lever on this host. A deeper queue can leave
more events behind a stalled consumer. Capacity also changes working set
and retry behavior. The raw ring retries on full, whereas the bus can reject
a publish. The ten-round saturation follow-up at limit four rejected one
attempt at 64 slots and none at 1,024. Do not shrink a live queue solely
on the basis of the raw-ring latency.

#### Consumer audit

- [PlatformRunner](../src/platform/platform_runner.cpp) subscribes to one
  instrument, steps the synthetic provider once and drains before the next
  cycle. Normally only one event is available. A batch would also remove
  later events before processing errors can stop the loop. Keep single pops.
- [Benchmark runner](../src/bench/benchmark_runner.cpp) records elapsed time
  and queue depth before draining. Batching cleanup would leave its measured
  workload unchanged. Keep the existing control.
- The new market bus benchmark exercises both APIs. Keep batching opt-in
  for concurrent consumers that can handle a retrieved prefix on errors.
  No production caller, queue capacity, counter layout or memory ordering
  changes are justified by these measurements.
