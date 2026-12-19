"""Check regenerated collections against Axiom reference identities without relying on timing."""
import argparse
import csv
from pathlib import Path

from .archive import canonical, digest, directory, inspect, read
from .config import decode, expand, require

ROOT = Path(__file__).resolve().parents[2]


def check(root, name, reference):
    key = 'scale' if name in ('scale_before','scale_after') else name
    plan = decode((ROOT/'experiments/axiom'/f'{key}.json').read_bytes())
    collection = read(directory(root)/'collection.json')
    jobs = expand(plan)
    require(collection['schema']==1 and canonical(collection['plan'])==canonical(plan)
            and collection['jobs']==len(jobs)==int(reference['planned']), 'study mismatch')
    states = []
    for index,job in enumerate(jobs):
        attempt, status, number = inspect(root,collection,index,job)
        if status=='failed' and name=='capacity':
            reason = read(root/f'{index:04d}'/str(number-1)/'run.json')['error']
            require('ORDER_CAPACITY' in reason and '20108' in reason, 'different capacity failure')
            states.append(None)
            continue
        require(attempt is not None, f'job {index} is {status}')
        states.append(read(attempt/'run.json')['result']['state_sha256'])
    require(sum(bool(s) for s in states)==int(reference['completed']) and
            digest(canonical(states))==reference['states'], 'terminal state sequence changed')
    return collection['binary_sha256']==reference['worker']


def main():
    with (ROOT/'docs/axiom/reference/studies.csv').open(encoding='utf-8', newline='') as f:
        refs = {r['study']:r for r in csv.DictReader(f)}
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('collections',type=Path,help='parent containing study-named directories')
    p.add_argument('--study',choices=refs)
    args = p.parse_args()
    failed = False
    for name in ([args.study] if args.study else refs):
        try:
            same = check(args.collections/name,name,refs[name])
            print(name, 'matched', 'same binary' if same else 'different binary')
        except (OSError,KeyError,TypeError,ValueError,IndexError,RecursionError) as exc:
            print(name, 'failed', str(exc)[:200])
            failed = True
    return int(failed)


if __name__=='__main__':
    raise SystemExit(main())
