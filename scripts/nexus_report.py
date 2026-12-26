"""Summarize a Nexus campaign or verify all trials against another build."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from statistics import mean, median

if __package__:
    from .nexus_campaign import campaign, unique
else:
    from nexus_campaign import campaign, unique


def check(data, worker=None, jobs=2):
    result = data["result"]
    stable = json.dumps(result, sort_keys=True, separators=(",",":"), allow_nan=False).encode()
    if sha256(stable).hexdigest() != data["sha256"]:
        raise ValueError("Campaign result checksum mismatch")
    rows = result["rows"]
    if result["schema"] != 1 or not 1 <= len(rows) <= 1024:
        raise ValueError("Unsupported result")
    first = rows[0]["seed"]
    if [r["seed"] for r in rows] != list(range(first,first+len(rows))):
        raise ValueError("Incomplete or unordered seed series")
    if worker:
        rerun = campaign(worker,result["baseline"],result["current"],first,len(rows),result["mode"],jobs)
        if rerun["sha256"] != data["sha256"]:
            raise ValueError("Reproduced campaign differs")
    return result


def report(data):
    result = data["result"]
    rows = result["rows"]
    yield "# Nexus paired study"
    yield ""
    yield f'{len(rows)} matched pairs from seed {rows[0]["seed"]} through {rows[-1]["seed"]}.'
    yield f'The comparison uses the {result["mode"]} seed mode and ends at {int(result["baseline"]["until_ns"]):,} ns.'
    yield ""
    yield "| Metric | Baseline sum | Current sum | Mean change | Median change | Higher | Lower | Tied |"
    yield "| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"
    for key in ("trades","accepted","rejected","cancelled","decisions","skipped","overloaded"):
        a,b = ([r[arm]["summary"][key] for r in rows] for arm in ("baseline","current"))
        delta = [y-x for x,y in zip(a,b)]
        up,down = sum(x>0 for x in delta),sum(x<0 for x in delta)
        yield (f"| {key} | {sum(a)} | {sum(b)} | {mean(delta):+.3f} | {median(delta):+g} | "
               f"{up} | {down} | {len(rows)-up-down} |")
    yield ""
    yield "Changes are current minus baseline. Counts refer to these simulated worlds only."
    yield ""
    yield "## Reproduction"
    yield ""
    yield f'Campaign digest `{data["sha256"]}`'
    yield ""
    yield f'Worker digest `{data["host"]["worker_sha256"]}`'
    yield ""
    yield "The campaign digest covers both plans and all trial outcomes. Host timings and worker metadata are excluded."


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--verify-worker", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    data = json.loads(args.source.read_bytes(), object_pairs_hook=unique)
    check(data,args.verify_worker,args.jobs)
    print("\n".join(report(data)))


if __name__ == "__main__":
    main()
