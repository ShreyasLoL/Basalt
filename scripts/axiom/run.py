"""Run or resume isolated Axiom collections. No network or workstation dependency."""
import argparse
import concurrent.futures
import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from .archive import canonical, digest, directory, file_hash, genesis_digest, identity, inspect, publish, read, regular, rows
from .config import decode, expand, genesis, require


def source():
    repo = Path(__file__).resolve().parents[2]
    def git(*args):
        return subprocess.check_output(['git', *args], cwd=repo, text=True).strip()
    return dict(revision=git('rev-parse','HEAD'), dirty=bool(git('status','--porcelain',
                '--untracked-files=no')), python=sys.version.split()[0])


def failure_reason(raw, stderr):
    if stderr:
        return stderr[:512].decode(errors='replace')
    raw.seek(max(0,raw.tell()-1024))
    lines = raw.read().splitlines()
    if lines:
        try:
            last = json.loads(lines[-1])
            if isinstance(last,dict) and last.get('kind')=='failed':
                return f"{last['reason']} at step {last['step']}"
        except (ValueError, KeyError):
            pass
    return 'worker terminated without a failure record'


def compress(raw, target):
    try:
        with target.open('xb') as dest:
            with gzip.GzipFile(filename='', mode='wb', compresslevel=2, fileobj=dest, mtime=0) as zipped:
                raw.seek(0)
                shutil.copyfileobj(raw, zipped)
            dest.flush()
            os.fsync(dest.fileno())
    except BaseException:
        try:
            target.unlink()
        except OSError:
            pass
        raise


def execute(exe, root, collection, index, job, timeout, retry, provenance):
    rid = identity(collection, index, job)
    prior = inspect(root, collection, index, job)
    if prior.completed:
        return 'verified'
    if prior.status == 'failed' and not retry:
        return 'failed'
    folder = root/f'{index:04d}'
    folder.mkdir(exist_ok=True)
    attempt = directory(folder)/str(prior.number)
    attempt.mkdir()
    c = job['config']
    start = time.monotonic()
    record = dict(schema=1, identity=rid, job=job, source=provenance, status='failed')
    try:
        require(shutil.disk_usage(root).free >= 1024**3, 'less than 1 GiB free')
        g = genesis(exe, job, collection['plan'].get('genesis'))
        publish(attempt/'genesis.json',g)
        cmd = [exe,'run',str(c['steps']),str(c['sample']),str(c['restart'])]
        with tempfile.TemporaryFile(dir=attempt) as raw:
            result = subprocess.run(cmd, input=canonical(g), stdout=raw, stderr=subprocess.PIPE,
                                    timeout=timeout, shell=False)
            record.update(exit_code=result.returncode, trace_bytes=raw.tell())
            if result.returncode:
                raise ValueError(failure_reason(raw, result.stderr))
            compress(raw,attempt/'trace.gz')
        it = rows(attempt/'trace.gz')
        first = next(it)
        require(first['kind']=='start' and first['schema']==1 and first['steps']==c['steps']
                and first['sample']==c['sample'] and first['genesis_sha256']==genesis_digest(g), 'worker protocol mismatch')
        previous, samples, closes, orders, final = 0, 0, 0, 0, None
        for row in it:
            require(final is None and previous <= row['step'] <= c['steps'], 'invalid trace ordering')
            previous = row['step']
            if row['kind'] == 'sample':
                samples += 1
                require(previous == min(samples*c['sample'], c['steps']), 'bad sample step')
            elif row['kind'] == 'cycle':
                orders += len(row['orders'])
            elif row['kind'] == 'close':
                closes += 1
                require(previous == closes*g['economy']['period_steps'], 'bad closing step')
            elif row['kind'] == 'end':
                final = row
            else:
                raise ValueError('unexpected record')
        require(final and previous == c['steps'] and orders == final['orders'] and
                samples == 1+(previous-1)//c['sample'] and closes == previous//g['economy']['period_steps'],
                'incomplete experiment trace')
        hashes = {f:file_hash(attempt/f) for f in ('trace.gz','genesis.json')}
        record.update(status='complete', hashes=hashes, worker=first, result=final,
                      compressed_bytes=(attempt/'trace.gz').stat().st_size)
    except (OSError, ValueError, KeyError, TypeError, StopIteration, subprocess.SubprocessError) as exc:
        record['error'] = f'{type(exc).__name__} {str(exc)[:512]}'
    record['wall_ms'] = round(1000*(time.monotonic()-start),3)
    publish(attempt/'run.json',record)
    return record['status']


def campaign(exe, plan, root, workers=1, timeout=180, retry=False):
    jobs = expand(plan)
    require(1 <= workers <= 4 and 1 <= timeout <= 900, 'worker or timeout limit')
    exe = exe.resolve(strict=True)
    collection = dict(schema=1, plan=plan, binary_sha256=file_hash(exe), jobs=len(jobs))
    provenance = source()
    require(not root.is_symlink(), 'refusing redirected collection root')
    if not root.exists():
        root.mkdir(parents=True)
    directory(root)
    manifest = root/'collection.json'
    if manifest.exists():
        require(canonical(read(manifest)) == canonical(collection), 'plan or executable changed')
    else:
        require(not any(root.iterdir()), 'choose a new collection directory')
        publish(manifest,collection)
    def run_index(i):
        state = execute(exe,root,collection,i,jobs[i],timeout,retry,provenance)
        print(f"{i:04d} {jobs[i]['case']} {jobs[i]['seed']} {state}",flush=True)
        return state
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        states = list(pool.map(run_index,range(len(jobs))))
    return 3 if 'failed' in states else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('plan',type=Path)
    parser.add_argument('directory',type=Path)
    parser.add_argument('--worker',required=True,type=Path)
    parser.add_argument('--jobs',type=int, default=1)
    parser.add_argument('--timeout',type=int, default=180)
    parser.add_argument('--retry',action='store_true')
    args = parser.parse_args()
    try:
        plan = decode(regular(args.plan,4*1024**2).read_bytes())
        return campaign(args.worker,plan,args.directory,args.jobs,args.timeout,args.retry)
    except (OSError, KeyError, TypeError, ValueError, RecursionError, EOFError, subprocess.SubprocessError) as exc:
        print(f'Axiom: {exc}',file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
