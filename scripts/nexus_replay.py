"""Check randomized interventions at a deterministic cut with one or more workers."""
from pathlib import Path
import argparse
import json
from random import Random
import subprocess


def request(worker, spec):
    result = subprocess.run([worker], input=json.dumps(spec).encode(), check=True,
                            capture_output=True, timeout=90)
    return json.loads(result.stdout)


def generate(seed):
    rng = Random(seed)
    population = rng.choice([12,24,36,48])
    delay = rng.choice(["quotes","reports","service"])
    config = {
        "version":1, "population":population, "economy_seed":seed, "tie_seed":seed,
        "latency_seed":seed, "strategy_seed":seed, "scenario":rng.choice(["equilibrium","steady"]),
        "defaults":{"order":["0","7","130"],"market":{"min":"1","max":"2000000"},"service":"2"},
        "production":{"firm":rng.randrange(13),"start":1,"periods":1,"capacity_bps":rng.randrange(10000),
                      "demand_bps":rng.randrange(20001),"overhead_bps":rng.randrange(40001)},
        "rules":[{"actor":1,"strategy":seed%8,"reports":bool(seed%2),"risk_bps":rng.randrange(10001),
                  "horizon":rng.randint(1,5),"sensitivity":rng.randrange(11),"max_spread":rng.randrange(6)}],
        "windows":[{"effect":delay,"actor":0,"after":rng.randrange(150),"length":600,
                    "extra_ns":str(rng.randrange(1,10000000000))},
                   {"effect":rng.choice(["liquidate","withdraw","halt","buy_freeze"]),"actor":rng.randrange(3),
                    "after":rng.randrange(200),"length":500,"extra_ns":"0"}],
    }
    return {"schema":1,"config":config,"until_ns":"64000000001"}


def verify(worker,seed):
    spec = generate(seed)
    result = request(worker,spec)
    if result["status"] != "horizon":
        raise ValueError("Unexpected partial run")
    cut = Random(seed+987).randint(1,result["checkpoint"]["events"]-1)
    partial = request(worker,{**spec,"max_events":cut,"trace_limit":7})
    resumed = request(worker,{"schema":1,"until_ns":spec["until_ns"],"resume":partial["checkpoint"]})
    if result != resumed:
        raise ValueError(f"Inconsistent checkpoint at seed {seed}, revision {cut}")
    return result["checkpoint"]["sha256"], cut, result["summary"]["trades"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("workers",type=Path,nargs="+")
    parser.add_argument("--cases",type=int,default=24)
    args = parser.parse_args()
    if not 1 <= args.cases <= 256:
        parser.error("Use 1–256 cases")
    fills = 0
    for seed in range(args.cases):
        outputs = [verify(w.resolve(strict=True),seed) for w in args.workers]
        if len(set(outputs)) != 1:
            raise ValueError(f"Worker divergence for seed {seed}")
        fills += outputs[0][2]
    print(json.dumps({"workers":len(args.workers),"cases":args.cases,"trades_per_worker":fills}))


if __name__ == "__main__":
    main()
