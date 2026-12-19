"""Operator diagnostics on the publication clock. Never set quotes or marks."""
from bisect import bisect_left, bisect_right
from .stats import correlation, describe, ratio


def references(row, shares, multiple):
    if not shares:
        return {}
    result = {'book':row['equity']/shares}
    if not row['failed']:
        result.update(earnings=multiple*row['profit']/shares, payout=multiple*row['dividends']/shares)
    return {k:v for k,v in result.items() if v>0}


def discovery(market, shares, releases, multiple=12, window=10):
    """Releases are triples of publication step, condition code and statement."""
    dates = [x[0] for x in releases]
    times = [x[0] for x in market.fills]
    horizon = market.samples[-1]['step']
    pairs, paths, reactions = [], [], []
    for s in market.samples:
        t = s['step']
        index = bisect_right(dates,t)-1
        refs = dict(anchor=market.anchor)
        if index>=0:
            row = releases[index][2]
            refs.update(references(row,shares,multiple))
            if s['mark']:
                pairs.append((row['profit'],s['mark']*shares))
        paths.append(dict(step=t, **{k:s['mark']/v-1 for k,v in refs.items() if s['mark']}))
    for published,cause,row in releases:
        if published-window<1 or published+window-1>horizon:
            continue
        left = bisect_left(times,published-window)
        mid = bisect_left(times,published)
        right = bisect_left(times,published+window)
        change = None
        if mid>left and right>mid:
            change = market.fills[mid][3]/market.fills[mid-1][3]-1
        def window_sd(start, end):
            return describe(market.fills[i][3]/market.fills[i-1][3]-1
                            for i in range(start+1,end))['sd']
        reactions.append(dict(step=published,shock=cause!=0,failed=row['failed'],before=mid-left,
                              after=right-mid,change=change, pre_sd=window_sd(left,mid),
                              post_sd=window_sd(mid,right)))
    gaps = {}
    for k in ('anchor','book','earnings','payout'):
        seq = [p.get(k) for p in paths]
        steps = [abs(b)-abs(a) for a,b in zip(seq,seq[1:]) if a is not None and b is not None]
        persistence = longest = 0
        for x in seq:
            persistence = persistence+1 if x is not None and abs(x)>=.5 else 0
            longest = max(longest,persistence)
        gaps[k] = dict(gap=describe(seq),converging=sum(x<0 for x in steps),
                       diverging=sum(x>0 for x in steps),comparisons=len(steps),persistent=longest)
    groups = {}
    for name, condition in [('shock',True),('ordinary',False)]:
        r = [v for v in reactions if v['shock']==condition]
        groups[name] = dict(windows=len(r), response=describe(v['change'] for v in r),
                            before=sum(v['before'] for v in r),after=sum(v['after'] for v in r),
                            volatility_change=describe(v['post_sd']-v['pre_sd']
                                if v['post_sd'] is not None and v['pre_sd'] is not None else None
                                for v in r))
    # Ex-post screen for recovery after the first 50% distance from the anchor.
    extreme = next((s['step'] for s in paths if abs(s.get('anchor',0))>=.5),None)
    recovered = next((s['step'] for s in paths if extreme and s['step']>extreme
                      and abs(s.get('anchor',1))<=.10),None)
    failures = [t for t,_,r in releases if r['failed'] and t<=horizon]
    worst = max(market.fills,key=lambda f:abs(f[3]/market.anchor-1),default=None)
    return dict(references=gaps,publication=groups,
                profit_cap=correlation([p[0] for p in pairs],[p[1] for p in pairs]),
                extreme_step=extreme, recovery_step=recovered, failure_release=min(failures,default=None),
                worst_step=worst[0] if worst else None, worst_price=worst[3] if worst else None)
