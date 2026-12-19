"""Expand bounded version-one experiment plans into native Genesis inputs."""
import itertools
import json
import re
import subprocess
from copy import deepcopy
from functools import lru_cache

TRIAL = dict(bonus_bps=0, rotate=False, firm=0, start=0, periods=0, capacity_bps=10000,
             demand_bps=10000, overhead_bps=10000, pause_step=0, pause_steps=0)
BOUNDS = dict(traders=(12, 9987), steps=(1, 1000000), sample=(1, 100000), restart=(0, 999999),
              period_steps=(30,3600),
              bonus_bps=(0, 10000), firm=(0, 12), start=(0, 10000), periods=(0, 10000),
              capacity_bps=(0, 20000), demand_bps=(0, 20000), overhead_bps=(0, 40000),
              pause_step=(0, 100000), pause_steps=(0, 100000), household=(0, 1740000),
              maker_weight=(0, 100), rich_weight=(1, 10000), shares_weight=(1, 10000),
              fees=(0, 1000), payout=(0, 10000), risk=(0, 10000), horizon=(1, 5),
              cadence=(1, 3600), maker_cadence=(1, 3600), delay=(0, 30), reference=(3, 1000))
BOOL = {'quiet', 'rotate', 'reports', 'sync'}
DEFAULTS = dict(scenario='equilibrium', traders=96, steps=300, sample=30, restart=0)
SLUG = re.compile(r'[a-z][a-z0-9_-]{0,39}')
MAX_RUNS = 512


def unique(items):
    d = dict(items)
    if len(d) != len(items):
        raise ValueError('duplicate field')
    return d


def decode(data):
    def reject(_):
        raise ValueError('integer values required')
    return json.loads(data, object_pairs_hook=unique, parse_constant=reject, parse_float=reject)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def integer(x, lo, hi):
    return type(x) is int and lo <= x <= hi


