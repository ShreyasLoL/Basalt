"""Summarize a Nexus campaign or verify all trials against another build."""
import argparse
import csv
import re
import json
from pathlib import Path
from statistics import mean, median

if __package__:
    from .nexus_campaign import campaign, digest, unique, valid_plan
    from .nexus_stats import family
else:
    from nexus_campaign import campaign, digest, unique, valid_plan
    from nexus_stats import family


METRICS = ("trades","accepted","rejected","cancelled","decisions","skipped","overloaded")


def read_campaign(path):
    if path.stat().st_size > 64*1024*1024:
        raise ValueError("Campaign exceeds 64 MiB")
    return json.loads(path.read_bytes(), object_pairs_hook=unique)


def check(data, worker=None, jobs=2):
    result = data["result"]
    if digest(result) != data["sha256"]:
        raise ValueError("Campaign result checksum mismatch")
    rows = result["rows"]
    if (type(result["schema"]) is not int or result["schema"] != 1 or result["mode"] not in ("ties","all")
            or not isinstance(rows,list) or not 1 <= len(rows) <= 1024
            or not re.fullmatch("[0-9a-f]{64}",data["host"]["worker_sha256"])):
        raise ValueError("Unsupported result")
    if valid_plan(result["baseline"])["until_ns"] != valid_plan(result["current"])["until_ns"]:
        raise ValueError("Campaign horizon mismatch")
    first = rows[0]["seed"]
    if (any(type(r["seed"]) is not int for r in rows) or first < 0 or first+len(rows)>2**53
            or [r["seed"] for r in rows] != list(range(first,first+len(rows)))):
        raise ValueError("Incomplete or unordered seed series")
    for row in rows:
        for trial in (row["baseline"],row["current"]):
            if (not re.fullmatch("[0-9a-f]{64}",trial["digest"])
                    or type(trial["events"]) is not int or not 0 <= trial["events"] <= 2000000
                    or any(type(trial["summary"][k]) is not int or trial["summary"][k] < 0 for k in METRICS)):
                raise ValueError("Invalid trial measurements")
    if worker:
        rerun = campaign(worker,result["baseline"],result["current"],first,len(rows),result["mode"],jobs)
        if rerun["sha256"] != data["sha256"]:
            raise ValueError("Reproduced campaign differs")
    return result


def write_csv(result,path):
    """Emit numeric outcomes in paired seed order with both checkpoint identifiers."""
    header = ["seed","baseline_sha256","current_sha256"]
    for metric in METRICS:
        header.extend([metric+"_baseline",metric+"_current",metric+"_change"])
    with path.open("x",encoding="utf-8",newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(header)
        for pair in result["rows"]:
            a,b = pair["baseline"],pair["current"]
            row = [pair["seed"],a["digest"],b["digest"]]
            for metric in METRICS:
                left,right = a["summary"][metric],b["summary"][metric]
                row.extend([left,right,right-left])
            writer.writerow(row)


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
    for key in METRICS:
        a,b = ([r[arm]["summary"][key] for r in rows] for arm in ("baseline","current"))
        delta = [y-x for x,y in zip(a,b)]
        up,down = sum(x>0 for x in delta),sum(x<0 for x in delta)
        yield (f"| {key} | {sum(a)} | {sum(b)} | {mean(delta):+.3f} | {median(delta):+g} | "
               f"{up} | {down} | {len(rows)-up-down} |")
    yield ""
    yield "Changes are current minus baseline. Counts refer to these simulated worlds only."
    yield ""
    yield "## Paired uncertainty and sensitivity"
    yield ""
    yield "| Metric | 95% median interval | Sign p | Holm p | Mean omitting one pair |"
    yield "| --- | ---: | ---: | ---: | ---: |"
    effects = family({key:[r["current"]["summary"][key]-r["baseline"]["summary"][key]
                           for r in rows] for key in METRICS})
    def span(bounds):
        return "Insufficient pairs" if bounds is None else f"{bounds[0]:+.4g} to {bounds[1]:+.4g}"
    def pvalue(value):
        return "All tied" if value is None else f"{value:.4g}"
    for key,row in effects.items():
        yield (f'| {key} | {span(row["interval"])} | {pvalue(row["sign"])} | '
               f'{pvalue(row["holm"])} | {span(row["omit_one"])} |')
    yield ""
    yield ("Two-sided sign tests exclude ties and assume independent pairs. Holm adjustment covers all "
           "seven metrics. Order-statistic median intervals apply to each metric separately.")
    yield ""
    yield ("The last column gives the range of means across all ways of removing one pair. "
           "It measures sensitivity to individual seeds.")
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
    parser.add_argument("--csv",type=Path,help="Save one row per seed to a new CSV file")
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    data = read_campaign(args.source)
    result = check(data,args.verify_worker,args.jobs)
    if args.csv:
        write_csv(result,args.csv)
    print("\n".join(report(data)))


if __name__ == "__main__":
    main()
