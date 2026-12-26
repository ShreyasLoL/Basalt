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
python -B scripts/nexus_report.py out/nexus/supply.json --verify-worker $worker --jobs 2
```

Supply two complete Chronos 1 plans with a common absolute horizon. **--first** sets the first seed. Use 1–1,024 pairs and 1–8 parallel workers. The default **all** mode replaces all four seeds. Every trial must reach the horizon. Results are collected in seed order. The campaign identity covers both plans and trial data. A separate host section records the worker digest, parallelism and timings. The report verifies the stored checksum before summarizing. This is a consistency check. For independent verification, provide a separately built worker with **--verify-worker** to repeat every trial.

## Archive receipts

```powershell
python -B scripts/nexus_archive.py $worker experiments/chronos/operating.json out/nexus/operating.db
```

A standalone checkpoint exported by the desktop also works. The worker's optional `--archive` output comes from all accepted receipts, including trades outside the chart window. The SQLite builder checks foreign keys, count totals, sides, price limits, instrument consistency and cumulative quantities on both legs. IDs for orders are decimal text, preserving automatic IDs. The database contains the replay checkpoint in `run`, accepted orders in `orders` and individual fills in `executions`. The `tape` view joins both owners.

For example, in a read-only SQLite client, inspect all fills involving participant 13 in revision-independent execution order.

```sql
SELECT id, time_ns, market, buyer, seller, price, quantity
FROM tape
WHERE buyer = 13 OR seller = 13
ORDER BY id;
```

The archive is a point-in-time research index. The live exchange continues to retain its own receipts for duplicate prevention and recovery. The [lifetime receipt limit](CAPACITY.md) remains in force. Exporting an archive frees no live capacity.

## Check reproducibility and host time

```powershell
python -B scripts/nexus_replay.py $worker --cases 32
python -B scripts/nexus_bench.py $worker out/nexus/reference.json --runs 5
python -B scripts/nexus_bench.py $worker out/nexus/repeat.json --runs 5 --baseline out/nexus/reference.json --tolerance 0.25
```

The replay tool accepts additional worker paths before **--cases**. For each generated scenario it compares uninterrupted execution to a random checkpoint cut and resume, then checks compiler agreement. The benchmark warms up once per plan, requires deterministic results and compares the median whole-process time including JSON transfer. Only use timing thresholds on comparable hardware with similar background workloads. Virtual time is independent of these measurements.
