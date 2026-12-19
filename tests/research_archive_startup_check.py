"""Exercise a saved Sandbox run across actual server processes in isolated storage."""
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
parser.add_argument('--server', type=pathlib.Path, default=pathlib.Path('build-genesis/basalt_server.exe'))
exe = parser.parse_args().server.resolve(strict=True)
with tempfile.TemporaryDirectory(prefix='basalt-research-startup-') as temporary:
    root = pathlib.Path(temporary)
    genesis = {"version": 1, "world_id": "research-test", "seed": 7, "start_time_ns": 1,
               "currency": "BSC", "currency_decimals": 2, "issued_cash": 1000,
               "instrument_id": 1, "asset_symbol": "ORE", "tick_size": 1, "issued_assets": 10,
               "allocations": [[1, 1000, 0], [2, 0, 10]]}
    config = root / 'genesis.json'
    config.write_text(json.dumps(genesis), encoding='utf-8')
    env = os.environ.copy()
    env['LOCALAPPDATA'] = str(root)
    env['HOME'] = str(root)
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    base = f'http://127.0.0.1:{port}/api/v1/sandbox/worlds/research-test'

    def start():
        process = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-volatile', '--sandbox-genesis',
                                    str(config), '--sandbox-warmup', '0'], env=env, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.PIPE, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        for _ in range(100):
            if process.poll() is not None:
                raise RuntimeError(process.stderr.read().decode())
            try:
                with urllib.request.urlopen(base, timeout=1):
                    return process
            except (OSError, urllib.error.URLError):
                time.sleep(.05)
        process.terminate()
        process.wait(timeout=10)
        raise RuntimeError('server startup timeout')

    def post(path, body):
        request = urllib.request.Request(base + path, json.dumps(body).encode(), {'Content-Type': 'application/json'}, method='POST')
        with urllib.request.urlopen(request, timeout=5) as response:
            return json.load(response)

    process = start()
    try:
        for i in range(5):
            post('/orders', {'participant_id': 2, 'id': 2 * i + 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 50, 'quantity': 1})
            post('/orders', {'participant_id': 1, 'id': 2 * i + 2, 'side': 'BUY', 'type': 'LIMIT', 'price': 50, 'quantity': 1})
            for _ in range(60):
                post('/step', {})
        result = post('/markets/1/research/baseline', {'save': True})
        run_id = result.pop('saved_run_id')
        assert len(run_id) == 64
    finally:
        process.terminate()
        process.wait(timeout=10)
    process = start()
    try:
        with urllib.request.urlopen(base + '/research/runs', timeout=5) as response:
            runs = json.load(response)['runs']
        assert len(runs) == 1 and runs[0]['id'] == run_id
        with urllib.request.urlopen(base + '/research/runs/' + run_id, timeout=5) as response:
            stored = response.read()
        assert hashlib.sha256(stored).hexdigest() == run_id
        assert json.loads(stored) == result
        replay = post('/research/runs/' + run_id + '/replay', {})
        assert replay['input_events_match'] and replay['output_match'] and replay['assumptions_match'] and replay['displayed_results_match'] and replay['manifest_match']
        assert replay['original_output_sha256'] == result['output_sha256']
        exported = json.dumps(result, indent=2).encode() + b' ' * 70000
        exported_hash = hashlib.sha256(exported).hexdigest()
        for offset in range(0, len(exported), 16384):
            chunk = exported[offset:offset + 16384]
            imported = post('/research/import/chunk', {'sha256': exported_hash, 'total': len(exported),
                                                       'offset': offset, 'hex': chunk.hex()})
            assert imported['received'] == offset + len(chunk)
        assert imported['complete'] and imported['input_events_match'] and imported['output_match'] and imported['displayed_results_match']
        imported_id = imported['saved_run_id']
        with urllib.request.urlopen(base + '/research/runs/' + imported_id, timeout=5) as response:
            imported_bundle = json.load(response)
        assert imported_bundle['imported'] and imported_bundle['imported_file_sha256'] == exported_hash
        assert imported_bundle['import_check']['displayed_results_match']
        assert post('/research/runs/' + imported_id + '/replay', {})['output_match']
        with urllib.request.urlopen(base, timeout=5) as response:
            assert json.load(response)['revision'] == 0
    finally:
        process.terminate()
        process.wait(timeout=10)
    process = start()
    try:
        with urllib.request.urlopen(base + '/research/runs/' + imported_id, timeout=5) as response:
            restored = json.load(response)
            assert restored['imported_file_sha256'] == exported_hash
            assert restored['import_check']['displayed_results_match']
    finally:
        process.terminate()
        process.wait(timeout=10)
print('PASS: saved and imported synthetic research runs replay and survive server restarts')
