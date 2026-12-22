"""Verify a collection and export bounded, offline research reports."""
import argparse
from collections import defaultdict
import sys
from pathlib import Path

from .archive import canonical, digest, directory, inspect, publish, read, rows
from .config import expand, require
from .corporate import Accounts
from .portfolio import Portfolios
from .stats import correlation, describe, hhi, paired, ratio
from .tape import Tape
from .valuation import discovery


def sample_path(data, limit=240):
    if len(data) <= limit:
        return data
    return [data[i*(len(data)-1)//(limit-1)] for i in range(limit)]


def summarize(inspection, multiple, detail):
    attempt = inspection.completed
    m, g = inspection.marker, inspection.genesis
    accounts = Accounts(g)
    investors = Portfolios(g)
    tape = Tape(investors)
    series, releases = [], defaultdict(list)
    sales = []
    row = None
    for row in rows(attempt/'trace.gz'):
        kind = row['kind']
        if kind == 'start':
            require(row==m['worker'],'changed worker metadata')
        elif kind == 'end':
            require(row==m['result'],'changed terminal results')
        elif kind == 'close':
            close = accounts.close(row)
            values = close['firms']
            investors.close(values)
            concentration = hhi(r['sales'] for r in values)
            sales.append(concentration)
            for r in values:
                releases[investors.companies[r['id']]].append((
                    close['step']+g['economy']['publication_steps'],close['event'][0],r))
            series.append({k:close[k] for k in ('period','step','event','household','investors',
                'companies','claims','consumption','labour','dividends','inputs','relief')} |
                dict(failed=sum(r['failed'] for r in values),sales_hhi=concentration))
        elif kind == 'cycle':
            tape.cycle(row)
        elif kind == 'sample':
            tape.sample(row)
        else:
            raise ValueError('unknown record')
    require(row==m['result'], 'no terminal record')
    interval = m['worker']['sample']
    traders, styles = investors.summary(interval)
    market_data, views, valuations = [], {}, []
    for i,market in tape.markets.items():
        analysis = discovery(market,investors.instruments[i]['issued_assets'],releases[i],multiple)
        valuations.append(analysis)
        output = market.summary(interval)
        market_data.append(output)
        if detail:
            views[str(i)] = dict(symbol=investors.instruments[i].get('symbol',g['asset_symbol']),
                anchor=market.anchor, metrics=output, discovery=analysis, samples=sample_path(market.samples))
    marks = [v for v in investors.history if v['priced']==len(traders)]
    count = len(market_data)
    maker = next((r for r in styles if r['style']==2),None)
    def avg(field):
        return sum(x[field] for x in market_data)/count
    def extreme(data):
        return max((x for x in data if x is not None), default=None)
    durations = [p['drawdown'] for p in traders]
    valid_hhi = [x for x in sales if x is not None]
    s = dict(periods=len(series),failures=len(accounts.failures),
        household=series[-1]['household'] if series else None,
        consumption=accounts.totals['consumption'],labour=accounts.totals['labour'],
        dividends=accounts.totals['dividends'],inputs=accounts.totals['inputs'],
        writeoff=accounts.totals['relief'], final_sales_hhi=sales[-1] if sales else None,
        mean_sales_hhi=ratio(sum(valid_hhi),len(valid_hhi)),
        units=sum(x['units'] for x in market_data), fills=sum(x['fills'] for x in market_data),
        paired=avg('paired'),idle=avg('idle'),orders=len(tape.orders),
        cancellations=sum(x['cancellations'] for x in market_data),
        max_deviation=extreme(x['maximum_deviation'] for x in market_data),
        maker_share=maker['shares']['units'] if maker else None,
        maker_passive=maker['shares']['passive'] if maker else None,
        maker_arrivals=maker['shares']['submissions'] if maker else None,
        maker_wealth=maker['wealth_share'] if maker else None,
        drawdown=extreme(durations), priced_samples=len(marks), samples=len(investors.history),
        first_mark=marks[0]['step'] if marks else None,last_mark=marks[-1]['step'] if marks else None,
        wealth_hhi=investors.history[-1]['wealth_hhi'],top=investors.history[-1]['top'],
        anomalies=sum(r['locked']+r['crossed'] for r in market_data),
        unaffordable=sum(p['unaffordable'] for p in traders),
        fee_total=sum(p['fees'] for p in traders),
        extreme_drought=max(x['drought_samples'] for x in market_data),
        jumps=sum(x['jumps'] for x in market_data), crashes=sum(x['crashes'] for x in market_data))
    # Equal instrument weights. Record coverage for every conditional measure.
    def field(key, observations):
        dist = describe(observations)
        s[key] = dist['mean']
        s[key+'_markets'] = dist['n']
    for key in ('spread','depth','effective','realized','impact','resilience','imbalance'):
        field(key,(m[key]['mean'] for m in market_data))
    for key in ('slippage','outside_three_sd','fill_probability','partial_frequency'):
        field(key,(m[key] for m in market_data))
    for key in ('lag','absolute_lag'):
        field(key,(m[key]['pearson'] for m in market_data))
    for ref in ('anchor','book','earnings','payout'):
        field(ref+'_gap',(v['references'][ref]['gap']['mean'] for v in valuations))
    for event in ('ordinary','shock'):
        for measure in ('response','volatility_change'):
            field(event+'_'+measure,(v['publication'][event][measure]['mean'] for v in valuations))
    field('profit_cap',(v['profit_cap']['pearson'] for v in valuations))
    s.update(recoveries=sum(m['recoveries'] for m in market_data),
             stale=sum(m['stale'] for m in market_data),
             zero_free=sum(p['zero_free'] for p in traders),
             turnover=describe(p['turnover'] for p in traders)['median'],
             maker_pnl=maker['pnl']['median'] if maker else None,
             maker_executions=maker['shares']['sides'] if maker else None,
             constrained=sum(v['constrained'] for v in accounts.exposure.values()),
             lost_units=sum(v['lost_units'] for v in accounts.exposure.values()))
    result = m['result']
    resource = {k:result[k] for k in ('step_ms','observe_ms','restore_ms','checkpoint_bytes','image_bytes','peak_bytes')}
    resource.update(wall_ms=m['wall_ms'],compressed_bytes=m['compressed_bytes'],
                    steps_per_second=ratio(1000*result['step'],result['step_ms']))
    out = dict(metrics=s, resources=resource, state=result['state_sha256'],
               build=m['worker']['build'], genesis=m['worker']['genesis_sha256'],source=m['source'])
    if detail:
        issuers = []
        for company in g['companies']:
            i, name, sector, instrument, _ = company
            reports = releases[instrument]
            issuers.append(dict(id=i,name=name,sector=sector,instrument=instrument,
                exposure=accounts.exposure[i],financials=reports[-1][-1] if reports else None,
                timeline=sample_path([dict(step=t,**r) for t,_,r in reports],40)))
        pairs = []
        for i,x in tape.markets.items():
            for j,y in tape.markets.items():
                if j<=i or len(pairs)>=120:
                    continue
                def changes(market):
                    path = [v['mark'] for v in market.samples]
                    return [b/a-1 if a and b else None for a,b in zip(path,path[1:])]
                pairs.append(dict(x=i,y=j,**correlation(changes(x),changes(y))))
        out['detail'] = dict(companies=issuers, failures=accounts.failures, flows=sample_path(series),
            markets=views, cohorts=styles, wealth=sample_path(investors.history),
            investors=sample_path(traders,100), correlations=pairs)
    return out


def aggregate(results):
    groups = defaultdict(dict)
    for r in results:
        groups[r['case'],r['point']][r['seed']] = r.get('metrics',{})
    summaries = []
    metrics = sorted({k for r in results for k in r.get('metrics',{})})
    for (name,point),group in groups.items():
        control = groups.get(('control',point))
        summary = dict(case=name,point=point,n=len(group),metrics={},effects={})
        for field in metrics:
            y = {k:d.get(field) for k,d in group.items()}
            summary['metrics'][field] = describe(y.values())
            if control and name!='control':
                summary['effects'][field] = paired({k:d.get(field) for k,d in control.items()},y)
        summaries.append(summary)
    return summaries


def report(root, selected=0, multiple=12):
    folder = directory(root)
    coll = read(folder/'collection.json')
    require(coll['schema']==1 and 1<=multiple<=120, 'incompatible collection or valuation multiple')
    jobs = expand(coll['plan'])
    require(len(jobs)==coll['jobs'] and 0<=selected<len(jobs), 'invalid selection')
    output, detail = [], None
    for i,job in enumerate(jobs):
        run = dict(index=i,case=job['case'],point=job['point'],seed=str(job['seed']),config=job['config'])
        try:
            inspected = inspect(root,coll,i,job)
            run.update(status=inspected.status,attempt=inspected.number)
            if inspected.completed:
                info = summarize(inspected,multiple,i==selected)
                if i==selected:
                    detail = info.pop('detail')
                run.update(info)
            elif inspected.status=='failed':
                run['error'] = inspected.marker['error']
        except (OSError, KeyError, ValueError, TypeError, IndexError, ArithmeticError, EOFError, RecursionError) as exc:
            run.update(status='invalid',error=str(exc)[:200])
        output.append(run)
    module = Path(__file__).parent
    analysis = digest(canonical({p.name:digest(p.read_bytes()) for p in module.glob('*.py')}))
    return dict(schema=1,kind='axiom',analysis_sha256=analysis,python=sys.version.split()[0],collection=digest(canonical(coll)),worker=coll['binary_sha256'],
                plan=canonical(coll['plan']).decode(),currency=coll['plan'].get('genesis',{}).get('currency','BSC'),
                multiple=multiple,selected=selected,runs=output,groups=aggregate(output),detail=detail)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory',type=Path)
    p.add_argument('destination',type=Path)
    p.add_argument('--select',type=int,default=0)
    p.add_argument('--multiple',type=int,default=12)
    args = p.parse_args()
    try:
        data = report(args.directory,args.select,args.multiple)
        require(len(canonical(data))<=16*1024**2, 'report over 16 MiB, reduce the grid')
        publish(args.destination,data)
        for group in data['groups']:
            print(group['case'],group['point'],group['n'],'planned runs')
            for name in ('failures','consumption','paired','maker_share','drawdown'):
                if name in group['metrics']:
                    d = group['metrics'][name]
                    print(f"  {name} median {d['median']} (n={d['n']}, missing={d['missing']})")
        incomplete = [r for r in data['runs'] if r['status']!='complete']
        for item in incomplete:
            print(item['index'],item['status'],item.get('error',''),file=sys.stderr)
        return 3 if incomplete else 0
    except (OSError,ValueError,KeyError,TypeError,RecursionError) as e:
        print(f'Axiom: {e}',file=sys.stderr)
        return 2


if __name__=='__main__':
    sys.exit(main())
