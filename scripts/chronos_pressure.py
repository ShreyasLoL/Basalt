"""Paired experiment on private report delay and autonomous decision backpressure."""
import argparse
import copy
import hashlib
import json
from pathlib import Path

if __package__:
    from .chronos_race import ROOT, invoke
else:
    from chronos_race import ROOT, invoke


def compare(worker, seeds):
    manifest = json.loads((ROOT / 'experiments/chronos/operating.json').read_bytes())
    rows = []
    for seed in range(seeds):
        baseline = copy.deepcopy(manifest)
        for domain in ('economy', 'tie', 'latency', 'strategy'):
            baseline['config'][domain + '_seed'] = seed
        for delay in ('70000', '15000000000'):
            request = copy.deepcopy(baseline)
            request['config']['defaults']['report'] = delay
            data = invoke(worker, request)
            result = data['summary']
            observed = data['observed']['report']
            if (result['periods'] != 8 or observed['min_ns'] != delay or observed['max_ns'] != delay):
                raise RuntimeError('experiment missed its horizon or treatment')
            rows.append(dict(seed=seed, report_ns=delay, digest=data['checkpoint']['sha256'],
                             reasons=data['observed']['rejection_reasons'],
                             **{key: result[key] for key in ('decisions', 'skipped', 'trades', 'rejected',
                                                            'cancelled', 'sent', 'pending')}))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('worker', type=Path)
    parser.add_argument('--seeds', type=int, default=8)
    args = parser.parse_args()
    if not 1 <= args.seeds <= 128:
        parser.error('expected 1..128 seeds')
    rows = compare(args.worker.resolve(strict=True), args.seeds)
    encoded = json.dumps(rows, sort_keys=True, separators=(',', ':')).encode()
    print(json.dumps(dict(schema=1, rows=rows, rows_sha256=hashlib.sha256(encoded).hexdigest()), sort_keys=True))


if __name__ == '__main__':
    main()
