"""Run paired operating scenarios. Diagnostics flag review cases, never gate the simulator."""
import argparse
import csv
import io
import subprocess
import sys
from pathlib import Path


def warnings(row):
    # Screening thresholds only. Missing observations are not numerical zeros.
    tests = [
        ("idle", float, lambda x: x >= 0.5, "stagnation"),
        ("paired", float, lambda x: x < 0.25, "one-sided"),
        # An absolute drop from a positive reference can never reach 100%
        # while prices remain positive. Also screen near-total losses.
        ("max_deviation", float, lambda x: x >= 0.9, "price-excursion"),
        ("top_share", float, lambda x: int(row["traders"]) > 0 and x > 5 / int(row["traders"]), "wealth-tail"),
        ("leader_side_share", float, lambda x: x > 0.5, "style-dominance"),
    ]
    flags = [name for field, parse, test, name in tests if row[field] and test(parse(row[field]))]
    if int(row["marked_samples"]) < 2:
        flags.append("insufficient-marks")
    elif int(row["last_mark"]) < int(row["steps"]) - 300:
        flags.append("stale-valuation-window")
    if row.get("failed_firms") and int(row["failed_firms"]):
        flags.append("corporate-failure")
    return "|".join(flags)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--bench", type=Path, required=True)
    parser.add_argument("--steps", type=int, default=3000)
    parser.add_argument("--traders", type=int, default=96)
    parser.add_argument("--seeds", type=int, nargs="+", default=[0, 42, 18446744073709551615])
    args = parser.parse_args()
    if args.traders < 1 or args.steps < 0:
        parser.error("--traders must be >= 1 and --steps must be >= 0")
    binary = str(args.bench.resolve(strict=True))
    writer = None
    for seed in args.seeds:
        for scenario in ("steady", "equilibrium"):
            result = subprocess.run([binary, "--economy", scenario, str(seed),
                                     str(args.traders), str(args.steps)],
                                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=240)
            if result.returncode:
                raise SystemExit(f"{scenario} {seed}: {result.stderr or result.returncode}")
            parsed = list(csv.DictReader(io.StringIO(result.stdout)))
            if len(parsed) != 1:
                raise SystemExit(f"{scenario} {seed}: expected exactly 1 CSV row, got {len(parsed)}")
            row = parsed[0]
            row["flags"] = warnings(row)
            if writer is None:
                writer = csv.DictWriter(sys.stdout, fieldnames=list(row), lineterminator="\n")
                writer.writeheader()
            writer.writerow(row)
            sys.stdout.flush()


if __name__ == "__main__":
    main()
