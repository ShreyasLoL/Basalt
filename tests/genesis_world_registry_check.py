"""Exercise additional checkpoint-backed worlds through real server restarts."""
import argparse
import hashlib
import json
import os
import pathlib
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--server", type=pathlib.Path,
                    default=pathlib.Path("build-genesis/basalt_server.exe" if os.name == "nt" else "build-genesis/basalt_server"))
exe = parser.parse_args().server.resolve(strict=True)
with tempfile.TemporaryDirectory(prefix="basalt-world-registry-") as directory:
    env = os.environ.copy()
    env["LOCALAPPDATA" if os.name == "nt" else "HOME"] = directory
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    root = f"http://127.0.0.1:{port}/api/v1/sandbox"

    def run(extra=()):
        process = subprocess.Popen([str(exe), "--port", str(port), "--sandbox-warmup", "0", *extra],
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        for _ in range(100):
            if process.poll() is not None:
                raise RuntimeError(process.stderr.read().decode())
            try:
                with urllib.request.urlopen(root + "/worlds", timeout=1) as response:
                    return process, json.load(response)
            except (OSError, urllib.error.URLError):
                time.sleep(.05)
        process.terminate()
        process.wait(timeout=10)
        raise RuntimeError("startup timeout")

    def post(path, body, instance):
        request = urllib.request.Request(root + path, json.dumps(body).encode(),
            {"Content-Type": "application/json", "X-Basalt-Instance": instance}, method="POST")
        with urllib.request.urlopen(request, timeout=10) as response:
            return json.load(response)

    process, registry = run()
    try:
        assert registry["durable_world_creation_supported"] is True
        instance = registry["instance_id"]
        world_id = f"d-{instance}-restart"
        genesis = {"version": 1, "world_id": world_id, "seed": 7, "start_time_ns": 1,
                   "currency": "BSC", "currency_decimals": 2, "issued_cash": 1000,
                   "instrument_id": 1, "asset_symbol": "ORE", "tick_size": 1,
                   "issued_assets": 10, "allocations": [[1, 1000, 0], [2, 0, 10]]}
        created = post("/worlds", {"storage": "DURABLE", "genesis": genesis}, instance)
        assert created["durable"] is True
        warmed = post("/worlds", {"storage": "DURABLE", "name": "warm", "scenario": "normal", "seed": "42", "warmup_steps": 20}, instance)
        warm_id = warmed["world_id"]
        assert warmed["revision"] == 20 and warmed["warmup_steps"] == 20
        competitor = subprocess.run([str(exe), "--sandbox-volatile", "--sandbox-world-directory",
            str(pathlib.Path(directory) / "BasaltGenesis")], env=env, stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE, timeout=10, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert competitor.returncode != 0 and b"WORLD_REGISTRY_LOCKED" in competitor.stderr
        base = "/worlds/" + world_id
        post(base + "/orders", {"participant_id": 2, "id": 1, "side": "SELL", "type": "LIMIT", "price": 50, "quantity": 4}, instance)
        post(base + "/orders", {"participant_id": 1, "id": 2, "side": "BUY", "type": "LIMIT", "price": 50, "quantity": 2}, instance)
    finally:
        process.terminate()
        process.wait(timeout=10)
    process, registry = run()
    try:
        assert any(world["world_id"] == world_id and world["durable"] for world in registry["worlds"])
        with urllib.request.urlopen(root + "/worlds/" + warm_id, timeout=10) as response:
            warmed_state = json.load(response)
        assert warmed_state["revision"] == 20 and warmed_state["accepted_order_count"] > 0
        with urllib.request.urlopen(root + base, timeout=10) as response:
            state = json.load(response)
        assert state["revision"] == 2
        assert [account["cash"] for account in state["accounts"]] == [900, 100]
        assert state["accounts"][1]["reserved_assets"] == 2
        request = urllib.request.Request(root + base, b"{}", {"Content-Type": "application/json",
            "X-Basalt-Instance": registry["instance_id"]}, method="DELETE")
        with urllib.request.urlopen(request, timeout=10) as response:
            assert json.load(response)["archived"] is True
    finally:
        process.terminate()
        process.wait(timeout=10)
    process, registry = run(("--sandbox-volatile", "--sandbox-world-directory", str(pathlib.Path(directory) / "BasaltGenesis")))
    try:
        assert registry["durable_world_creation_supported"] is True
        assert world_id in registry["archived_worlds"]
        with urllib.request.urlopen(root + base + "/archive/checkpoint.bcp?instance_id=" + registry["instance_id"], timeout=10) as response:
            assert response.headers["X-Basalt-Archive-Checksum"] == "verified"
            exported = response.read()
            assert exported == (pathlib.Path(directory) / "BasaltGenesis" / ("basalt-world-" + world_id + ".bcp")).read_bytes()
            assert response.headers["X-Basalt-Archive-SHA256"] == hashlib.sha256(exported).hexdigest()
        assert post(base + "/restore", {}, registry["instance_id"])["restored"] is True
        with urllib.request.urlopen(root + base, timeout=10) as response:
            assert json.load(response)["revision"] == 2
        with urllib.request.urlopen(root + base + "/participants/1/markets/1/executions?limit=50", timeout=10) as response:
            history = json.load(response)
        assert history["access"] == "PRIVILEGED_RESEARCH" and history["index_mode"] == "PARTICIPANT"
        assert history["executions"][0]["role"] == "BUYER"
        scenario = post("/worlds", {"storage": "VOLATILE", "name": "preset", "scenario": "sector-shock", "seed": "18446744073709551615"}, registry["instance_id"])
        scenario_base = "/worlds/" + scenario["world_id"]
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            assert json.load(response)["scenario_name"] == "sector-shock"
        with urllib.request.urlopen(root + scenario_base + "/genesis.json", timeout=10) as response:
            assert json.load(response)["seed"] == 18446744073709551615
        for _ in range(60):
            post(scenario_base + "/step", {}, registry["instance_id"])
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            scenario_state = json.load(response)
        assert scenario_state["revision"] == 60 and scenario_state["index_history_supported"]
        reserved_cash, reserved_units, open_ids = {}, {}, set()
        for market in [scenario_state, *scenario_state["additional_markets"]]:
            instrument = str(market["instrument_id"])
            for order in market["working_orders"]:
                owner = str(order["participant_id"])
                assert str(order["instrument_id"]) == instrument
                assert order["order_id"] not in open_ids
                open_ids.add(order["order_id"])
                reserved_cash[owner] = reserved_cash.get(owner, 0) + int(order["reserved_cash"])
                key = (owner, instrument)
                reserved_units[key] = reserved_units.get(key, 0) + int(order["reserved_assets"])
        assert open_ids
        for account in scenario_state["accounts"]:
            owner = str(account["participant_id"])
            assert reserved_cash.get(owner, 0) == int(account["reserved_cash"])
            assert reserved_units.get((owner, str(scenario_state["instrument_id"])), 0) == int(account["reserved_assets"])
            for position in account["additional_assets"]:
                assert reserved_units.get((owner, str(position["instrument_id"])), 0) == int(position["reserved_assets"])
        sectors = {str(c["instrument_id"]): c["sector"] for c in scenario_state["companies"]}
        prices = {str(m["instrument_id"]): m["trades"][-1]["price"]
                  for m in [scenario_state, *scenario_state["additional_markets"]] if m["trades"]}
        priced_portfolios = 0
        for account in scenario_state["accounts"]:
            holdings = [(scenario_state["instrument_id"], account["assets"])]
            holdings.extend((p["instrument_id"], p["assets"]) for p in account["additional_assets"])
            positions = [(str(i), int(q)) for i, q in holdings if int(q)]
            if any(i not in prices for i, q in positions):
                assert account["sector_exposures"] is None
                continue
            expected = {}
            for instrument, quantity in positions:
                sector = sectors[instrument]
                expected[sector] = expected.get(sector, 0) + quantity * prices[instrument]
            assert {r["sector"]: int(r["value_minor"]) for r in account["sector_exposures"]} == expected
            assert sum(expected.values()) + int(account["cash"]) == int(account["total_value_minor"])
            priced_portfolios += bool(expected)
        assert priced_portfolios > 0
        assert scenario_state["checkpoint_compaction_supported"] and not scenario_state["durable"]
        assert post(scenario_base + "/checkpoint/compact", {}, registry["instance_id"])["compacted"]
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            compacted = json.load(response)
        assert compacted["command_capacity"] == scenario_state["command_capacity"] + 60
        assert compacted["journal_entry_count"] == 0
        for field in ("revision", "virtual_time_ns", "accounts", "working_orders", "trades", "accepted_order_count"):
            assert compacted[field] == scenario_state[field]
        download = pathlib.Path(directory) / "experiment.bcp"
        with urllib.request.urlopen(root + scenario_base + "/checkpoint.bcp?instance_id=" + registry["instance_id"], timeout=10) as response:
            assert response.headers["X-Basalt-World-Revision"] == "60"
            download.write_bytes(response.read())
        with urllib.request.urlopen(root + scenario_base + "/indices/1/history", timeout=10) as response:
            index_history = json.load(response)
        assert index_history["revision"] == "60" and index_history["world_id"] == scenario["world_id"]
        assert len(index_history["points"]) == 1 and index_history["points"][0]["start_ns"] == "0"
        assert index_history["points"][0]["status"] in ("AVAILABLE", "MISSING_PRICES")
        assert scenario_state["sector_history_supported"]
        with urllib.request.urlopen(root + scenario_base + "/sectors/history?sector=Materials", timeout=10) as response:
            sector_history = json.load(response)
        assert sector_history["revision"] == "60" and sector_history["world_id"] == scenario["world_id"]
        assert sector_history["sector"] == "Materials" and sector_history["currency"] == "BSC"
        assert len(sector_history["points"]) == 1 and sector_history["points"][0]["start_ns"] == "0"
        post(scenario_base + "/step", {}, registry["instance_id"])
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            continued = json.load(response)
        with urllib.request.urlopen(root + base, timeout=10) as response:
            assert json.load(response)["revision"] == 2
        imported_genesis = dict(genesis, seed=18446744073709551615)
        imported_bytes = b" " * 70000 + json.dumps(imported_genesis).encode()
        imported_hash = hashlib.sha256(imported_bytes).hexdigest()
        assert registry["genesis_transfer_id_supported"]
        transfer = "a" * 32
        for offset in range(0, len(imported_bytes), 16384):
            chunk = imported_bytes[offset:offset + 16384]
            progress = post("/worlds/genesis-import/chunk", {"sha256": imported_hash, "total": len(imported_bytes), "offset": offset, "hex": chunk.hex(), "transfer_id": transfer}, registry["instance_id"])
            assert progress["received"] == offset + len(chunk)
        imported = post("/worlds", {"storage": "VOLATILE", "name": "large", "genesis_upload_sha256": imported_hash, "genesis_transfer_id": transfer}, registry["instance_id"])
        with urllib.request.urlopen(root + "/worlds/" + imported["world_id"] + "/genesis.json", timeout=10) as response:
            assert json.load(response)["seed"] == 18446744073709551615

        # Seven virtual minutes allow the laboratory to use finalized candles
        # generated by autonomous participants in the same running server.
        for _ in range(61, 420):
            post(scenario_base + "/step", {}, registry["instance_id"])
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            before_research = json.load(response)
        market_path = scenario_base + "/markets/" + str(before_research["instrument_id"])
        with urllib.request.urlopen(root + market_path + "/history.json", timeout=10) as response:
            exported_history = json.load(response)
        run_result = post(market_path + "/research/baseline", {}, registry["instance_id"])
        assert run_result["world_id"] == scenario["world_id"]
        assert run_result["world_revision"] == 420
        assert run_result["source"] == "SYNTHETIC_VIRTUAL_TIME"
        assert run_result["valid"] and run_result["bar_count"] >= 5
        assert run_result["bar_count"] == exported_history["bar_count"]
        assert run_result["dataset_csv"] == exported_history["dataset_csv"]
        assert run_result["dataset_sha256"] == hashlib.sha256(exported_history["dataset_csv"].encode()).hexdigest()
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            assert json.load(response) == before_research
        print("Sandbox baseline used the exported finalized candles and preserved the world snapshot.")
    finally:
        process.terminate()
        process.wait(timeout=10)
    missing = pathlib.Path(directory) / "missing.bcp"
    for option, path, error in (("--sandbox-checkpoint", download, b"WORLD_MISMATCH"),
                                ("--sandbox-restore", missing, b"WORLD_NOT_FOUND")):
        rejected = subprocess.run([str(exe), option, str(path)], env=env, stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE, timeout=10, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert rejected.returncode != 0 and error in rejected.stderr
    assert not missing.exists()
    process, registry = run(("--sandbox-restore", str(download)))
    try:
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            restored = json.load(response)
        assert restored["durable"] and restored["revision"] == 60
        post(scenario_base + "/step", {}, registry["instance_id"])
        with urllib.request.urlopen(root + scenario_base, timeout=10) as response:
            resumed = json.load(response)
        for field in ("revision", "virtual_time_ns", "accounts", "working_orders", "trades", "accepted_order_count", "additional_markets"):
            assert resumed[field] == continued[field], field
    finally:
        process.terminate()
        process.wait(timeout=10)
    invalid = subprocess.run([str(exe), "--sandbox-volatile", "--sandbox-world-directory", "relative-path"],
        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    assert invalid.returncode == 2 and b"existing absolute private directory" in invalid.stderr

    # Exercise a real v7 restart with one closed but unpublished period.
    operating = pathlib.Path(directory) / "operating.bcp"
    options = ("--sandbox-checkpoint", str(operating), "--sandbox-scenario", "equilibrium")
    operating_path = "/worlds/sandbox-default"

    def snapshot():
        with urllib.request.urlopen(root + operating_path, timeout=15) as response:
            state = json.load(response)
        assert sum(a["cash"] for a in state["accounts"]) == 1980000
        return state

    process, registry = run(options)
    try:
        for _ in range(31):
            post(operating_path + "/step", {}, registry["instance_id"])
        before = snapshot()
        assert before["operations"]["history"][0]["publish_step"] == 32
        assert all(p["mandate"]["eligible_period"] is None for p in before["participants"])
        post(operating_path + "/checkpoint/compact", {}, registry["instance_id"])
    finally:
        process.terminate()
        process.wait(timeout=10)
    process, registry = run(options)
    try:
        reopened = snapshot()
        for field in ("operations", "participants", "accounts", "trades", "working_orders"):
            assert reopened[field] == before[field], field
        post(operating_path + "/step", {}, registry["instance_id"])
        mandates = [p["mandate"] for p in snapshot()["participants"]]
        assert any(m["eligible_period"] == 1 for m in mandates)
        for m in mandates:
            ready = m["reports"] and m["feed_steps"] + m["decision_steps"] == 0
            assert m["eligible_period"] == (1 if ready else None)
    finally:
        process.terminate()
        process.wait(timeout=10)
print("Additional durable world survived a server restart and retained settlement and reservations.")
