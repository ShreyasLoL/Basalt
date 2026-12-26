"""Round-trip a native plan, a verified checkpoint and a rejected archive."""
from contextlib import closing
from copy import deepcopy
import json
from pathlib import Path
import sqlite3
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts.nexus_archive import extract, create, reconcile


def test_archive(worker, root):
    race = extract(worker, ROOT / "experiments/chronos/race.json")
    checkpoint = root / "race.json"
    checkpoint.write_text(json.dumps(race["checkpoint"]))
    resumed = extract(worker, checkpoint)
    if resumed["inspection"] != race["inspection"] or resumed["checkpoint"] != race["checkpoint"]:
        raise AssertionError("Recovery altered receipt history")
    output = root / "race.db"
    create(output, resumed)
    try:
        create(output, resumed)
        raise AssertionError("Overwrote existing archive")
    except FileExistsError:
        pass
    with closing(sqlite3.connect(output.as_uri()+"?mode=ro",uri=True)) as db:
        reconcile(db, race["summary"])
        if db.execute("SELECT seller,buyer,price,quantity FROM tape").fetchall() != [(1,13,50,1)]:
            raise AssertionError("Incorrect counterparties")
        if db.execute("SELECT revision,aggressor,notional FROM settlements").fetchall() != [(16,"buy",50)]:
            raise AssertionError("Settlement revision does not match the desktop")
        movements = db.execute("SELECT actor,units,net_cash FROM participant_flows ORDER BY actor").fetchall()
        if movements != [(1,-1,50),(13,1,-50)]:
            raise AssertionError("Incorrect settlement movements")
    damaged = root / "bad.db"
    for field, value in (("incoming","101"),("time_ns","9999")):
        incorrect = deepcopy(race)
        incorrect["inspection"]["executions"][0][field] = value
        try:
            create(damaged,incorrect)
            raise AssertionError("Accepted invalid settlement ordering")
        except ValueError:
            if damaged.exists():
                raise AssertionError("Published inconsistent trading history")
    incorrect = deepcopy(race)
    incorrect["inspection"]["orders"][1]["price"] = 55
    incorrect["inspection"]["executions"][0]["price"] = 55
    try:
        create(damaged,incorrect)
        raise AssertionError("Accepted taker price instead of resting price")
    except ValueError:
        if damaged.exists():
            raise AssertionError("Published an invalid resting price")
    race["inspection"]["executions"][0]["quantity"] += 1
    try:
        create(damaged, race)
        raise AssertionError("Accepted an inconsistent fill")
    except ValueError:
        if damaged.exists():
            raise AssertionError("Published an unverified archive")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        test_archive(Path(sys.argv[1]), Path(temp).resolve())
