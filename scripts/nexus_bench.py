"""Reproducible whole-run host timings with optional same-machine regression checks."""
import argparse
from hashlib import sha256
import json
import math
from pathlib import Path
from statistics import median
from time import perf_counter_ns
if __package__:
    from .nexus_replay import request
else:
    from nexus_replay import request


def bench(worker, plan, count):
    reference = request(worker, plan)
    if reference["status"] != "horizon":
        raise ValueError("Benchmark did not reach the horizon")
    times = []
    for _ in range(count):
        start = perf_counter_ns()
        result = request(worker, plan)
        times.append(perf_counter_ns() - start)
        if result != reference:
            raise ValueError("Nondeterministic benchmark")
    cp = reference["checkpoint"]
    return {"sha256":cp["sha256"],"events":cp["events"],"runs":count,
            "median_ns":median(times),"min_ns":min(times),"max_ns":max(times)}


def compare(data, previous, tolerance):
    if data["cases"].keys() != previous["cases"].keys():
        raise ValueError("Different benchmark sets")
    for name, row in data["cases"].items():
        prior = previous["cases"][name]
        if row["sha256"] != prior["sha256"]:
            raise ValueError(f"Output divergence in {name}")
        if row["median_ns"] > prior["median_ns"] * (1+tolerance):
            raise ValueError(f"Median runtime regression in {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("worker",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--baseline",type=Path)
    parser.add_argument("--runs",type=int,default=5)
    parser.add_argument("--tolerance",type=float,default=.25)
    args = parser.parse_args()
    if not 3 <= args.runs <= 100 or not math.isfinite(args.tolerance) or args.tolerance < 0:
        parser.error("Use 3–100 runs and nonnegative tolerance")
    root = Path(__file__).resolve().parents[1] / "experiments" / "chronos"
    worker = args.worker.resolve(strict=True)
    data = {"worker":sha256(worker.read_bytes()).hexdigest(),"cases":{}}
    for name in ("operating","supply"):
        plan = json.loads((root/(name+".json")).read_bytes())
        plan["trace_limit"] = 0
        data["cases"][name] = bench(worker,plan,args.runs)
    with args.output.open("x") as stream:
        json.dump(data,stream,sort_keys=True)
    print(json.dumps(data))
    if args.baseline:
        compare(data,json.loads(args.baseline.read_bytes()),args.tolerance)


if __name__ == "__main__":
    main()
