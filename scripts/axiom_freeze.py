"""Re-execute immutable Equilibrium rows, comparing all shared economic columns."""
import argparse
import csv
import hashlib
import io
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASE = '318672bf96ecd197d426890b8bb923878ff72679'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bench', type=Path, required=True)
    parser.add_argument('--quick', action='store_true', help='Only run the thin-market checks')
    args = parser.parse_args()
    binary = args.bench.resolve(strict=True)
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    failed = False
    for file in ('runs', 'population'):
        raw = subprocess.check_output(['git', 'show', f'{BASE}:docs/equilibrium/{file}.csv'], cwd=ROOT, timeout=30)
        for row in csv.DictReader(io.StringIO(raw.decode('utf-8'))):
            if args.quick and int(row['traders']) > 48:
                continue
            params = [row[k] for k in ('scenario', 'seed', 'traders', 'steps')]
            record = dict(baseline=BASE, binary_sha256=digest, parameters=params, status='failed')
            try:
                proc = subprocess.run([str(binary), '--economy', *params], capture_output=True,
                                      text=True, encoding='utf-8', errors='replace', timeout=240, check=True)
                actual, = csv.DictReader(io.StringIO(proc.stdout))
                diff = [k for k in row if k not in ('elapsed_ms', 'flags') and actual[k] != row[k]]
                record.update(result=actual, diff=diff, status='mismatch' if diff else 'matched')
            except (KeyError, ValueError, subprocess.SubprocessError, OSError) as exc:
                record['error'] = str(exc)
            failed |= record['status'] != 'matched'
            print(json.dumps(record, sort_keys=True), flush=True)
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
