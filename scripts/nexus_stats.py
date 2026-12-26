"""Exact paired diagnostics for matched Chronos campaigns."""
from functools import lru_cache
from math import comb
from statistics import mean, median


def sign_p(positive, negative):
    n = positive+negative
    if n == 0:
        return None
    tail = sum(comb(n,i) for i in range(min(positive,negative)+1))
    return min(1, (2*tail)/(1 << n))


@lru_cache(maxsize=32)
def median_rank(n):
    # Largest lower order-statistic index with bilateral tail at most 1/20.
    total = 0
    for index in range(n//2+1):
        total += comb(n,index)
        if 40*total > 1 << n:
            return index-1
    raise ValueError("Invalid sample size")


def paired(values):
    ordered = sorted(values)
    n = len(ordered)
    if not 1 <= n <= 1024:
        raise ValueError("Expected 1 to 1024 pairs")
    up = sum(v > 0 for v in values)
    down = sum(v < 0 for v in values)
    index = median_rank(n)
    interval = None if index < 0 else [ordered[index],ordered[-1-index]]
    total = sum(values)
    omit = None if n == 1 else [(total-ordered[-1])/(n-1),(total-ordered[0])/(n-1)]
    return {"mean":mean(values),"median":median(values),"interval":interval,
            "up":up,"down":down,"ties":n-up-down,"sign":sign_p(up,down),"omit_one":omit}


def family(series):
    result = {key:paired(values) for key,values in series.items()}
    bound = 0
    for rank,idx in enumerate(sorted(result,key=lambda key:result[key]["sign"] or 1)):
        item = result[idx]
        p = item["sign"]
        if p is None:
            item["holm"] = None
        else:
            bound = max(bound,min(1,(len(result)-rank)*p))
            item["holm"] = bound
    return result
