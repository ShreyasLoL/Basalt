"""Round-trip a native plan, a verified checkpoint and a rejected archive."""
from contextlib import closing
from copy import deepcopy
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts.nexus_archive import extract, create, reconcile
from scripts.nexus_audit import audit


def test_archive(worker, root):
    race = extract(worker, ROOT / "experiments/chronos/race.json")
    checkpoint = root / "race.json"
    checkpoint.write_text(json.dumps(race["checkpoint"]))
    resumed = extract(worker, checkpoint)
    if resumed["inspection"] != race["inspection"] or resumed["checkpoint"] != race["checkpoint"]:
        raise AssertionError("Recovery altered receipt history")
    raw = json.dumps(race["checkpoint"])
    escaped = raw.replace('"sha256"', r'"sha\u003256"')
    wrapped = json.dumps({"schema":1,"resume":race["checkpoint"],"until_ns":"1000","max_events":0})
    for text in (escaped, "\ufeff"+escaped, wrapped.replace('"resume"',r'"res\u0075me"')):
        checkpoint.write_bytes(text.encode("utf-8"))
        if extract(worker,checkpoint)["checkpoint"] != race["checkpoint"]:
            raise AssertionError("Escaped key changed the archived checkpoint")
    checkpoint.write_text('{"sha256":"duplicate",'+escaped[1:])
    try:
        extract(worker,checkpoint)
        raise AssertionError("Archive dispatch silently dropped a duplicate checkpoint key")
    except subprocess.CalledProcessError as error:
        if b"duplicate key" not in error.stderr:
            raise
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
    if audit(worker,output)["fills"] != 1:
        raise AssertionError("Missing replayed fill")
    # An ownership swap leaves prices, volumes and foreign keys intact.
    with closing(sqlite3.connect(output)) as db:
        db.execute("UPDATE orders SET owner=25 WHERE id='102'")
        db.commit()
        reconcile(db,race["summary"])
    try:
        audit(worker,output)
        raise AssertionError("Accepted incorrect owner")
    except ValueError as error:
        if "Replay mismatch in orders" not in str(error):
            raise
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


def test_split_fill(worker,root):
    plan = json.loads((ROOT/"experiments/chronos/race.json").read_bytes())
    plan["config"]["commands"] = [
        {"actor":1,"send_ns":"1","action":"sell","price":48,"quantity":1,"order":501},
        {"actor":13,"send_ns":"2","action":"sell","price":50,"quantity":3,"order":502},
        {"actor":25,"send_ns":"100","action":"buy","price":52,"quantity":3,"order":503},
    ]
    manifest = root/"sweep.json"
    manifest.write_text(json.dumps(plan))
    result = extract(worker,manifest)
    path = root/"sweep.db"
    create(path,result)
    with closing(sqlite3.connect(path.as_uri()+"?mode=ro",uri=True)) as db:
        prices = db.execute("SELECT price,quantity,notional FROM settlements ORDER BY id").fetchall()
        if prices != [(48,1,48),(50,2,100)]:
            raise AssertionError("Multi-level pricing mismatch")
        totals = db.execute("SELECT count(DISTINCT revision),sum(units),sum(gross_cash) FROM postings").fetchone()
        if totals != (1,0,0):
            raise AssertionError("Split fill does not conserve assets and currency")
        buyer = db.execute("SELECT fills,units,net_cash FROM participant_flows WHERE actor=25").fetchone()
        if buyer != (2,3,-148):
            raise AssertionError("Split fill debited incorrect amount")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        test_archive(Path(sys.argv[1]), Path(temp).resolve())
        test_split_fill(Path(sys.argv[1]), Path(temp).resolve())
