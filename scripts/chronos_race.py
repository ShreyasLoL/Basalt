"""Controlled Chronos liquidity races. No network access or persistent worker."""
import argparse
import concurrent.futures
import copy
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
RACE = ROOT / 'experiments/chronos/race.json'


def invoke(worker, request):
    result = subprocess.run([worker], input=json.dumps(request).encode(), capture_output=True,
                            timeout=60, check=True)
    data = json.loads(result.stdout)
    if data['schema'] != 1 or data['status'] != 'horizon':
        raise ValueError('incomplete simulation')
    return data


def run_case(worker, manifest, seed, faster):
    spec = copy.deepcopy(manifest)
    config = spec['config']
    config['tie_seed'] = seed
    if faster:
        config['profiles'] = [{'actor': faster, 'paths': {'order': '9'}}]
    data = invoke(worker, spec)
    settlements = [e for e in data['trace'] if e['phase'] == 'settle' and e['entity'] in (13, 25)]
    first, second = settlements
    if (first['trades'], second['trades'], data['summary']['trades']) != (1, 0, 1):
        raise ValueError('expected exactly one execution by the first buyer')
    if faster and first['entity'] != faster:
        raise ValueError('earlier arrival lost priority')
    if int(first['slot']['arrival_ns']) != (109 if faster else 110):
        raise ValueError('unexpected transmission duration')
    wait = int(second['slot']['start_ns']) - int(second['slot']['arrival_ns'])
    return seed, faster, first['entity'], wait, data['checkpoint']['sha256']


def study(worker, seeds, jobs):
    manifest = json.loads(RACE.read_bytes())
    cases = [(seed, faster) for seed in range(seeds) for faster in (0, 13, 25)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        rows = list(pool.map(lambda args: run_case(worker, manifest, *args), cases))
    report = {}
    for treatment in (0, 13, 25):
        selected = [row for row in rows if row[1] == treatment]
        report[str(treatment)] = {
            'wins_13': sum(row[2] == 13 for row in selected),
            'wins_25': sum(row[2] == 25 for row in selected),
            'second_wait_ns': sorted({row[3] for row in selected}),
        }
    return {'schema': 1, 'manifest_sha256': hashlib.sha256(RACE.read_bytes()).hexdigest(),
            'runs': len(rows), 'results': report,
            'rows_sha256': hashlib.sha256(json.dumps(rows, separators=(',', ':')).encode()).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('worker', type=Path)
    parser.add_argument('--seeds', type=int, default=128)
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if not 1 <= args.seeds <= 4096 or not 1 <= args.jobs <= 8:
        parser.error('expected 1..4096 seeds and 1..8 workers')
    print(json.dumps(study(args.worker.resolve(strict=True), args.seeds, args.jobs), sort_keys=True))


if __name__ == '__main__':
    main()
