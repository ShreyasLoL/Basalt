"""Compare live Chronos HTTP projections against an independent native worker."""
import argparse
from contextlib import contextmanager
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts.nexus_replay import request
from scripts.nexus_campaign import campaign, load
from scripts.nexus_pair import comparison
from scripts.chronos_verify import CASES


@contextmanager
def isolated_server(exe):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        port = sock.getsockname()[1]
    origin = f"http://127.0.0.1:{port}"
    with tempfile.TemporaryDirectory(prefix="nexus-desktop-") as directory:
        proc = subprocess.Popen([exe.resolve(strict=True), "--sandbox-volatile", "--sandbox-warmup", "0",
            "--port", str(port)], cwd=directory, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
            creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        try:
            for _ in range(150):
                if proc.poll() is not None:
                    raise RuntimeError(proc.stderr.read().decode())
                try:
                    with urllib.request.urlopen(origin+"/api/v1/sandbox/worlds",timeout=1):
                        break
                except OSError:
                    time.sleep(.05)
            else:
                raise RuntimeError("Local server startup timeout")
            yield origin
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=10)
            proc.stderr.close()


def run(origin, spec):
    req = urllib.request.Request(origin+"/api/v1/research/chronos/run",json.dumps(spec).encode(),
                                 {"Content-Type":"application/json","Origin":origin})
    with urllib.request.urlopen(req,timeout=30) as response:
        if response.headers["Cache-Control"] != "no-store":
            raise AssertionError("Unexpected cache policy")
        return json.load(response)


def check_accounts(result):
    inspection = result["inspection"]
    actors, ledger = inspection["actors"], inspection["ledger"]
    pools = [ledger[key] for key in ("investors","household","firms")]
    if any(sum(p[key] for p in pools) != ledger["issued"] for key in ("opening","held")):
        raise AssertionError("Currency supply mismatch")
    if sum(a["cash"] for a in actors) != ledger["investors"]["held"]:
        raise AssertionError("Actor cash mismatch")
    if sum(t["held"] for t in ledger["treasuries"]) != ledger["firms"]["held"]:
        raise AssertionError("Treasury mismatch")
    markets = {m["id"]:m for m in inspection["markets"]}
    if len(ledger["assets"]) != 12 or ledger["reservations"] != inspection["working"]:
        raise AssertionError("Unexpected ledger dimensions")
    for row in ledger["assets"]:
        held = sum(units for a in actors for market,_,units in a["positions"] if market == row["market"])
        locked = sum(a["reserved_assets"] for a in actors if a["market"] == row["market"])
        if held != row["issued"] or held != row["held"] or locked != row["reserved"]:
            raise AssertionError(f"Inventory mismatch for {row['market']}")
    actor = next(a for a in actors if a["id"] == 1)
    price = lambda market: markets[market]["last"] or markets[market]["reference"]
    wealth = actor["cash"] + sum(price(market)*n for market,_,n in actor["positions"])
    path = inspection["path"]
    if not 1 <= len(path) <= 162 or path[0]["revision"] != 0:
        raise AssertionError("Unexpected sampling range")
    end = path[-1]
    if (int(end["wealth"]) != wealth or end["known"] != actor["local"]["balance"]["cash"]
            or end["cash"] != actor["cash"] or end["reserved"] != actor["reserved_cash"]
            or end["revision"] != result["checkpoint"]["events"] or end["time"] != result["checkpoint"]["time_ns"]):
        raise AssertionError("Portfolio endpoint disagrees with trader account")


