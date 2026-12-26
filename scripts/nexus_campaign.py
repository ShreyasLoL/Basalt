"""Run matched Chronos plans with bounded parallel workers and reproducible seed order."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
from pathlib import Path
import statistics
import subprocess
import time


def unique(pairs):
    obj = dict(pairs)
    if len(pairs) != len(obj):
        raise ValueError("Repeated JSON key")
    return obj


def load(path):
    if path.stat().st_size > 2*1024*1024:
        raise ValueError("Plan exceeds Chronos worker input limit")
    doc = json.loads(path.read_bytes(), object_pairs_hook=unique)
    keys = {"config", "schema", "until_ns", "trace_limit", "max_events"}
    if (not isinstance(doc, dict) or not {"config", "schema", "until_ns"} <= doc.keys() <= keys
            or doc["schema"] != 1 or not isinstance(doc["config"], dict)):
        raise ValueError("Expected a Chronos 1 plan")
    return doc


def run_one(worker, plan, seed, mode):
    config = plan["config"].copy()
    for stream in (["tie"] if mode == "ties" else ["economy", "strategy", "latency", "tie"]):
        config[stream + "_seed"] = seed
    request = {**plan, "config":config, "trace_limit":0}
    start = time.perf_counter_ns()
    proc = subprocess.run([worker], input=json.dumps(request, allow_nan=False).encode(),
                          capture_output=True, check=True, timeout=420)
    elapsed = time.perf_counter_ns() - start
    result = json.loads(proc.stdout)
    if result["status"] != "horizon" or result["checkpoint"]["config"] != config:
        raise RuntimeError("Incomplete trial or changed configuration")
    return {"digest":result["checkpoint"]["sha256"], "events":result["checkpoint"]["events"],
            "summary":result["summary"], "observed":result["observed"]}, elapsed


def campaign(worker, a, b, first, count, mode, jobs):
    if a["until_ns"] != b["until_ns"]:
        raise ValueError("Horizons must match")
    if not (1 <= jobs <= 8 and 1 <= count <= 1024 and first >= 0 and first+count <= 2**53):
        raise ValueError("Invalid bounds for worker count or safe seed range")
    if mode not in ("ties", "all"):
        raise ValueError("Unknown seed mode")
    worker = worker.resolve(strict=True)

    def run(task):
        plan, seed = task
        return run_one(worker, plan, seed, mode)

    tasks = [(plan,seed) for seed in range(first,first+count) for plan in (a,b)]
    rows, timings = [], []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        ordered = pool.map(run,tasks)
        for seed in range(first,first+count):
            left, t1 = next(ordered)
            right, t2 = next(ordered)
            rows.append({"seed":seed, "baseline":left, "current":right})
            timings.extend([t1,t2])
    result = {"schema":1, "baseline":a, "current":b, "mode":mode, "rows":rows}
    stable = json.dumps(result, sort_keys=True, separators=(",",":")).encode()
    return {"result":result, "sha256":sha256(stable).hexdigest(),
            "host":{"worker_sha256":sha256(worker.read_bytes()).hexdigest(), "jobs":jobs,
                    "median_trial_ns":statistics.median(timings), "max_trial_ns":max(timings)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("worker", "baseline", "current", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--first",type=int,default=0)
    parser.add_argument("--pairs",type=int,default=8)
    parser.add_argument("--jobs",type=int,default=2)
    parser.add_argument("--mode",choices=("all","ties"),default="all")
    args = parser.parse_args()
    result = campaign(args.worker,load(args.baseline),load(args.current),
                      args.first,args.pairs,args.mode,args.jobs)
    with args.output.open("x",encoding="utf-8") as out:
        json.dump(result,out,sort_keys=True,allow_nan=False)
    print(result["sha256"])


if __name__ == "__main__":
    main()
