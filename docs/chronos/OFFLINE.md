# Offline Nexus tools

Use the repository root, Python 3.11 or later with SQLite serialization support and a configured Release build. The examples use PowerShell with single-configuration CMake output. Choose a fresh output filename for each run. The scripts refuse to replace an existing artifact. Research files can include all simulated accounts, instructions and other private state.

```powershell
cmake --build build --target basalt_chronos_worker
$worker = '.\build\basalt_chronos_worker.exe'
New-Item -ItemType Directory -Force out/nexus
```

## Run a matched campaign

```powershell
python -B scripts/nexus_campaign.py $worker experiments/chronos/race.json experiments/chronos/halt.json out/nexus/race.json --mode ties --pairs 64 --jobs 4
python -B scripts/nexus_campaign.py $worker experiments/chronos/operating.json experiments/chronos/supply.json out/nexus/supply.json --pairs 16 --jobs 3
python -B scripts/nexus_report.py out/nexus/supply.json --verify-worker $worker --jobs 2 --csv out/nexus/supply.csv
python -B scripts/nexus_pair.py $worker out/nexus/supply.json 0 out/nexus/seed-0.json
```

Supply two complete Chronos 1 plans with a common absolute horizon. **--first** sets the first seed. Use 1–1,024 pairs and 1–8 parallel workers. The default **all** mode replaces all four seeds. Every trial must reach the horizon. Results are collected in seed order. The campaign identity covers both plans and trial data. A separate host section records the worker digest, parallelism and timings. The report verifies the stored checksum before summarizing. This is a consistency check. For independent verification, provide a separately built worker with **--verify-worker** to repeat every trial.

**Resume a long collection.** Add `--cache out/nexus/trials` to the campaign command. After an interruption, run the same command with that cache and a fresh output path. Every completed trial is stored independently. Extending the seed range can reuse previous trials. The key includes the worker binary, exact plan, stream mode and seed. A changed build or plan gets separate entries. Host timings count only new trials. Use a trusted directory and keep its contents private. Cache checks detect accidental corruption. Anyone who can rewrite the files could also recalculate their checksums.

**Open one pair on the desktop.** The `nexus_pair.py` command above replays seed 0 and checks both native checkpoints, summaries and timings against the campaign. In Chronos choose **Plans, checkpoints and exports → Open comparison** and select `seed-0.json`. The desktop verifies both arms again. Oversized campaigns can still be studied offline when individual runs exceed desktop limits.

**Read the report.** Changes are current minus baseline. The seven sign tests use a Holm adjustment across the report. The final column recomputes the mean after removing each seed in turn and shows the smallest and largest resulting means. A change of sign within this range means one pair can reverse the direction of the mean. The optional CSV has one row per seed, with both checkpoint digests, original counts and signed changes.

## Archive receipts

```powershell
python -B scripts/nexus_archive.py $worker experiments/chronos/operating.json out/nexus/operating.db
python -B scripts/nexus_audit.py $worker out/nexus/operating.db
```

A standalone checkpoint exported by the desktop also works. The worker's optional `--archive` output comes from all accepted receipts, including trades outside the chart window. The SQLite builder checks foreign keys, count totals, sides, price limits, instrument consistency and cumulative quantities on both legs. IDs for orders are decimal text, preserving automatic IDs. The database contains the replay checkpoint in `run`, accepted orders in `orders` and individual fills in `executions`. The `tape` view joins both owners.

For example, in a read-only SQLite client, inspect all fills involving participant 13 in revision-independent execution order.

```sql
SELECT id, time_ns, market, buyer, seller, price, quantity
FROM tape
WHERE buyer = 13 OR seller = 13
ORDER BY id;
```

New archives include three additional views. `settlements` reports the incoming order's committed revision, aggressor side and gross notional. `postings` gives each fill two rows, one per account with opposite signed shares and cash. `participant_flows` aggregates those transfers per actor and instrument and deducts recorded buyer fees once per order. These figures describe exchange activity only. Dividends, opening allocations, operating payments and valuation changes are separate.

The following query finds any settlement that fails to net to zero before fees. A balanced archive returns no rows.

```sql
SELECT revision, market, SUM(units), SUM(gross_cash)
FROM postings
GROUP BY revision, market
HAVING SUM(units) <> 0 OR SUM(gross_cash) <> 0;
```

The read-only audit replays the saved checkpoint and compares every stored receipt and execution against native output. This also detects changes such as an incorrect buyer whose trade prices and quantities still reconcile. The audit covers the base records. Keep the original digest separately to identify a specific run.

The archive is a point-in-time research index. The live exchange continues to retain its own receipts for duplicate prevention and recovery. The [lifetime receipt limit](CAPACITY.md) remains in force. Exporting an archive frees no live capacity.

## Check reproducibility and host time

```powershell
python -B scripts/nexus_replay.py $worker --cases 32
python -B scripts/nexus_bench.py $worker out/nexus/reference.json --runs 5
python -B scripts/nexus_bench.py $worker out/nexus/repeat.json --runs 5 --baseline out/nexus/reference.json --tolerance 0.25
```

The replay tool accepts additional worker paths before **--cases**. For each generated scenario it compares uninterrupted execution to a random checkpoint cut and resume, then checks compiler agreement. The benchmark warms up once per plan, requires deterministic results and compares the median whole-process time including JSON transfer. Only use timing thresholds on comparable hardware with similar background workloads. Virtual time is independent of these measurements.