def verify(origin, worker, name, instrumented=False):
    spec = json.loads((ROOT/"experiments"/"chronos"/(name+".json")).read_bytes())
    if instrumented and name in ("operating","supply"):
        spec["config"]["population"] = 36
    spec["trace_limit"] = 0
    reference = request(worker,spec)
    if (not instrumented or name in ("race","halt")) and reference["checkpoint"]["sha256"] != CASES[name][0]:
        raise AssertionError(f"{name} departed from its recorded reference on both paths")
    result = run(origin,{**spec,"track_actor":1,"max_events":reference["checkpoint"]["events"]})
    for key in ("status","checkpoint","summary","observed"):
        if result[key] != reference[key]:
            raise AssertionError(f"{name} disagrees on {key}")
    check_accounts(result)
    if name == "operating":
        fill = result["inspection"]["fills"][0]
        if int(fill["buy"]) <= 2**53:
            raise AssertionError("Expected automatic order ID outside JS precision")
        query = {"by":"order","id":fill["buy"],"after":0}
        traced = run(origin,{**spec,"lookup":query})
        if traced["checkpoint"] != result["checkpoint"] or traced["trace"]:
            raise AssertionError("Order search changed checkpoint or trace policy")
        hits = traced["inspection"]["lookup"]["hits"]
        if not hits or hits[0]["phase"] != "send" or not any(h["phase"] == "settle" for h in hits):
            raise AssertionError("Incomplete automatic order history")
    print(name,result["checkpoint"]["events"],result["summary"]["trades"],result["checkpoint"]["sha256"])


def verify_comparison(origin,worker):
    inputs = ROOT/"experiments"/"chronos"
    study = campaign(worker,load(inputs/"race.json"),load(inputs/"halt.json"),6,2,"ties",2)
    pair = comparison(study,worker,7)
    for side, expected in (("baseline",1),("current",0)):
        cp = pair[side]["checkpoint"]
        replay = run(origin,{"schema":1,"config":cp["config"],"until_ns":pair[side]["until"],
                             "max_events":cp["events"],"trace_limit":256})
        if replay["checkpoint"] != cp or replay["summary"]["trades"] != expected:
            raise AssertionError("Desktop failed to reproduce offline seed")
        if replay["trace"][15]["outcome"] != ("" if expected else "TRADING_HALT"):
            raise AssertionError("Unexpected settlement outcome at revision 16")


def verify_lookup_pages(origin):
    commands = [{"actor":1,"send_ns":"1","order":1,"price":50,"quantity":1,"action":"sell"}]
    commands.extend({"actor":1,"send_ns":str(t),"order":1,"action":"cancel"} for t in range(2,65))
    plan = {"schema":1,"until_ns":"1000","config":{"version":1,"population":24,
            "autonomous":False,"commands":commands},"trace_limit":1024}
    result = run(origin,plan)
    trace = result["trace"]
    if len(trace) != result["checkpoint"]["events"]:
        raise AssertionError("Lookup fixture must fit a single reference window")
    expected = [(i,event["event"]) for i,event in enumerate(trace,1)
                if any(ref.get("order") == "1" for ref in
                       [event.get("instruction",{}),event.get("response",{}),*event.get("changes",[])])]
    if len(expected) <= 256:
        raise AssertionError("Need at least three pages of matches")
    seen = []
    while len(seen) < len(expected):
        query = {"by":"order","id":"1","after":seen[-1][0] if seen else 0}
        page = run(origin,{**plan,"trace_limit":0,"lookup":query})
        rows = page["inspection"]["lookup"]
        if (page["checkpoint"] != result["checkpoint"] or rows["count"] != len(expected)-len(seen)
                or len(rows["hits"]) != min(128,rows["count"])):
            raise AssertionError("Inconsistent search cursor or result count")
        seen.extend((row["revision"],row["event"]) for row in rows["hits"])
    if seen != expected:
        raise AssertionError("Missing, duplicate or misplaced order matches")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("server",type=Path)
    parser.add_argument("worker",type=Path)
    parser.add_argument("--instrumented",action="store_true",help="Use 36 traders under sanitizer overhead")
    args = parser.parse_args()
    with isolated_server(args.server) as origin:
        for name in ("race","halt","operating","supply"):
            verify(origin,args.worker.resolve(strict=True),name,args.instrumented)
        verify_comparison(origin,args.worker.resolve(strict=True))
        verify_lookup_pages(origin)


if __name__ == "__main__":
    main()
