"""Finite, unannualized research statistics. Missing values are explicit nulls."""
import math
import random
import statistics as st


def ratio(a, b):
    return a / b if b else None


def hhi(weights):
    values = list(weights)
    return ratio(sum(x*x for x in values), sum(values)**2)


def percentile(ordered, p):
    if not ordered:
        return None
    pos = (len(ordered)-1)*p
    i = int(pos)
    return ordered[i] + (pos-i)*(ordered[min(i+1,len(ordered)-1)] - ordered[i])


def describe(source):
    raw = list(source)
    data = sorted(x for x in raw if x is not None and math.isfinite(x))
    n = len(data)
    q = [percentile(data, p) for p in (0, .05, .25, .5, .75, .95, 1)]
    return dict(n=n, missing=len(raw)-n, min=q[0], p05=q[1], q1=q[2], median=q[3], q3=q[4],
                p95=q[5], max=q[6], iqr=q[4]-q[2] if n else None,
                mean=st.fmean(data) if n else None, variance=st.variance(data) if n>1 else None,
                sd=st.stdev(data) if n>1 else None)


def correlation(x, y):
    pairs = [(a,b) for a,b in zip(x,y,strict=True) if a is not None and b is not None
             and math.isfinite(a) and math.isfinite(b)]
    if len(pairs) < 3:
        return dict(n=len(pairs), pearson=None)
    a,b = zip(*pairs)
    ma, mb = st.fmean(a), st.fmean(b)
    cross = math.fsum((u-ma)*(v-mb) for u,v in pairs)
    scale = math.sqrt(math.fsum((u-ma)**2 for u in a)*math.fsum((v-mb)**2 for v in b))
    return dict(n=len(pairs), pearson=max(-1,min(1,cross/scale)) if scale else None)


def paired(control, candidate, draws=2000, seed=181):
    """One independent value per seed for a single scenario and metric."""
    keys = sorted(control.keys() | candidate.keys())
    changes = {k: candidate[k]-control[k] if control.get(k) is not None and
               candidate.get(k) is not None else None for k in keys}
    stats = describe(changes.values())
    data = [x for x in changes.values() if x is not None and math.isfinite(x)]
    ci = None
    # A single constant operating trajectory repeated under different labels
    # does not supply uncertainty information.
    if len(data) >= 5 and min(data) != max(data):
        rng = random.Random(seed)
        means = sorted(st.fmean(rng.choices(data,k=len(data))) for _ in range(draws))
        ci = [percentile(means,p) for p in (.025,.975)]
    return dict(**stats, differences=changes, mean_ci95=ci,
                standardized=ratio(stats['mean'],stats['sd']),
                positive_fraction=ratio(sum(x>0 for x in data),len(data)))


def serial(returns):
    data = list(returns)
    absolute = [abs(v) if v is not None and math.isfinite(v) else None for v in data]
    finite = [v for v in data if v is not None and math.isfinite(v)]
    summary = describe(finite)
    sigma = summary['sd']
    extreme = (sum(abs(r-summary['mean']) > 3*sigma for r in finite) / len(finite)) if sigma else None
    return dict(returns=summary, outside_three_sd=extreme, lag=correlation(data[:-1],data[1:]),
                absolute_lag=correlation(absolute[:-1],absolute[1:]))