def validate(c, custom=None):
    for key, value in c.items():
        if key in BOUNDS:
            require(integer(value, *BOUNDS[key]), 'outside supported range: ' + key)
        elif key in BOOL:
            require(type(value) is bool, 'boolean required: ' + key)
        elif key == 'styles':
            require(isinstance(value, list) and 1 <= len(value) <= 32 and
                    all(integer(v, 0, 7) for v in value), 'invalid strategy mix')
        elif key == 'scenario':
            require(value in ('steady', 'equilibrium'), 'unknown scenario')
        else:
            raise ValueError('unknown setting: ' + key)
    require(c['restart'] < c['steps'], 'restart must precede end')
    require(c['traders'] < 9987 or not c.get('fees'), 'no space for fee recipient')
    if custom is None:
        periods = c.get('period_steps',30)
        positions = (c['traders'] + 13 + bool(c.get('fees'))) * 12
        if c.get('maker_weight',1)==0 and 'styles' in c:
            styles = c['styles']
            require(any(styles[(i//12+i%12)%len(styles)] != 2 for i in range(c['traders'])),
                    'no eligible trader cash recipient')
    else:
        periods = custom.get('economy',{}).get('period_steps') if type(custom.get('economy')) is dict else None
        require(integer(periods,1,3600) and type(custom.get('allocations')) is list and
                type(custom.get('additional_instruments')) is list, 'expected full operating Genesis')
        positions = len(custom['allocations'])*(1+len(custom['additional_instruments']))
    require(positions and c['steps']//periods <= min(10000,20000000//positions),
            'operating history budget exceeded')
    require(c['steps'] * c['traders'] <= 30000000, 'work budget exceeded')
    require((1 + (c['steps'] - 1) // c['sample']) * c['traders'] <= 800000, 'sample budget exceeded')
    require(not ('cadence' in c and 'maker_cadence' in c), 'overlapping cadence settings')
    x = TRIAL | {k: v for k, v in c.items() if k in TRIAL}
    active = any(x[k] != 10000 for k in ('capacity_bps', 'demand_bps', 'overhead_bps'))
    require(bool(x['periods']) == active == bool(x['start']) and (active or not x['firm']),
            'condition needs both a change and a period window')
    require(bool(x['pause_step']) == bool(x['pause_steps']), 'incomplete maker withdrawal')
    require(x['pause_step'] <= c['steps'] and x['start'] * c.get('period_steps',30) <= c['steps'],
            'window never starts')
    if c.get('quiet'):
        require(not any(k in c for k in ('styles', 'cadence', 'sync', 'maker_cadence', 'fees',
                'pause_step', 'pause_steps', 'reports', 'risk', 'delay', 'horizon', 'reference')),
                'trading parameters cannot be studied with trading disabled')


def expand(plan):
    require(type(plan) is dict and plan.keys() <= {'schema','seeds','base','cases','sweep','genesis'} and
            integer(plan.get('schema'), 1, 1), 'unknown plan schema or field')
    seeds, cases, sweep = plan.get('seeds'), plan.get('cases'), plan.get('sweep', {})
    require(type(seeds) is list and 1 <= len(seeds) <= 128 and
            all(integer(s, 0, 2**64-1) for s in seeds) and len(set(seeds)) == len(seeds), 'invalid seeds')
    require(type(cases) is list and 1 <= len(cases) <= 128 and type(sweep) is dict and
            all(type(v) is list and 1 <= len(v) <= 64 for v in sweep.values()), 'invalid cases or grid')
    count = len(seeds)*len(cases)
    for axis in sweep.values():
        count *= len(axis)
    require(count <= MAX_RUNS, 'too many runs')
    base = plan.get('base', {})
    require(type(base) is dict, 'invalid base')
    custom = plan.get('genesis')
    if 'genesis' in plan:
        require(type(custom) is dict and custom.get('version') in (7,8) and
                isinstance(custom.get('participants'), list), 'custom operating world required')
    jobs, seen = [], set()
    for case in cases:
        require(type(case) is dict and isinstance(case.get('name'), str) and
                SLUG.fullmatch(case['name']) and case['name'] not in seen, 'invalid or duplicate case')
        seen.add(case['name'])
        changes = {k: v for k, v in case.items() if k != 'name'}
        require(not sweep.keys() & (changes.keys() | base.keys()), 'ambiguous sweep axis')
        axes = sorted(sweep)
        combos = set()
        for index, values in enumerate(itertools.product(*(sweep[k] for k in axes))):
            settings = base | changes | dict(zip(axes, values))
            key = json.dumps(settings, sort_keys=True)
            require(key not in combos, 'duplicate grid point')
            combos.add(key)
            if custom is not None:
                require(settings.keys() <= {'steps','restart','sample'}, 'custom world conflicts with overrides')
                settings['traders'] = len(custom['participants'])
                settings['scenario'] = custom['scenario_name']
            c = DEFAULTS | settings
            validate(c, custom)
            for seed in seeds:
                jobs.append(dict(case=case['name'], point=index, seed=seed, config=c))
    return jobs


@lru_cache(maxsize=8)
def preset(exe, name, n):
    return decode(subprocess.check_output([exe, 'preset', name, str(n)], timeout=30))


def partition(total, weights):
    denominator = sum(weights)
    require(denominator > 0, 'no eligible allocation recipient')
    parts = [total*w//denominator for w in weights]
    residue = total - sum(parts)
    priority = sorted(range(len(parts)), key=lambda i: -(total * weights[i] % denominator))
    for i in priority[:residue]:
        parts[i] += 1
    return parts


def genesis(exe, job, custom=None):
    c = job['config']
    if custom is not None:
        return deepcopy(custom) | dict(seed=job['seed'])
    g = deepcopy(preset(exe, c['scenario'], c['traders']))
    g['seed'] = job['seed']
    e = g['economy']
    e['period_steps'] = c.get('period_steps',e['period_steps'])
    if TRIAL.keys() & c.keys():
        g.update(version=8, participant_model_version=12)
        e['trial'] = TRIAL | {k: c[k] for k in TRIAL if k in c}
    if 'payout' in c:
        for firm in e['firms']:
            firm[8] = c['payout']
    people = g['participants']
    for i, p in enumerate(people):
        if 'styles' in c:
            styles = c['styles']
            p[5] = styles[(i // 12 + i % 12) % len(styles)]
            p[1] = 6 if p[5] == 2 else 12 + i % 13
            p[2] = (i*7 + i//12) % p[1]
            p[12] = p[5] not in (0, 3, 5)
        for field, slot in (('risk',7),('horizon',8),('delay',10),('reports',12),('reference',3)):
            if field in c:
                p[slot] = c[field]
        p[1] = c.get('cadence', c.get('maker_cadence',p[1]) if p[5] == 2 else p[1])
        p[2] = 0 if c.get('sync') else p[2] % p[1]
        if c.get('quiet'):
            p[1:3] = [c['steps']+1, 0]
    if c.get('fees'):
        # Separate neutral fee sink within the investor pool.
        g['allocations'].append([20001,0,0])
        g.update(buyer_fee_bps=c['fees'], fee_recipient_participant_id=20001)
    allocations = {a[0]: a for a in g['allocations']}
    if {'household','rich_weight','maker_weight'} & c.keys():
        household = c.get('household',740000)
        allocations[e['household']][1] = household
        weights = [c.get('maker_weight',1) if p[5] == 2 else 1 for p in people]
        weights[0] *= c.get('rich_weight',1)
        for p, cash in zip(people, partition(1740000-household, weights)):
            allocations[p[0]][1] = cash
    if 'shares_weight' in c:
        weights = [c['shares_weight']] + [1]*(len(people)-1)
        for p, qty in zip(people, partition(g['issued_assets'], weights)):
            allocations[p[0]][2] = qty
        for m in g['additional_instruments']:
            m['allocations'] = [[p[0], qty] for p,qty in zip(people, partition(m['issued_assets'], weights))]
    return g
