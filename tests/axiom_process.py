"""Exercise the native worker and collection on disposable study directories."""
import json
import random
from copy import deepcopy
import subprocess
import sys
import tempfile
from pathlib import Path

worker = Path(sys.argv[1]).resolve(strict=True)
root = Path(__file__).resolve().parents[1]
plan = root/'experiments/axiom/check.json'


def run(folder, jobs=1, expected=0, config=plan):
    result = subprocess.run([sys.executable, '-B','-m','scripts.axiom.run',str(config),str(folder),
                             '--worker',str(worker),'--jobs',str(jobs)], cwd=root, capture_output=True,
                             text=True, timeout=240)
    assert result.returncode == expected, (result.stdout,result.stderr)


def read(p):
    return json.loads(p.read_bytes())


def trial_boundaries():
    # Exercise the native parser directly. Plan-level validation must not mask native bugs.
    world = json.loads(subprocess.check_output([worker, 'preset', 'equilibrium', '12'], timeout=20))
    world.update(version=8, participant_model_version=12)
    policy = dict(rotate=True, bonus_bps=10000, firm=1, start=1, periods=1,
                  capacity_bps=20000, demand_bps=20000, overhead_bps=40000,
                  pause_step=1, pause_steps=1)
    world['economy']['trial'] = policy

    def invoke(g, restart, code=0):
        proc = subprocess.run([worker,'run','35','7',str(restart)], input=json.dumps(g).encode(),
                              capture_output=True, timeout=30)
        assert proc.returncode == code, (proc.returncode,proc.stderr,g['economy']['trial'])
        if code:
            assert not proc.stdout
            return
        terminal = json.loads(proc.stdout.splitlines()[-1])
        assert terminal['kind']=='end'
        return terminal['state_sha256']

    for delta in (dict(rotate=1), dict(bonus_bps=-1), dict(bonus_bps=10001),
                  dict(start=0), dict(periods=10001), dict(firm=13), dict(capacity_bps=20001),
                  dict(demand_bps=2**32), dict(overhead_bps=40001), dict(pause_steps=0),
                  dict(pause_step=1000001), dict(disable_checks=True)):
        g = deepcopy(world)
        g['economy']['trial'].update(delta)
        invoke(g,0,2)
    invoke(world | dict(version=7,participant_model_version=11),0,2)
    invoke(world | dict(participant_model_version=11),0,2)
    # Deterministic boundary-biased policy variation across pre/post close restores.
    rng = random.Random(181)
    for restart in (1,29,30,31):
        g = deepcopy(world)
        g['seed'] = rng.getrandbits(64)
        g['economy']['trial'].update(firm=rng.randrange(13), capacity_bps=rng.choice([0,1,20000]),
                                     bonus_bps=rng.choice([0,5000,10000]))
        assert invoke(g,0) == invoke(g,restart)


trial_boundaries()
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    left, right = base/'serial', base/'parallel'
    run(left)
    run(right, 2)
    def result(d,i):
        return read(d/f'{i:04d}/0/run.json')['result']['state_sha256']
    hashes = [result(left,i) for i in range(8)]
    assert hashes == [result(right,i) for i in range(8)]
    assert hashes[:2] == hashes[2:4] == hashes[4:6]
    assert hashes[:2] != hashes[6:]
    # Simulate loss of the process after files are written but before the commit marker.
    marker = right/'0001/0/run.json'
    marker.rename(marker.with_suffix('.interrupted'))
    def snapshot(folder, expected):
        path = base/f'snapshot-{expected}.json'
        res = subprocess.run([sys.executable, '-B', '-m', 'scripts.axiom.analyze', str(folder),
                              str(path), '--select', '1'], cwd=root, capture_output=True, timeout=60)
        assert res.returncode == expected, res.stderr
        report = read(path)
        assert json.loads(report['plan']) == read(plan)
        assert report['runs'][1]['seed'] == '42'
        return report

    partial = snapshot(right, 3)
    assert partial['detail'] is None and partial['runs'][1]['status'] == 'interrupted'
    saved = (right/'0000/0/run.json').read_bytes()
    run(right)
    assert saved == (right/'0000/0/run.json').read_bytes()
    assert read(right/'0001/1/run.json')['result']['state_sha256'] == hashes[1]
    complete = snapshot(right, 0)
    assert complete['detail'] and complete['currency'] == read(right/'0001/1/genesis.json')['currency']
    marker = right/'0001/1/run.json'
    original = marker.read_bytes()
    for change in ('identity', 'job', 'digest', 'status'):
        item = read(marker)
        if change == 'identity':
            item['identity'] = '0' * 64
        if change == 'job':
            item['job']['config']['steps'] += 1
        if change == 'digest':
            item['worker']['genesis_sha256'] = '0' * 64
        if change == 'status':
            item['status'] = 'failed'
        marker.write_bytes(json.dumps(item,sort_keys=True,separators=(',',':')).encode())
        run(right, expected=2)
        marker.write_bytes(original)
    trace = left/'0000/0/trace.gz'
    trace.write_bytes(trace.read_bytes()[:-5])
    run(left,expected=2)
    assert not (left/'0000/1').exists()
    invalid = base/'invalid.json'
    invalid.write_text('{"schema":2}')
    run(base/'bad',expected=2,config=invalid)
    missing = right/'0000/0/genesis.json'
    missing.rename(missing.with_suffix('.missing'))
    run(right,expected=2)
    # Native admission must reject malformed custom Genesis and record a failed run.
    genesis = read(left/'0000/0/genesis.json')
    genesis['issued_cash'] += 1
    invalid.write_text(json.dumps(dict(schema=1,seeds=[42],cases=[dict(name='invalid')],genesis=genesis)))
    run(base/'reject',expected=3,config=invalid)
    assert read(base/'reject/0000/0/run.json')['status'] == 'failed'
    for raw in (b'{"version":7,"version":7}', b'['*200, b' '*4194305):
        test = subprocess.run([worker,'run','10','3','0'],input=raw, capture_output=True,timeout=10)
        assert test.returncode == 2
print("Axiom serial, parallel, observation, restart, resume and rejection checks passed.")
