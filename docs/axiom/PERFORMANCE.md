# Scale, measurement and limits

The [scale plan](../../experiments/axiom/scale.json) used one worker and seed 42. The pre-change executable is identified by SHA-256 prefix 7d2942 and the post-change executable by eba346. [Full measurements](reference/resources.csv) include all state digests. The optimized build includes the lookup change committed at eda251a. The comparison involved a working-tree build before that commit. All nine pairs produced identical terminal image digests, order counts and fill counts.

| Traders | Steps | Step time before → after (ms) | After wall (ms) | Orders / fills | Peak process MB |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 25 | 1,000 | 147 → 49 | 196 | 1,314 / 140 | 14 |
| 100 | 1,000 | 1,974 → 459 | 845 | 6,996 / 2,341 | 35 |
| 500 | 100 | 4,015 → 627 | 1,069 | 3,266 / 1,248 | 37 |
| 1,200 | 30 | 8,488 → 1,331 | 2,137 | 2,191 / 560 | 54 |
| 2,500 | 10 | 10,136 → 1,527 | 3,012 | 1,472 / 311 | 86 |
| 5,000 | 4 | 14,282 → 1,774 | 4,730 | 1,099 / 215 | 155 |
| 9,987 | 2 | 22,039 → 2,968 | 8,859 | 841 / 140 | 296 |
| 96 | 10,000 | 24,334 → 11,486 | 13,996 | 57,959 / 15,959 | 158 |
| 96 sparse | 100,000 | 2,193 → 974 | 3,116 | 3,112 / 1,343 | 25 |

## Attribution

[World invariant verification](../../src/economy/world.cpp) repeatedly accumulated reserved quantities and then indexed scratch maps by account and position. Missing entries materialized zeros, creating allocator and tree work even where almost every position had no reservation. Using find and a zero fallback retains every check. The largest relative saving appears in dense allocations with few active orders per position. This single-pair experiment measures elapsed impact. It does not measure cache misses or isolate each allocation. Wall time also includes startup, generating or reading Genesis, serialization, restoration, compression and trace inspection. It excludes later Python analysis and final marker publication. Worker step time includes staging and any journal rollover, with separate observation timing. Do not infer matching latency from steps per second.

The 9,987-trader run had 10,000 ledger accounts. Its after-change checkpoint took 6,013,874 bytes, restore 1,653 ms, sample/observation work 21 ms and compressed trace 36,526 bytes. Just two steps reveal initialization and dense book costs. They do not test sustained trading at that scale. The 10,000-step run required a 10,372,517-byte terminal image, about 394 ms of observation and 484 ms of restore. Native state staging, ordered participant scans, pre-existing order lookup, full conservation checks, rebuilding positions and serialization still cost work. The runtime retains authoritative receipts and bounded operational reports. The external tape preserves execution detail when display histories truncate. The analyzer reconstructs each order once and indexes release and quote times by binary search. Search for eligible earnings can walk older records. No evidence here justifies changing queue semantics, using concurrent matching or dropping historical receipts.

## A million is conditional

With 25 participants, cadence 1,800, samples every 3,000 and closes every 300 steps, [two million-step executions](../../experiments/axiom/million.json) each produced 6,544 orders and 1,541 fills. The first took 3.383 seconds wall, with 2.002 seconds in steps. The second restored at 500,001 in 205 ms from 637,320 bytes and took 3.798 seconds wall. Peak process memory was approximately 30 and 31 MB. Both produced state `7822b0e4b1930e98b9339c008033582194addb7b52f7a79cd0bf77acd41aeaad`. Many steps had no orders. The sparse throughput figure cannot be extrapolated to the active case.

[Normal cadence at 96 traders](../../experiments/axiom/capacity.json) stopped at step 20,108 with ORDER_CAPACITY after roughly 47.3 s wall. The 100,000-order limit protects receipt replay. The attempt is a failure in the study inventory. Journal compaction every 100,000 commands does not discard receipts. Capacity stop is different from an accounting mismatch, deadlock or timeout. No hangs were observed in the reported campaign. No general liveness or memory bound beyond these checks is claimed.

## Admission and frontend cost

* Input up to 4 MiB. At most 30 million participant-steps and 800,000 participant-samples. Operating periods are capped at the lesser of 10,000 and floor(20,000,000 / (accounts × instruments)). Maximum native trace budget 128 MiB with an independent reader bound and 8 MiB line cap. Image codecs also have size limits. Exceeding any runtime bound can still fail an admitted job.
* Check free space before each run (at least 1 GiB), up to four workers and 512 jobs. Timeout defaults to 180 seconds per worker and can be set to 1–900. This is not an aggregate disk quota. Keep storage headroom for permanent files, retries and temporary copies. Python analysis is offline and may use substantially more memory than the compressed trace. Large analyses should run serially.
* A 16 MiB report cap, 240-point paths, 40 statement points per issuer, 100 investor details, 120 correlation pairs and a single active diagnostic bound rendering. Detailed paths are evenly indexed, with endpoints retained. Transient events can be missed. Statistics use unthinned observations. The workstation's entry bundle went from 506.72 to 489.24 kB with deferred loading. The research chunk is 18.01 kB before gzip. These are bundle sizes. Browser frame timing and sustained memory under maximum-size imports were not benchmarked.
