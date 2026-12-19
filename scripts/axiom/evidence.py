"""Reduce verified snapshots to the reference tables used by the Axiom assessment."""
import argparse
import csv
import io
from pathlib import Path

from .archive import canonical, digest, read, regular
from .config import decode, expand, require

STUDIES = 'training validation holdout interaction supply liquidity ecology dominance extremes scale_before scale_after million capacity'.split()
FIELDS = ('failures consumption labour household inputs dividends writeoff mean_sales_hhi constrained lost_units '
          'orders units fills cancellations maker_arrivals maker_share maker_passive maker_pnl maker_wealth '
          'paired idle spread depth impact fill_probability max_deviation drawdown wealth_hhi top turnover '
          'fee_total unaffordable zero_free jumps crashes recoveries extreme_drought lag absolute_lag '
          'outside_three_sd book_gap profit_cap').split()


def table(rows):
    output = io.StringIO()
    writer = csv.DictWriter(output, fieldnames=list(rows[0]), lineterminator='\n')
    writer.writeheader()
    for row in rows:
        writer.writerow({k:format(v,'.8g') if type(v) is float else v for k,v in row.items()})
    return output.getvalue().encode()


def collect(root):
    medians, effects, provenance, scale = [], [], [], []
    for name in STUDIES:
        snapshot = read(root/f'verified-{name}.json',16*1024**2)
        key = 'scale' if name.startswith('scale_') else name
        plan = decode(regular(Path('experiments/axiom')/(key+'.json'),4*1024**2).read_bytes())
        jobs = expand(plan)
        runs = snapshot['runs']
        require(snapshot['kind']=='axiom' and snapshot['schema']==1 and
                snapshot['plan'].encode()==canonical(plan), 'plan drift in '+name)
        for r, job in zip(runs,jobs,strict=True):
            require((r['case'],r['point'],r['seed'],r['config']) ==
                    (job['case'],job['point'],str(job['seed']),job['config']), 'job drift')
            require(r['status']=='complete' or (name=='capacity' and r['status']=='failed'
                    and 'ORDER_CAPACITY' in r['error']), 'incomplete '+name)
            if name in ('million','scale_before','scale_after'):
                scale.append(dict(study=name,case=r['case'],traders=r['config']['traders'],
                    steps=r['config']['steps'],orders=r['metrics']['orders'],fills=r['metrics']['fills'],
                    **r['resources'],state=r['state']))
        sources = sorted({r['source']['revision']+('*' if r['source']['dirty'] else '')
                          for r in runs if r['status']=='complete'})
        states = [r.get('state') for r in runs]
        provenance.append(dict(study=name,planned=len(jobs),completed=sum(bool(v) for v in states),
            revisions=' '.join(sources),worker=snapshot['worker'],collection=snapshot['collection'],
            analysis=snapshot['analysis_sha256'],states=digest(canonical(states))))
        for g in snapshot['groups']:
            members = [r for r in runs if (r['case'],r['point'])==(g['case'],g['point'])]
            cfg = members[0]['config']
            ident = dict(study=name,case=g['case'],point=g['point'],scenario=cfg['scenario'],
                         traders=cfg['traders'],steps=cfg['steps'])
            medians.append(dict(**ident,planned=g['n'],complete=sum(r['status']=='complete' for r in members),
                **{k:g['metrics'].get(k,{}).get('median') for k in FIELDS}))
            if name in ('validation','holdout','dominance','interaction','supply'):
                for k in ('failures','consumption','paired','units','maker_share','max_deviation','drawdown'):
                    d = g['effects'].get(k)
                    if d and d['n']:
                        lo,hi = d['mean_ci95'] or (None,None)
                        effects.append(dict(**ident,metric=k,n=d['n'],missing=d['missing'],mean=d['mean'],
                            median=d['median'],low=lo,high=hi,minimum=d['min'],maximum=d['max']))
    return {'medians':table(medians),'effects':table(effects),'resources':table(scale),'studies':table(provenance)}


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports',type=Path)
    parser.add_argument('output',type=Path)
    args = parser.parse_args()
    files = collect(args.reports)
    args.output.mkdir(parents=True,exist_ok=False)
    for name,data in files.items():
        with (args.output/(name+'.csv')).open('xb') as f:
            f.write(data)
