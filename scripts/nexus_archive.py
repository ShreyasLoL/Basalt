"""Build a new read-only research index from a Chronos plan or checkpoint."""
import argparse
import json
import sqlite3
import subprocess
from contextlib import closing
from pathlib import Path

SCHEMA = """
CREATE TABLE run (digest TEXT PRIMARY KEY, checkpoint TEXT NOT NULL, summary TEXT NOT NULL);
CREATE TABLE orders (
  id TEXT PRIMARY KEY, owner INTEGER NOT NULL, market INTEGER NOT NULL,
  side TEXT NOT NULL CHECK(side IN ('buy','sell')), price INTEGER NOT NULL CHECK(price>0),
  quantity INTEGER NOT NULL CHECK(quantity>0), filled INTEGER NOT NULL CHECK(filled BETWEEN 0 AND quantity),
  fees INTEGER NOT NULL CHECK(fees>=0), revision INTEGER NOT NULL,
  status INTEGER NOT NULL, autonomous INTEGER NOT NULL
);
CREATE TABLE executions (
  id INTEGER PRIMARY KEY, market INTEGER NOT NULL,
  incoming TEXT NOT NULL REFERENCES orders(id),
  buyer_order TEXT NOT NULL REFERENCES orders(id), seller_order TEXT NOT NULL REFERENCES orders(id),
  price INTEGER NOT NULL CHECK(price>0), quantity INTEGER NOT NULL CHECK(quantity>0),
  time_ns INTEGER NOT NULL CHECK(time_ns>0), CHECK(incoming IN (buyer_order,seller_order))
);
CREATE INDEX actor_orders ON orders(owner,revision);
CREATE INDEX market_time ON executions(market,time_ns,id);
CREATE INDEX buys ON executions(buyer_order);
CREATE INDEX sells ON executions(seller_order);
CREATE VIEW tape AS SELECT t.*, b.owner buyer, s.owner seller
 FROM executions t JOIN orders b ON t.buyer_order=b.id JOIN orders s ON t.seller_order=s.id;
CREATE VIEW settlements AS
 SELECT t.*, incoming_order.revision,
        CASE WHEN t.incoming=t.buyer_order THEN 'buy' ELSE 'sell' END AS aggressor,
        t.price*t.quantity AS notional
 FROM tape t JOIN orders incoming_order ON incoming_order.id=t.incoming;
CREATE VIEW postings AS
 SELECT id,revision,time_ns,market,buyer AS actor,seller AS counterparty,
        buyer_order AS order_id,quantity AS units,-notional AS gross_cash
 FROM settlements
 UNION ALL
 SELECT id,revision,time_ns,market,seller,buyer,seller_order,-quantity,notional
 FROM settlements;
CREATE VIEW participant_flows AS
 WITH transactions AS (
   SELECT market,actor,count(*) AS fills,sum(units) AS units,sum(gross_cash) AS gross_cash
   FROM postings GROUP BY market,actor
 ), charges AS (
   SELECT market,owner,sum(fees) AS fees FROM orders GROUP BY market,owner
 )
 SELECT t.*,c.fees,t.gross_cash-c.fees AS net_cash
 FROM transactions t JOIN charges c ON t.market=c.market AND t.actor=c.owner;
PRAGMA user_version=1;
"""


def extract(worker, path):
    if path.stat().st_size > 2*1024*1024:
        raise ValueError("Chronos input exceeds 2 MiB")
    payload = path.read_bytes()
    return native_archive(worker,payload)


def native_archive(worker,payload):
    # Inspect decoded top-level keys to recognize escaped names. Forward the
    # original tokens so the native decoder still sees duplicate fields.
    document = json.loads(payload)
    if isinstance(document,dict) and "sha256" in document and "resume" not in document:
        payload = (b'{"schema":1,"max_events":0,"until_ns":"9223372036854775807","resume":'
                   + payload.removeprefix(b'\xef\xbb\xbf') + b'}')
    result = subprocess.run([worker.resolve(strict=True), "--archive"], input=payload,
                            check=True, capture_output=True, timeout=420)
    return json.loads(result.stdout)


