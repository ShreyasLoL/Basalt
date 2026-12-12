"""Measure loopback GET latency for a paused, warmed Sandbox world."""

import argparse
import http.client
import json
import math
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time


WORLD = "/api/v1/sandbox/worlds/sandbox-default"


def read(port, path, instance=None):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    headers = {"Connection": "close"}
    if instance is not None:
        headers["X-Basalt-Instance"] = instance
    try:
        started = time.perf_counter_ns()
        connection.request("GET", path, headers=headers)
        response = connection.getresponse()
        body = response.read()
        elapsed = time.perf_counter_ns() - started
        if response.status != 200:
            raise RuntimeError(f"{path} returned HTTP {response.status}")
        return body, elapsed
    finally:
        connection.close()


def wait_for_world(process, port):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline and process.poll() is None:
        try:
            return json.loads(read(port, WORLD + "/status")[0])
        except (OSError, http.client.RemoteDisconnected):
            time.sleep(0.05)
    raise RuntimeError("Disposable Sandbox server did not start")


def measure(port, status, steps, samples):
    revision = status["revision"]
    instance = status["instance_id"]
    if revision != steps or status["clock_mode"] != "PAUSED" or status["durable"]:
        raise RuntimeError("Expected a paused volatile world at its warm-up revision")

    integrity_path = WORLD + "/integrity"
    before = json.loads(read(port, integrity_path, instance)[0])
    if not before["ledger_ok"] or not before["exchange_ok"] or int(before["revision"]) != revision:
        raise RuntimeError("Sandbox integrity failed before measurement")

    paths = {
        "Status": WORLD + "/status",
        "Catalog": WORLD + "/catalog",
        "Primary market": WORLD + f"/markets/{status['primary_instrument_id']}/public",
        "Full snapshot": WORLD,
    }
    expected = {name: read(port, path, instance)[0] for name, path in paths.items()}
    for name, body in expected.items():
        if int(json.loads(body)["revision"]) != revision:
            raise RuntimeError(f"{name} returned a different revision")
    snapshot = json.loads(expected["Full snapshot"])
    if not snapshot["trades"] or not snapshot["bars"]:
        raise RuntimeError("Warm-up did not produce primary-market trades and bars")

    latencies = {name: [] for name in paths}
    # Interleave the routes so each samples the same period of host activity.
    for index in range(samples + 20):
        for name, path in paths.items():
            body, elapsed = read(port, path, instance)
            if body != expected[name]:
                raise RuntimeError(f"{name} changed during the paused workload")
            if index >= 20:
                latencies[name].append(elapsed)

    if json.loads(read(port, integrity_path, instance)[0]) != before:
        raise RuntimeError("Sandbox integrity report changed during measurement")

    print(f"Paused volatile Sandbox at revision {revision}, {samples} GET samples per route")
    print(f"{'Route':<16} {'Bytes':>9} {'p50 ms':>9} {'p95 ms':>9} {'p99 ms':>9}")
    for name, measurements in latencies.items():
        ordered = sorted(measurements)
        p50, p95, p99 = (ordered[math.ceil(samples * p) - 1] / 1_000_000 for p in (0.50, 0.95, 0.99))
        print(f"{name:<16} {len(expected[name]):9} {p50:9.3f} {p95:9.3f} {p99:9.3f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", type=Path, required=True, help="built basalt_server executable")
    parser.add_argument("--samples", type=int, default=500, help="GET samples per route (100–2,000)")
    args = parser.parse_args()
    if not 100 <= args.samples <= 2000:
        parser.error("--samples must be between 100 and 2000")
    executable = args.server.resolve(strict=True)
    steps = 120

    with tempfile.TemporaryDirectory(prefix="basalt-http-benchmark-") as directory:
        env = {name: os.environ[name] for name in ("PATH", "SystemRoot", "WINDIR") if name in os.environ}
        env["LOCALAPPDATA" if os.name == "nt" else "HOME"] = directory
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        with tempfile.TemporaryFile() as stderr:
            with subprocess.Popen(
                [str(executable), "--port", str(port), "--sandbox-volatile", "--sandbox-warmup", str(steps)],
                env=env, cwd=directory, stdout=subprocess.DEVNULL, stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            ) as process:
                try:
                    measure(port, wait_for_world(process, port), steps, args.samples)
                except RuntimeError as error:
                    stderr.seek(0)
                    diagnostic = stderr.read().decode(errors="replace").strip()
                    if diagnostic:
                        raise RuntimeError(f"{error}\nServer: {diagnostic}") from error
                    raise
                finally:
                    process.terminate()
                    try:
                        process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()


if __name__ == "__main__":
    main()
