"""Exercise the offline Chronos process and independently scheduled workers."""
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scripts.chronos_race import RACE, invoke, study


def main(worker):
    if study(worker, 4, 1) != study(worker, 4, 2):
        raise RuntimeError('worker scheduling affected results')
    manifest = json.loads(RACE.read_bytes())
    direct = invoke(worker, manifest)
    manifest['until_ns'] = '120'
    cut = invoke(worker, manifest)
    resumed = invoke(worker, {'schema': 1, 'until_ns': '1000', 'resume': cut['checkpoint']})
    if direct['checkpoint'] != resumed['checkpoint'] or resumed['trace']:
        raise RuntimeError('restored service queue or trace policy changed')
    overloaded = json.loads(RACE.read_bytes())
    overloaded['config']['service_limit'] = 1
    measured = invoke(worker, overloaded)['observed']
    if measured['rejection_reasons'] != {'SERVICE_FULL': 1}:
        raise RuntimeError('expected one lost race at the admission queue')
    for invalid in (b'{}', b'{"schema":1,"schema":1}', b' ' * (2 * 1024**2 + 1)):
        bad = subprocess.run([worker], input=invalid, capture_output=True, timeout=30)
        if bad.returncode != 2 or bad.stdout or not bad.stderr:
            raise RuntimeError('invalid request did not fail closed')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve(strict=True))
