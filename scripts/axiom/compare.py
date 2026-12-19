"""Compare one export with a locally licensed single-instrument transaction series."""
import argparse
import csv
import io
import re
from pathlib import Path
from .archive import read, regular, publish, digest
from .config import require
from .stats import serial


def prices(raw):
    lines = csv.reader(io.StringIO(raw.decode('utf-8-sig')), strict=True)
    require(next(lines, None) == ['sequence','price'], 'expected sequence,price header')
    previous = -1
    values = []
    for row in lines:
        require(len(row)==2 and len(values)<100000 and
                all(re.fullmatch('[0-9]{1,18}', v) for v in row), 'invalid row or row limit')
        seq, price = map(int,row)
        require(seq>previous and price>0, 'positive integer prices and increasing sequence required')
        previous = seq
        values.append(price)
    require(len(values) >= 2, 'at least two observations required')
    return values


def compare(report, raw, instrument, provenance):
    require(report['schema']==1 and report['kind']=='axiom' and report['detail'] and
            1 <= len(provenance.strip()) <= 512, 'expected complete detail and a source description')
    run = report['runs'][report['selected']]
    m = report['detail']['markets'][instrument]['metrics']
    data = prices(raw)
    measurements = serial(b/a-1 for a,b in zip(data,data[1:]))
    return dict(schema=1, kind='print_comparison', series_sha256=digest(raw), source=provenance,
                collection=report['collection'], state=run['state'], instrument=instrument,
                observed=measurements, simulated={k:m[k] for k in measurements})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('snapshot', type=Path)
    parser.add_argument('instrument')
    parser.add_argument('csv', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--source', required=True, help='origin, symbol, date range, units, rights and filters')
    a = parser.parse_args()
    try:
        raw = regular(a.csv, 8*1024**2).read_bytes()
        result = compare(read(a.snapshot,16*1024**2),raw,a.instrument,a.source)
        publish(a.destination,result)
    except (OSError, TypeError, ValueError, IndexError, KeyError, RecursionError, csv.Error) as e:
        parser.error(str(e))


if __name__ == '__main__':
    main()
