"""Shared definitions for the registered Axiom campaign."""
from pathlib import Path

from .archive import regular
from .config import decode, require

ROOT = Path(__file__).resolve().parents[2]
STUDIES = (
    'training', 'validation', 'holdout', 'interaction', 'supply', 'liquidity',
    'ecology', 'dominance', 'extremes', 'scale_before', 'scale_after', 'million', 'capacity',
)


def study_plan(name):
    require(name in STUDIES, 'unknown reference study')
    key = 'scale' if name in ('scale_before', 'scale_after') else name
    path = ROOT / 'experiments' / 'axiom' / f'{key}.json'
    return decode(regular(path, 4 * 1024**2).read_bytes())
