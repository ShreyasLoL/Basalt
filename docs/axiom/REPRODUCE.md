# Reproduce the campaign

Start with [one small study](RESEARCH.md). The larger experiments are optional, CPU intensive and independent of the server. From the repository root with Python 3.11+, create a **new** output root. Existing collections resume only with byte-identical workers and the same plan. Use a separate root to compare builds. Do not overwrite earlier reports.

## Compare the historical benchmark

```powershell
cmake --build build-genesis-verify --target basalt_world_bench basalt_axiom --parallel 3
python -B scripts/axiom_freeze.py --bench build-genesis-verify/basalt_world_bench.exe
```

This invokes the current benchmark on the 20 parameter combinations read with `git show` from commit 318672b. Each JSON line gives the compared fields, binary identity and status. Time and derived flags are excluded. The initial pre-change executable and the final executable each matched all 20 rows here. For the exact historical build, use a separate checkout of that commit, an identical toolchain and its own build directory. The comparator stays in the current checkout. The [two source CSVs](../equilibrium/EXPERIMENTS.md) use their original observation semantics.

## Rerun the Axiom studies

This Windows PowerShell example uses one current worker. It deliberately runs scale twice to verify state identity. For a performance comparison use a separately built pre-optimization worker for scale_before, for example from revision 92a9729. Both speed arms already have measured rows in [resources](reference/resources.csv). On multi-configuration builds specify the actual Release executable.

```powershell
$worker = 'build-genesis-verify/basalt_axiom.exe'
$before = $worker
$root = 'out/my-axiom'
$select = [ordered]@{
    training=0
    validation=9
    holdout=0
    interaction=0
    supply=13
    liquidity=0
    ecology=30
    dominance=12
    extremes=0
    scale_before=7
    scale_after=7
    million=0
    capacity=0
}
foreach ($name in $select.Keys) {
    $source = if ($name.StartsWith('scale_')) { 'scale' } else { $name }
    $exe = if ($name -eq 'scale_before') { $before } else { $worker }
    $jobs = if ($source -in 'scale','capacity','million') { 1 } else { 2 }
    $expected = if ($name -eq 'capacity') { 3 } else { 0 }
    python -B -m scripts.axiom.run "experiments/axiom/$source.json" "$root/$name" --worker $exe --jobs $jobs --timeout 900
    if ($LASTEXITCODE -ne $expected) { throw "Inspect $name before continuing" }
    python -B -m scripts.axiom.analyze "$root/$name" "$root/verified-$name.json" --select $select[$name]
    if ($LASTEXITCODE -ne $expected) { throw "Analysis failed for $name" }
    python -B -m scripts.axiom.verify $root --study $name
    if ($LASTEXITCODE -ne 0) { throw "Reference drift in $name" }
}
python -B -m scripts.axiom.evidence $root "$root/tables"
```

To reproduce only one study, keep its entry in the ordered table and skip the last line. `verify` checks the registered plan, artifact hashes, counts and ordered vector of native state digests, preserving the expected failure at 20,108. It reports executable differences separately. The analyzer checks the trace contents and recalculates economic metrics. The reducer expects all 13 verified snapshots from the current working tree's experiment set. It emits CSV to a new directory. Never treat a state comparison alone as validation of a revised statistic.

## Reading the evidence

* [studies.csv](reference/studies.csv) identifies 623 registered attempts. 602 completed economic simulations plus 20 successful scale and horizon runs, and one deliberate capacity probe that failed. Repeats, baseline comparisons, development smoke tests and process tests are separate. Stars mark tracked edits at coordinator launch. The sole failed run has no completed revision field in this table. Its original marker recorded 563c99c with local changes. The replay recorded 2d6aa21 with clean tracked files. Both used the 6fb6d5 worker.
* Hashes cover the original worker and plan collection, Python analysis module contents and ordered list of terminal hashes (null for a failure). Python module digests differ between some exports because the separate evidence reducer was added while analyses were finishing. Subsequent validation tightened admission and file publication. Do not expect identical timing fields, directory names, binary hashes or Python source fingerprints following a rebuild. The 7d2942 group used the earlier worker, eba346 used optimized validation and 6fb6d5 includes sparse journal rollover. Versioned native images are the economic comparison key.
* [medians.csv](reference/medians.csv) rounds finite summaries to eight significant digits. Blank cells represent undefined results. The planned and complete columns refer to jobs. Use the full snapshot's per-field n and missing counts when interpreting conditional medians. [effects.csv](reference/effects.csv) contains selected matched comparisons for validation, transfer, interaction, supply and dense participation. Empty intervals follow the [inference rules](VALIDATION.md). The full snapshots include all metrics and per-seed differences.
* The group tables are sufficient to check the main reported contrasts. To inspect a different company at a particular date, rerun analysis with the appropriate selection or inspect the compressed trace. Early milestones and external evidence are described in [progress](PROGRESS.md) and [empirical context](VALUATION.md).

## Retrieve a synthetic transaction series

The following creates the comparator input used in the valuation study from your own run. In the cycle format, order slot two identifies the instrument. The final slot lists fills in execution order. Fill slot one is price. Other records have different schemas, including an integer order count in the terminal record.

```powershell
@'
import gzip, json, pathlib
root = pathlib.Path("out/my-axiom")
with gzip.open(root/"extremes/0000/0/trace.gz") as rows, (root/"prints.csv").open("x") as f:
    print("sequence,price",file=f)
    i = 0
    for row in map(json.loads,rows):
        if row["kind"] == "cycle":
            for order in row["orders"]:
                if order[2] == 9001:
                    for fill in order[-1]:
                        print(i,fill[1],sep=",",file=f)
                        i += 1
'@ | python -B -
python -B -m scripts.axiom.compare out/my-axiom/verified-extremes.json 9001 out/my-axiom/prints.csv out/my-axiom/compare.json --source "Local BASALT seed 42 market 9001, all synthetic prints in minor units through step 6000"
```