def reconcile(db, summary):
    if db.execute("PRAGMA foreign_key_check").fetchone():
        raise ValueError("Missing linked order")
    for table, key in (("orders", "accepted"), ("executions", "trades")):
        if db.execute(f"SELECT count(*) FROM {table}").fetchone()[0] != summary[key]:
            raise ValueError(f"Unexpected {table} count")
    bad = db.execute("""
      SELECT t.id FROM executions t JOIN orders b ON t.buyer_order=b.id JOIN orders s ON t.seller_order=s.id
       WHERE b.market<>t.market OR s.market<>t.market OR b.side<>'buy' OR s.side<>'sell'
          OR t.price>b.price OR t.price<s.price
          OR (t.incoming=b.id AND (b.revision<=s.revision OR t.price<>s.price))
          OR (t.incoming=s.id AND (s.revision<=b.revision OR t.price<>b.price)) LIMIT 1
    """).fetchone()
    if bad:
        raise ValueError("Inconsistent settlement")
    if db.execute("""
      WITH sequence AS (
        SELECT e.id, e.time_ns, o.revision, lag(e.time_ns) OVER (ORDER BY e.id) AS prior_time,
               lag(o.revision) OVER (ORDER BY e.id) AS prior_revision
          FROM executions e JOIN orders o ON e.incoming=o.id)
      SELECT id FROM sequence WHERE id<=0 OR prior_time>time_ns OR prior_revision>revision LIMIT 1
    """).fetchone():
        raise ValueError("Noncausal execution sequence")
    missing = db.execute("""
      WITH legs AS (SELECT buyer_order AS oid,quantity FROM executions
                    UNION ALL SELECT seller_order,quantity FROM executions),
           totals AS (SELECT oid,sum(quantity) filled FROM legs GROUP BY oid)
      SELECT id FROM orders LEFT JOIN totals ON totals.oid=orders.id
        WHERE orders.filled <> coalesce(totals.filled,0) LIMIT 1
    """).fetchone()
    if missing:
        raise ValueError("Receipt fill mismatch")


def create(path, result):
    inspection = result["inspection"]
    if inspection["version"] != 1:
        raise ValueError("Unknown archive schema")
    cp = result["checkpoint"]
    # Do not open an existing database or publish any rows before verification.
    with closing(sqlite3.connect(":memory:")) as db:
        db.execute("PRAGMA foreign_keys=ON")
        db.executescript("BEGIN IMMEDIATE;\n" + SCHEMA)
        db.execute("INSERT INTO run VALUES (?,?,?)",
                   (cp["sha256"], json.dumps(cp), json.dumps(result["summary"])))
        db.executemany("""INSERT INTO orders VALUES
          (:id,:owner,:market,:side,:price,:quantity,:filled,:fees,:revision,:status,:autonomous)""",
                       inspection["orders"])
        db.executemany("""INSERT INTO executions VALUES
          (:id,:market,:incoming,:buyer_order,:seller_order,:price,:quantity,:time_ns)""",
                       inspection["executions"])
        reconcile(db, result["summary"])
        if db.execute("SELECT id FROM orders WHERE revision<=0 OR revision>? LIMIT 1",(cp["events"],)).fetchone():
            raise ValueError("Receipt outside checkpoint")
        if db.execute("SELECT id FROM executions WHERE time_ns>? LIMIT 1",(int(cp["time_ns"]),)).fetchone():
            raise ValueError("Execution beyond checkpoint")
        db.commit()
        payload = db.serialize()
        with path.open("xb") as stream:
            stream.write(payload)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("worker", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    if args.destination.exists():
        parser.error("Choose a new archive destination")
    result = extract(args.worker, args.source)
    create(args.destination, result)
    print(json.dumps({"checkpoint": result["checkpoint"]["sha256"], "summary": result["summary"]}))


if __name__ == "__main__":
    main()
