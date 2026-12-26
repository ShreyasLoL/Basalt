"""Replay a stored Chronos checkpoint and compare every archived order and fill."""
import argparse
from contextlib import closing
import json
from pathlib import Path
import sqlite3

if __package__:
    from .nexus_archive import native_archive, reconcile
    from .nexus_campaign import unique
else:
    from nexus_archive import native_archive, reconcile
    from nexus_campaign import unique


def compare_rows(db, table, expected):
    remaining = {row["id"]:row for row in expected}
    for row in db.execute(f"SELECT * FROM {table}"):
        original = remaining.pop(row["id"],None)
        values = dict(row)
        if table == "executions":
            values["time_ns"] = str(values["time_ns"])
        if original != values:
            raise ValueError(f"Replay mismatch in {table} for ID {row['id']}")
    if remaining:
        raise ValueError(f"Missing {table} rows")


def audit(worker,path):
    with closing(sqlite3.connect(path.resolve(strict=True).as_uri()+"?mode=ro",uri=True)) as db:
        db.execute("PRAGMA trusted_schema=OFF")
        db.execute("PRAGMA query_only=ON")
        db.execute("BEGIN")
        if db.execute("PRAGMA user_version").fetchone() != (1,):
            raise ValueError("Unsupported archive format")
        tables = {name for name, in db.execute("SELECT name FROM sqlite_master WHERE type='table'")}
        if not {"run","orders","executions"} <= tables:
            raise ValueError("Missing archive tables")
        runs = db.execute("SELECT digest,checkpoint,summary FROM run LIMIT 2").fetchall()
        if len(runs) != 1:
            raise ValueError("Expected exactly one checkpoint")
        digest,checkpoint,summary = runs[0]
        payload = checkpoint.encode()
        if len(payload) > 2*1024*1024:
            raise ValueError("Checkpoint exceeds 2 MiB")
        native = native_archive(worker,payload)
        if (native["checkpoint"]["sha256"] != digest
                or native["checkpoint"] != json.loads(payload,object_pairs_hook=unique)
                or native["summary"] != json.loads(summary,object_pairs_hook=unique)):
            raise ValueError("Replay disagrees with run metadata")
        reconcile(db,native["summary"])
        db.row_factory = sqlite3.Row
        for name in ("orders","executions"):
            compare_rows(db,name,native["inspection"][name])
        return {"checkpoint":digest, "orders":native["summary"]["accepted"],"fills":native["summary"]["trades"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("worker",type=Path)
    parser.add_argument("archive",type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.worker,args.archive)))


if __name__ == "__main__":
    main()
