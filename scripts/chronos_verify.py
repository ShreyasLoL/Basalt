"""Verify known Chronos 1 checkpoints and cut a run inside active work."""
import argparse
import hashlib
import json
from pathlib import Path

if __package__:
    from .chronos_race import ROOT, invoke
else:
    from chronos_race import ROOT, invoke


CASES = {
    'race': ('6d1045cf92083f290b29a6c50a4d39e104675ade1bf92a8731eb1c510863e504', '120'),
    'halt': ('c82933d9d0e8c5fc029c5353d968be381f3926c7a6020ca97fb538e3e9e4d403', '120'),
    'operating': ('47e72be289eea9b9b0e2d434b57f2e81e453cc8f1de456239df4fa0ddf392474', '129000060001'),
    'supply': ('0586a393ac18ac6011c1dc5429c495bde88cbdf6739d4d0c29c352776b0cf17f', '65000000001'),
}


def verify(worker, name):
    expected, cut = CASES[name]
    request = json.loads((ROOT / 'experiments/chronos' / (name + '.json')).read_bytes())
    data = invoke(worker, request)
    if data['checkpoint']['sha256'] != expected:
        raise RuntimeError(f'{name} diverged from Chronos 1 reference')
    first = invoke(worker, dict(request, until_ns=cut, trace_limit=0))
    restored = invoke(worker, {'schema': 1, 'until_ns': request['until_ns'], 'resume': first['checkpoint']})
    for key in ('checkpoint', 'summary', 'observed'):
        if restored[key] != data[key]:
            raise RuntimeError(f'{name} replay mismatch in {key}')
    return {'case': name, 'events': data['checkpoint']['events'], 'prefix': first['checkpoint']['events'],
            'checkpoint': expected, 'summary': data['summary'], 'observed': data['observed']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('workers', type=Path, nargs='+')
    args = parser.parse_args()
    reference = None
    for path in args.workers:
        worker = path.resolve(strict=True)
        results = [verify(worker, case) for case in CASES]
        if reference is not None and results != reference:
            raise RuntimeError('worker outputs differ')
        reference = results
        print(json.dumps({'schema': 1, 'binary': hashlib.sha256(worker.read_bytes()).hexdigest(),
                          'results': results}, sort_keys=True))


if __name__ == '__main__':
    main()
