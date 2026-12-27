"""Reproducible whole-run host timings with optional same-machine regression checks."""
import argparse
from fractions import Fraction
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
    if not math.isfinite(tolerance) or tolerance < 0:
        raise ValueError("Invalid benchmark tolerance")
    if data["cases"].keys() != previous["cases"].keys():
        raise ValueError("Different benchmark sets")
    # Preserve decimal tolerances at the inclusive boundary. For example,
    # binary floating point rounds 100 * (1 + 0.15) just below 115.
    limit = 1 + Fraction(str(tolerance))
    for name, row in data["cases"].items():
        prior = previous["cases"][name]
        for sample in (prior,row):
            times = [sample[key] for key in ("min_ns","median_ns","max_ns")]
            if (not all(type(t) in (int,float) and math.isfinite(t) and t > 0 for t in times)
                    or times != sorted(times) or type(sample["runs"]) is not int
                    or not 3 <= sample["runs"] <= 100):
                raise ValueError(f"Invalid benchmark measurements in {name}")
        if row["sha256"] != prior["sha256"] or row["events"] != prior["events"]:
            raise ValueError(f"Output divergence in {name}")
        if Fraction(row["median_ns"]) > Fraction(prior["median_ns"]) * limit:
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
    if args.output.exists():
        parser.error("Choose a new benchmark output file")
    previous = json.loads(args.baseline.read_bytes()) if args.baseline else None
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
        compare(data,previous,args.tolerance)


if __name__ == "__main__":
    main()
