"""Run matched Chronos plans with bounded parallel workers and reproducible seed order."""
import argparse
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import statistics
import subprocess
import tempfile
import time


def unique(pairs):
    obj = dict(pairs)
    if len(pairs) != len(obj):
        raise ValueError("Repeated JSON key")
    return obj


def digest(value):
    return sha256(json.dumps(value,sort_keys=True,separators=(",",":"),allow_nan=False).encode()).hexdigest()


def load(path):
    if path.stat().st_size > 2*1024*1024:
        raise ValueError("Plan exceeds Chronos worker input limit")
    def unsigned(token):
        # Python's int("-0") loses the sign that the native decoder rejects.
        if token.startswith("-"):
            raise ValueError("Expected unsigned plan integer")
        return int(token)
    return valid_plan(json.loads(path.read_bytes(), object_pairs_hook=unique, parse_int=unsigned))


def valid_plan(doc):
    keys = {"config", "schema", "until_ns", "trace_limit", "max_events"}
    if (not isinstance(doc, dict) or not {"config", "schema", "until_ns"} <= doc.keys() <= keys
            or type(doc["schema"]) is not int or doc["schema"] != 1 or not isinstance(doc["config"], dict)
            or not isinstance(doc["until_ns"],str) or not doc["until_ns"].isascii()
            or not doc["until_ns"].isdigit() or len(doc["until_ns"]) > 19
            or str(int(doc["until_ns"])) != doc["until_ns"] or int(doc["until_ns"]) > 2**63-1):
        raise ValueError("Expected a Chronos 1 plan")
    # trial_plan replaces trace collection and seed fields. Check the original
    # controls first so an invalid input cannot be recorded as a valid study.
    def bounded(source,key,maximum):
        value = source.get(key,0)
        if type(value) is not int or not 0 <= value <= maximum:
            raise ValueError(f"Invalid Chronos plan field {key}")
    bounded(doc,"trace_limit",4096)
    bounded(doc,"max_events",2000000)
    for stream in ("tie","strategy","economy","latency"):
        bounded(doc["config"],stream+"_seed",2**64-1)
    return doc


def trial_plan(plan,seed,mode):
    config = plan["config"].copy()
    for stream in (["tie"] if mode == "ties" else ["economy", "strategy", "latency", "tie"]):
        config[stream + "_seed"] = seed
    return {**plan, "config":config, "trace_limit":0}


def run_one(worker, plan, seed, mode):
    request = trial_plan(plan,seed,mode)
    start = time.perf_counter_ns()
    proc = subprocess.run([worker], input=json.dumps(request, allow_nan=False).encode(),
                          capture_output=True, check=True, timeout=420)
    elapsed = time.perf_counter_ns() - start
    result = json.loads(proc.stdout)
    if result["status"] != "horizon" or result["checkpoint"]["config"] != request["config"]:
        raise RuntimeError("Incomplete trial or changed configuration")
    return {"digest":result["checkpoint"]["sha256"], "events":result["checkpoint"]["events"],
            "summary":result["summary"], "observed":result["observed"]}, elapsed


def cached_trial(path, key, invoke):
    """Publish a whole verified trial without replacing another writer's result."""
    def read():
        if path.stat().st_size > 1024*1024:
            raise ValueError("Oversized cached trial")
        record = json.loads(path.read_bytes(),object_pairs_hook=unique)
        if record["key"] != key or digest([key,record["result"]]) != record["checksum"]:
            raise ValueError(f"Invalid cached trial {path.name}")
        return record["result"]

    if path.exists():
        return read(), None
    result, duration = invoke()
    record = {"key":key, "result":result, "checksum":digest([key,result])}
    with tempfile.TemporaryDirectory(dir=path.parent) as folder:
        complete = Path(folder) / "trial.json"
        complete.write_text(json.dumps(record,allow_nan=False),encoding="utf-8")
        try:
            # Windows rename fails on an existing destination. POSIX rename
            # replaces it, so use an exclusive hard link there instead.
            if os.name == "nt":
                complete.rename(path)
            else:
                os.link(complete,path)
        except FileExistsError:
            if read() != result:
                raise ValueError("Concurrent trials disagree")
    return result, duration


def ordered_trials(pool, run, tasks, jobs):
    # Keep a small prefetch window. A failed trial must not leave thousands
    # of expensive subprocesses queued while the executor is shutting down.
    pending = deque()
    try:
        for task in tasks:
            pending.append(pool.submit(run,task))
            if len(pending) >= 2*jobs:
                yield pending.popleft().result()
        while pending:
            yield pending.popleft().result()
    finally:
        for future in pending:
            future.cancel()


def campaign(worker, a, b, first, count, mode, jobs, cache=None):
    valid_plan(a)
    valid_plan(b)
    if a["until_ns"] != b["until_ns"]:
        raise ValueError("Horizons must match")
    if not (1 <= jobs <= 8 and 1 <= count <= 1024 and first >= 0 and first+count <= 2**53):
        raise ValueError("Invalid bounds for worker count or safe seed range")
    if mode not in ("ties", "all"):
        raise ValueError("Unknown seed mode")
    worker = worker.resolve(strict=True)
    worker_hash = sha256(worker.read_bytes()).hexdigest()

    def verify_worker():
        if sha256(worker.read_bytes()).hexdigest() != worker_hash:
            raise ValueError("Worker binary changed during collection")

    if cache is not None:
        cache.mkdir(parents=True,exist_ok=True)
    plans = [(plan,digest([1,worker_hash,mode,plan])) for plan in (a,b)]

    def run(task):
        (plan, identity), seed = task
        if cache is None:
            return run_one(worker,plan,seed,mode)

        def execute():
            result = run_one(worker,plan,seed,mode)
            # A failed campaign leaves completed trials available for reuse.
            # Check the build before publishing under its original cache key.
            verify_worker()
            return result

        key = digest([identity,seed])
        return cached_trial(cache / (key+".json"),key,execute)

    tasks = [(plan,seed) for seed in range(first,first+count) for plan in plans]
    rows, timings = [], []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        ordered = ordered_trials(pool,run,tasks,jobs)
        for seed in range(first,first+count):
            left, t1 = next(ordered)
            right, t2 = next(ordered)
            rows.append({"seed":seed, "baseline":left, "current":right})
            timings.extend(t for t in (t1,t2) if t is not None)
    result = {"schema":1, "baseline":a, "current":b, "mode":mode, "rows":rows}
    verify_worker()
    return {"result":result, "sha256":digest(result),
            "host":{"worker_sha256":worker_hash, "jobs":jobs, "reused":len(tasks)-len(timings),
                    "median_trial_ns":statistics.median(timings) if timings else None,
                    "max_trial_ns":max(timings,default=None)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("worker", "baseline", "current", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--first",type=int,default=0)
    parser.add_argument("--pairs",type=int,default=8)
    parser.add_argument("--jobs",type=int,default=2)
    parser.add_argument("--mode",choices=("all","ties"),default="all")
    parser.add_argument("--cache",type=Path,help="Resume whole trials from a trusted local cache directory")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new campaign output file")
    result = campaign(args.worker,load(args.baseline),load(args.current),
                      args.first,args.pairs,args.mode,args.jobs,args.cache)
    with args.output.open("x",encoding="utf-8") as out:
        json.dump(result,out,sort_keys=True,allow_nan=False)
    print(result["sha256"])


if __name__ == "__main__":
    main()
