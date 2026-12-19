"""Shared definitions for the registered Axiom campaign."""
import json
from pathlib import Path

from .archive import regular
from .config import decode, require

ROOT = Path(__file__).resolve().parents[2]
STUDIES = (
    'training', 'validation', 'holdout', 'interaction', 'supply', 'liquidity',
    'ecology', 'dominance', 'extremes', 'scale_before', 'scale_after', 'million', 'capacity',
)


def expected_failure(name, error):
    """Only the capacity probe has a registered failure at a specific step."""
    if name != 'capacity' or not isinstance(error, str):
        return False
    if error == 'ValueError ORDER_CAPACITY at step 20108':
        return True
    # Older workers included a tail of trace text before the final JSON record.
    lines = error.splitlines()
    if not lines:
        return False
    try:
        last = json.loads(lines[-1])
    except ValueError:
        return False
    return last == {'kind': 'failed', 'reason': 'ORDER_CAPACITY', 'step': 20108}


def study_plan(name):
    require(name in STUDIES, 'unknown reference study')
    key = 'scale' if name in ('scale_before', 'scale_after') else name
    path = ROOT / 'experiments' / 'axiom' / f'{key}.json'
    return decode(regular(path, 4 * 1024**2).read_bytes())
