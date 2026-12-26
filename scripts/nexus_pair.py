"""Reproduce one offline seed and export both verified checkpoints to the desktop."""
import argparse
import json
from pathlib import Path
import time

if __package__:
    from .nexus_campaign import trial_plan
    from .nexus_replay import request
    from .nexus_report import check, read_campaign
else:
    from nexus_campaign import trial_plan
    from nexus_replay import request
    from nexus_report import check, read_campaign


def encoded(value):
    return json.dumps(value,separators=(",",":"),allow_nan=False).encode()


def desktop_limits(plan, events):
    config = plan["config"]
    if (events > 100000 or config.get("population",96) > 256 or len(config.get("commands",[])) > 256
            or config.get("capacity",100000) > 100000 or len(encoded(config)) > 48*1024
            or any(config.get(name+"_seed",0) >= 2**53 for name in ("economy","strategy","latency","tie"))):
        raise ValueError("Trial exceeds desktop limits")


def comparison(data,worker,seed):
    study = check(data)
    row = next((r for r in study["rows"] if r["seed"] == seed),None)
    if row is None:
        raise ValueError("Seed outside campaign")
    pair = {"format":"basalt-comparison-1"}
    saved = time.time_ns()//1000000
    for side in ("baseline","current"):
        trial = row[side]
        plan = trial_plan(study[side],seed,study["mode"])
        desktop_limits(plan,trial["events"])
        result = request(worker.resolve(strict=True),plan)
        cp = result["checkpoint"]
        if (result["status"] != "horizon" or cp["sha256"] != trial["digest"]
                or cp["events"] != trial["events"] or cp["config"] != plan["config"]
                or result["summary"] != trial["summary"] or result["observed"] != trial["observed"]):
            raise ValueError(f"Failed to reproduce {side} for seed {seed}")
        if len(encoded(cp)) > 65536:
            raise ValueError("Checkpoint exceeds desktop limits")
        pair[side] = {"version":1,"saved":saved,"name":f"{side.title()} seed {seed}",
                      "until":plan["until_ns"],"checkpoint":cp}
    return pair


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("worker",type=Path)
    parser.add_argument("campaign",type=Path)
    parser.add_argument("seed",type=int)
    parser.add_argument("destination",type=Path)
    args = parser.parse_args()
    pair = comparison(read_campaign(args.campaign),args.worker,args.seed)
    with args.destination.open("xb") as stream:
        stream.write(encoded(pair))
    for side in ("baseline","current"):
        print(side,pair[side]["checkpoint"]["sha256"])


if __name__ == "__main__":
    main()
