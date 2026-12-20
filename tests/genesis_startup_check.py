import argparse
from collections import Counter
import hashlib, json, os, pathlib, socket, subprocess, tempfile, time, urllib.request

parser = argparse.ArgumentParser(description='Exercise Sandbox startup, recovery and local environment isolation.')
parser.add_argument('--server', type=pathlib.Path,
    default=pathlib.Path('build-genesis/basalt_server.exe' if os.name == 'nt' else 'build-genesis/basalt_server'))
exe = parser.parse_args().server.resolve(strict=True)
with tempfile.TemporaryDirectory(prefix='basalt-startup-') as directory:
    checkpoint = str(pathlib.Path(directory) / 'world.bcp')
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0)); port = probe.getsockname()[1]
    url = f'http://127.0.0.1:{port}/api/v1/sandbox/worlds/sandbox-default'
    def run():
        proc = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-checkpoint', checkpoint, '--sandbox-warmup', '0'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        for _ in range(100):
            if proc.poll() is not None: raise RuntimeError(proc.stderr.read().decode())
            try:
                with urllib.request.urlopen(url, timeout=1) as response: return proc, json.load(response)
            except (OSError, urllib.error.URLError): time.sleep(.05)
        proc.terminate(); proc.wait(); raise RuntimeError('startup timeout')
    def post(data):
        request = urllib.request.Request(url + '/orders', json.dumps(data).encode(), {'Content-Type':'application/json'}, method='POST')
        with urllib.request.urlopen(request, timeout=5) as response: return json.load(response)
    proc, initial = run()
    try:
        assert initial['durable'] is True and initial['checkpoint_compaction_supported'] is True and initial['revision'] == 0
        competitor = subprocess.run([str(exe), '--port', str(port), '--sandbox-checkpoint', checkpoint],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert competitor.returncode != 0 and b'WORLD_LOCKED' in competitor.stderr
        post({'participant_id':2,'id':1,'side':'SELL','type':'LIMIT','price':50,'quantity':4})
        post({'participant_id':1,'id':2,'side':'BUY','type':'LIMIT','price':60,'quantity':4})
        for suffix, body, headers, expected in [
            ('/checkpoint/compact', b'{"unexpected":1}', {}, 400),
            ('/checkpoint/compact', b'{}', {'X-Basalt-Instance': 'wrong-instance'}, 409),
        ]:
            rejected = urllib.request.Request(url + suffix, body, {'Content-Type':'application/json', **headers}, method='POST')
            try:
                urllib.request.urlopen(rejected, timeout=5)
                raise AssertionError('invalid compaction request was accepted')
            except urllib.error.HTTPError as error:
                assert error.code == expected
        compact = urllib.request.Request(url + '/checkpoint/compact', b'{}', {'Content-Type':'application/json'}, method='POST')
        with urllib.request.urlopen(compact, timeout=10) as response:
            assert json.load(response)['compacted'] is True
        with urllib.request.urlopen(url, timeout=5) as response:
            assert json.load(response)['revision'] == 2
        backup_path = pathlib.Path(directory) / 'downloaded.bcp'
        with urllib.request.urlopen(url + '/checkpoint.bcp?instance_id=' + initial['instance_id'], timeout=10) as response:
            assert response.headers['X-Basalt-World-Revision'] == '2'
            backup_path.write_bytes(response.read())
        assert backup_path.read_bytes() == pathlib.Path(checkpoint).read_bytes()
    finally:
        proc.terminate(); proc.wait(timeout=10)
    backup_proc = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-checkpoint', str(backup_path), '--sandbox-warmup', '0'],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    try:
        for _ in range(100):
            if backup_proc.poll() is not None: raise RuntimeError(backup_proc.stderr.read().decode())
            try:
                with urllib.request.urlopen(url, timeout=1) as response:
                    backup_state = json.load(response)
                    break
            except (OSError, urllib.error.URLError): time.sleep(.05)
        else: raise RuntimeError('backup startup timeout')
        assert backup_state['revision'] == 2 and backup_state['accounts'][0]['cash'] == 999800
        assert backup_state['accounts'][1]['cash'] == 200 and len(backup_state['trades']) == 1
    finally:
        backup_proc.terminate(); backup_proc.wait(timeout=10)
    crossing_order = {'participant_id': 1, 'id': 5, 'side': 'BUY', 'type': 'LIMIT', 'price': 50, 'quantity': 2}
    proc, restored = run()
    try:
        assert restored['revision'] == 2 and len(restored['trades']) == 1
        assert restored['accounts'][0]['cash'] == 999800 and restored['accounts'][1]['cash'] == 200
        post({'participant_id':1,'id':3,'side':'SELL','type':'LIMIT','price':50,'quantity':1})
        post({'participant_id':2,'id':4,'side':'SELL','type':'LIMIT','price':40,'quantity':1})
        # Drop the successful response from the caller's perspective and recover by receipt.
        post(crossing_order)
        with urllib.request.urlopen(url + '/orders/5?participant_id=1', timeout=5) as response:
            receipt = json.load(response)
        assert receipt['current_status'] == 'CANCELLED' and receipt['cumulative_filled'] == 1 and receipt['observed_revision'] == 5
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, restored_again = run()
    try:
        assert restored_again['revision'] == 5
        with urllib.request.urlopen(url + '/orders/5?participant_id=1', timeout=5) as response:
            replayed_receipt = json.load(response)
        assert replayed_receipt['current_status'] == 'CANCELLED' and replayed_receipt['cumulative_filled'] == 1
        assert replayed_receipt['cancellation_reason'] == 'SELF_TRADE_PREVENTION' and replayed_receipt['cancelled_quantity'] == 1
        assert replayed_receipt['accepted_revision'] == 5 and replayed_receipt['observed_revision'] == 5
        retry = post(crossing_order)
        assert retry['status'] == 'CANCELLED' and retry['filled_quantity'] == 1 and retry['remaining_quantity'] == 0
        assert retry['cancellation_reason'] == 'SELF_TRADE_PREVENTION'
        with urllib.request.urlopen(url, timeout=5) as response:
            after_retry = json.load(response)
        for field in ('revision', 'accounts', 'working_orders', 'trades'):
            assert after_retry[field] == restored_again[field], field
        assert sum(a['cash'] for a in restored_again['accounts']) == restored_again['issued_cash']
        assert sum(a['assets'] for a in restored_again['accounts']) == restored_again['issued_assets']
    finally:
        proc.terminate(); proc.wait(timeout=10)
    checkpoint_path = pathlib.Path(checkpoint)
    damaged = bytearray(checkpoint_path.read_bytes())
    damaged[-1] ^= 1
    checkpoint_path.write_bytes(damaged)
    failed = subprocess.run([str(exe), '--port', str(port), '--sandbox-checkpoint', checkpoint],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert failed.returncode != 0 and b'CHECKPOINT_CRC' in failed.stderr
    assert checkpoint_path.read_bytes() == damaged
    print('PASS: restart recovery, exclusive process ownership and corrupt checkpoint rejection')
    scenario_path = pathlib.Path(directory) / 'scenario.bcp'
    scenario_proc = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-checkpoint', str(scenario_path),
        '--sandbox-scenario', 'positive-sentiment', '--sandbox-seed', '18446744073709551615', '--sandbox-warmup', '0'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    try:
        for _ in range(100):
            if scenario_proc.poll() is not None: raise RuntimeError(scenario_proc.stderr.read().decode())
            try:
                with urllib.request.urlopen(url, timeout=1) as response:
                    scenario_state = json.load(response)
                    break
            except (OSError, urllib.error.URLError): time.sleep(.05)
        else: raise RuntimeError('scenario startup timeout')
        assert scenario_state['scenario_name'] == 'positive-sentiment'
        assert len(scenario_state['events']) == 12
        event_requests = [
            {'jsonrpc': '2.0', 'id': 1, 'method': 'initialize', 'params': {'protocolVersion': '2025-11-25'}},
            {'jsonrpc': '2.0', 'id': 2, 'method': 'tools/call', 'params': {'name': 'get_sandbox_events', 'arguments': {
                'world_route_id': scenario_state['world_route_id'], 'instance_id': scenario_state['instance_id']}}},
        ]
        event_mcp = subprocess.run([str(exe), '--mcp-stdio', '--mcp-sandbox-port', str(port)],
            input=''.join(json.dumps(item) + '\n' for item in event_requests), text=True, capture_output=True,
            timeout=20, env=dict(os.environ, BASALT_DATA_DIR=str(pathlib.Path(directory) / 'event-mcp')),
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert event_mcp.returncode == 0, event_mcp.stderr
        event_view = json.loads(event_mcp.stdout.splitlines()[1])['result']['structuredContent']
        assert len(event_view['events']) == 12 and event_view['events'][0]['status'] == scenario_state['events'][0]['status']
        with urllib.request.urlopen(url + '/status', timeout=1) as response:
            assert json.load(response)['seed'] == '18446744073709551615'
    finally:
        scenario_proc.terminate(); scenario_proc.wait(timeout=10)
    before_mismatch = scenario_path.read_bytes()
    mismatch = subprocess.run([str(exe), '--port', str(port), '--sandbox-checkpoint', str(scenario_path),
        '--sandbox-scenario', 'normal'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert mismatch.returncode != 0 and b'different scenario' in mismatch.stderr
    assert scenario_path.read_bytes() == before_mismatch
    seed_mismatch = subprocess.run([str(exe), '--port', str(port), '--sandbox-checkpoint', str(scenario_path),
        '--sandbox-seed', '42'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert seed_mismatch.returncode != 0 and b'different seed' in seed_mismatch.stderr
    assert scenario_path.read_bytes() == before_mismatch
    for bad_seed in ('-1', '18446744073709551616', '1x'):
        rejected = subprocess.run([str(exe), '--sandbox-volatile', '--sandbox-seed', bad_seed],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert rejected.returncode == 2
    print('PASS: scenario and seed startup and mismatches preserve checkpoint')

    custom_path = pathlib.Path(directory) / 'custom.json'
    custom_checkpoint = pathlib.Path(directory) / 'custom.bcp'
    custom = json.loads(subprocess.check_output([str(exe), '--print-sandbox-genesis'], timeout=10))
    custom['world_id'] = 'custom-world'
    custom['seed'] = 314159
    custom['participants'][0][3] = 51
    custom_path.write_text(json.dumps(custom), encoding='utf-8')
    def custom_run():
        process = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-checkpoint', str(custom_checkpoint),
            '--sandbox-genesis', str(custom_path), '--sandbox-warmup', '0'], stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        for _ in range(100):
            if process.poll() is not None: raise RuntimeError(process.stderr.read().decode())
            try:
                with urllib.request.urlopen(f'http://127.0.0.1:{port}/api/v1/sandbox/active', timeout=1) as response: return process, json.load(response)
            except (OSError, urllib.error.URLError): time.sleep(.05)
        process.terminate(); process.wait(); raise RuntimeError('custom genesis startup timeout')
    proc, state = custom_run()
    try:
        assert state['world_id'] == 'custom-world' and state['participants'][0]['reference_ticks'] == 51 and state['revision'] == 0
        with urllib.request.urlopen(f'http://127.0.0.1:{port}/api/v1/sandbox/active/status', timeout=1) as response:
            status = json.load(response)
            assert status['seed'] == '314159' and status['world_id'] == 'custom-world'
        step = urllib.request.Request(f'http://127.0.0.1:{port}/api/v1/sandbox/worlds/custom-world/step', b'{}', {'Content-Type': 'application/json'}, method='POST')
        with urllib.request.urlopen(step, timeout=5) as response:
            assert response.status == 200
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, state = custom_run()
    try: assert state['world_id'] == 'custom-world' and state['revision'] == 1 and state['participants'][0]['reference_ticks'] == 51
    finally: proc.terminate(); proc.wait(timeout=10)
    original_checkpoint = custom_checkpoint.read_bytes()
    custom['participants'][0][3] = 52
    custom_path.write_text(json.dumps(custom), encoding='utf-8')
    mismatch = subprocess.run([str(exe), '--port', str(port), '--sandbox-checkpoint', str(custom_checkpoint),
        '--sandbox-genesis', str(custom_path)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert mismatch.returncode != 0 and b'different genesis' in mismatch.stderr
    assert custom_checkpoint.read_bytes() == original_checkpoint
    invalid_path = pathlib.Path(directory) / 'invalid-genesis.json'
    invalid_path.write_text('{"version":1,"version":2}', encoding='utf-8')
    invalid_checkpoint = pathlib.Path(directory) / 'invalid-genesis.bcp'
    rejected = subprocess.run([str(exe), '--sandbox-checkpoint', str(invalid_checkpoint), '--sandbox-genesis', str(invalid_path)],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert rejected.returncode == 2 and not invalid_checkpoint.exists()
    conflict = subprocess.run([str(exe), '--sandbox-volatile', '--sandbox-genesis', str(custom_path), '--sandbox-seed', '1'],
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    assert conflict.returncode == 2
    print('PASS: explicit genesis startup, recovery, validation and mismatch preservation')
    custom_path = pathlib.Path(directory) / 'two-participant.json'
    custom_checkpoint = pathlib.Path(directory) / 'two-participant.bcp'
    small = {"version": 1, "world_id": "sandbox-default", "seed": 7, "start_time_ns": 1,
             "currency": "BSC", "currency_decimals": 2, "issued_cash": 1000, "instrument_id": 1,
             "asset_symbol": "ORE", "tick_size": 1, "issued_assets": 10,
             "allocations": [[1, 1000, 0], [2, 0, 10]]}
    custom_path.write_text(json.dumps(small), encoding='utf-8')
    proc, initial_small = custom_run()
    try:
        assert len(initial_small['accounts']) == 2 and initial_small['revision'] == 0
        with urllib.request.urlopen(url + '/genesis.json', timeout=5) as response:
            genesis_bytes = response.read()
            fingerprint = response.headers['X-Basalt-Genesis-SHA256']
        assert hashlib.sha256(genesis_bytes).hexdigest() == fingerprint
        post({'participant_id':2,'id':1,'side':'SELL','type':'LIMIT','price':50,'quantity':4})
        post({'participant_id':1,'id':2,'side':'BUY','type':'LIMIT','price':60,'quantity':3})
        with urllib.request.urlopen(url, timeout=5) as response: traded = json.load(response)
        assert traded['accounts'][0]['cash'] == 850 and traded['accounts'][0]['assets'] == 3
        assert traded['accounts'][1]['cash'] == 150 and traded['accounts'][1]['assets'] == 7
        assert traded['accounts'][1]['reserved_assets'] == 1
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, small_restored = custom_run()
    try:
        assert small_restored['revision'] == 2 and small_restored['accounts'] == traded['accounts']
        assert sum(a['cash'] for a in small_restored['accounts']) == 1000
        assert sum(a['assets'] for a in small_restored['accounts']) == 10
        with urllib.request.urlopen(url + '/genesis.json', timeout=5) as response:
            assert response.headers['X-Basalt-Genesis-SHA256'] == fingerprint and response.read() == genesis_bytes
        protected = post({'participant_id':1,'id':3,'side':'BUY','type':'MARKET','price':55,'quantity':2})
        assert protected['status'] == 'CANCELLED' and protected['filled_quantity'] == 1
        assert protected['remaining_quantity'] == 0 and protected['cancellation_reason'] == 'UNFILLED_IMMEDIATE'
        with urllib.request.urlopen(url, timeout=5) as response: protected_state = json.load(response)
        assert protected_state['accounts'][0]['cash'] == 800 and protected_state['accounts'][0]['reserved_cash'] == 0
        assert protected_state['accounts'][1]['cash'] == 200 and protected_state['accounts'][1]['reserved_assets'] == 0
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, protected_restored = custom_run()
    try:
        assert protected_restored['revision'] == 3 and protected_restored['accounts'] == protected_state['accounts']
        with urllib.request.urlopen(url + '/orders/3?participant_id=1', timeout=5) as response: receipt = json.load(response)
        assert receipt['type'] == 'MARKET' and receipt['cancelled_quantity'] == 1 and receipt['cancellation_reason'] == 'UNFILLED_IMMEDIATE'
        assert sum(a['cash'] for a in protected_restored['accounts']) == 1000
        assert sum(a['assets'] for a in protected_restored['accounts']) == 10
    finally:
        proc.terminate(); proc.wait(timeout=10)
    print('PASS: configurable settlement, protected orders, conservation and restart')

    custom_path = pathlib.Path(directory) / 'fee-genesis.json'
    custom_checkpoint = pathlib.Path(directory) / 'fee-world.bcp'
    fee_genesis = dict(small)
    fee_genesis.update({'version': 6, 'allocations': [[1, 1000, 0], [2, 0, 10], [3, 0, 0]],
                        'buyer_fee_bps': 100, 'fee_recipient_participant_id': 3})
    custom_path.write_text(json.dumps(fee_genesis), encoding='utf-8')
    proc, _ = custom_run()
    try:
        post({'participant_id':2,'id':1,'side':'SELL','type':'LIMIT','price':40,'quantity':2})
        result = post({'participant_id':1,'id':2,'side':'BUY','type':'MARKET','price':50,'quantity':3})
        assert result['filled_quantity'] == 2 and result['status'] == 'CANCELLED'
        with urllib.request.urlopen(url, timeout=5) as response: fee_state = json.load(response)
        assert fee_state['buyer_fee_bps'] == 100 and fee_state['fee_recipient_participant_id'] == '3'
        assert [a['cash'] for a in fee_state['accounts']] == [919, 80, 1]
        assert fee_state['accounts'][0]['reserved_cash'] == 0
        assert fee_state['trades'][0]['buyer_fee_minor'] == '1'
        assert fee_state['trades'][0]['fee_recipient_participant_id'] == '3'
        assert fee_state['market_totals'] == {'execution_count': '1', 'volume': '2', 'notional_minor': '80', 'buyer_fees_minor': '1'}
        with urllib.request.urlopen(url + '/orders/2?participant_id=1', timeout=5) as response: fee_receipt = json.load(response)
        assert fee_receipt['cumulative_buyer_fee_minor'] == '1'
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, restored_fees = custom_run()
    try:
        assert restored_fees['accounts'] == fee_state['accounts'] and restored_fees['trades'] == fee_state['trades']
        assert len(fee_state['instance_id']) == 32 and restored_fees['instance_id'] != fee_state['instance_id']
        stale_order = urllib.request.Request(url + '/orders', json.dumps({'participant_id': 1, 'id': 9, 'side': 'BUY', 'type': 'LIMIT', 'price': 1, 'quantity': 1}).encode(),
            {'Content-Type': 'application/json', 'X-Basalt-Instance': fee_state['instance_id']}, method='POST')
        try:
            urllib.request.urlopen(stale_order, timeout=5)
            raise AssertionError('stale instance command was accepted')
        except urllib.error.HTTPError as error:
            assert error.code == 409 and json.load(error)['code'] == 'SANDBOX_INSTANCE_CHANGED'
        try:
            urllib.request.urlopen(url + '/genesis.json?instance_id=' + fee_state['instance_id'], timeout=5)
            raise AssertionError('stale instance download was accepted')
        except urllib.error.HTTPError as error:
            assert error.code == 409 and json.load(error)['code'] == 'SANDBOX_INSTANCE_CHANGED'
        with urllib.request.urlopen(url + '/genesis.json?instance_id=' + restored_fees['instance_id'], timeout=5) as response:
            assert response.status == 200
        with urllib.request.urlopen(url, timeout=5) as response: assert json.load(response)['revision'] == restored_fees['revision']
        assert restored_fees['market_totals'] == fee_state['market_totals']
        with urllib.request.urlopen(url + '/orders/2?participant_id=1', timeout=5) as response: restored_receipt = json.load(response)
        assert restored_receipt['cumulative_buyer_fee_minor'] == fee_receipt['cumulative_buyer_fee_minor']
        assert sum(a['cash'] for a in restored_fees['accounts']) == 1000
        assert sum(a['assets'] for a in restored_fees['accounts']) == 10
    finally:
        proc.terminate(); proc.wait(timeout=10)
    print('PASS: configured fees transfer to recipient and survive restart')

    custom_path = pathlib.Path(directory) / 'legacy-route-genesis.json'
    custom_checkpoint = pathlib.Path(directory) / 'legacy-route-world.bcp'
    legacy_genesis = dict(small)
    legacy_genesis['world_id'] = 'legacy/world with spaces'
    custom_path.write_text(json.dumps(legacy_genesis), encoding='utf-8')
    proc, legacy = custom_run()
    try:
        assert legacy['world_id'] == legacy_genesis['world_id']
        route = legacy['world_route_id']
        assert route == 'w-' + hashlib.sha256(legacy_genesis['world_id'].encode()).hexdigest()
        route_base = f'http://127.0.0.1:{port}/api/v1/sandbox/worlds/{route}'
        for command in ({'participant_id': 2, 'id': 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 40, 'quantity': 1},
                        {'participant_id': 1, 'id': 2, 'side': 'BUY', 'type': 'LIMIT', 'price': 40, 'quantity': 1}):
            request = urllib.request.Request(route_base + '/orders', json.dumps(command).encode(), {'Content-Type': 'application/json'}, method='POST')
            with urllib.request.urlopen(request, timeout=5) as response: assert response.status == 200
        with urllib.request.urlopen(route_base + '/orders/2?participant_id=1', timeout=5) as response:
            assert json.load(response)['world_id'] == legacy_genesis['world_id']
        with urllib.request.urlopen(route_base + '/markets/1/public', timeout=5) as response:
            public_market = json.load(response)
            assert public_market['world_id'] == legacy_genesis['world_id']
            assert public_market['revision'] == '2' and public_market['last_trade_price_minor'] == '40'
            assert public_market['executions'][0]['quantity'] == '1'
            assert 'accounts' not in public_market and 'buyer_account_id' not in public_market['executions'][0]
        with urllib.request.urlopen(route_base + '/participants/1/account', timeout=5) as response:
            participant_account = json.load(response)
            assert participant_account['revision'] == '2' and participant_account['participant_id'] == '1'
            assert participant_account['positions'][0]['quantity'] == '1'
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, recovered_legacy = custom_run()
    try:
        assert recovered_legacy['world_id'] == legacy_genesis['world_id'] and recovered_legacy['world_route_id'] == route
        assert recovered_legacy['revision'] == 2 and recovered_legacy['accounts'][0]['assets'] == 1
        with urllib.request.urlopen(route_base + '/markets/1/public', timeout=5) as response:
            recovered_market = json.load(response)
            assert recovered_market['revision'] == '2' and recovered_market['executions'] == public_market['executions']
        with urllib.request.urlopen(route_base + '/participants/1/account', timeout=5) as response:
            recovered_account = json.load(response)
            assert recovered_account['positions'] == participant_account['positions']
            assert recovered_account['cash_minor'] == participant_account['cash_minor']
        instance = recovered_legacy['instance_id']
        requests = [
            {'jsonrpc': '2.0', 'id': 1, 'method': 'initialize', 'params': {'protocolVersion': '2025-11-25'}},
            {'jsonrpc': '2.0', 'id': 2, 'method': 'tools/call', 'params': {'name': 'get_sandbox_status', 'arguments': {}}},
            {'jsonrpc': '2.0', 'id': 3, 'method': 'tools/call', 'params': {'name': 'get_sandbox_market', 'arguments': {'world_route_id': route, 'instance_id': instance, 'instrument_id': 1}}},
            {'jsonrpc': '2.0', 'id': 4, 'method': 'tools/call', 'params': {'name': 'get_sandbox_account', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1}}},
            {'jsonrpc': '2.0', 'id': 5, 'method': 'tools/call', 'params': {'name': 'get_sandbox_market', 'arguments': {'world_route_id': route, 'instance_id': ('0' if instance[0] != '0' else '1') + instance[1:], 'instrument_id': 1}}},
            {'jsonrpc': '2.0', 'id': 6, 'method': 'tools/call', 'params': {'name': 'step_sandbox', 'arguments': {'world_route_id': route, 'instance_id': instance, 'expected_revision': 2}}},
            {'jsonrpc': '2.0', 'id': 6, 'method': 'tools/call', 'params': {'name': 'step_sandbox', 'arguments': {'world_route_id': route, 'instance_id': instance, 'expected_revision': 2}}},
            {'jsonrpc': '2.0', 'id': 7, 'method': 'tools/call', 'params': {'name': 'get_sandbox_status', 'arguments': {}}},
            {'jsonrpc': '2.0', 'id': 8, 'method': 'tools/call', 'params': {'name': 'step_sandbox', 'arguments': {'world_route_id': route, 'instance_id': ('0' if instance[0] != '0' else '1') + instance[1:]}}},
            {'jsonrpc': '2.0', 'id': 9, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 3, 'instrument_id': 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 42, 'quantity': 2}}},
            {'jsonrpc': '2.0', 'id': 9, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 3, 'instrument_id': 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 42, 'quantity': 2}}},
            {'jsonrpc': '2.0', 'id': 10, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 4, 'instrument_id': 1, 'side': 'BUY', 'type': 'LIMIT', 'price': 42, 'quantity': 1}}},
            {'jsonrpc': '2.0', 'id': 11, 'method': 'tools/call', 'params': {'name': 'get_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 3}}},
            {'jsonrpc': '2.0', 'id': 12, 'method': 'tools/call', 'params': {'name': 'cancel_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 3}}},
            {'jsonrpc': '2.0', 'id': 13, 'method': 'tools/call', 'params': {'name': 'trigger_kill_switch', 'arguments': {'scope': 'account', 'target_id': 2, 'reason': 'integration test'}}},
            {'jsonrpc': '2.0', 'id': 14, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 5, 'instrument_id': 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 42, 'quantity': 1}}},
            {'jsonrpc': '2.0', 'id': 15, 'method': 'tools/call', 'params': {'name': 'cancel_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 3}}},
            {'jsonrpc': '2.0', 'id': 16, 'method': 'tools/call', 'params': {'name': 'get_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 2, 'order_id': 3}}},
            {'jsonrpc': '2.0', 'id': 17, 'method': 'tools/call', 'params': {'name': 'get_sandbox_status', 'arguments': {}}},
            {'jsonrpc': '2.0', 'id': 18, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 6, 'instrument_id': 1, 'side': 'BUY', 'type': 'LIMIT', 'price': 42, 'quantity': 100}}},
            {'jsonrpc': '2.0', 'id': 19, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 7, 'instrument_id': 1, 'side': 'SELL', 'type': 'LIMIT', 'price': 42, 'quantity': 3}}},
            {'jsonrpc': '2.0', 'id': 20, 'method': 'tools/call', 'params': {'name': 'submit_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 4, 'instrument_id': 1, 'side': 'BUY', 'type': 'LIMIT', 'price': 43, 'quantity': 1}}},
            {'jsonrpc': '2.0', 'id': 21, 'method': 'tools/call', 'params': {'name': 'get_sandbox_order', 'arguments': {'world_route_id': route, 'instance_id': instance, 'participant_id': 1, 'order_id': 3}}},
            {'jsonrpc': '2.0', 'id': 22, 'method': 'tools/call', 'params': {'name': 'step_sandbox', 'arguments': {'world_route_id': route, 'instance_id': instance, 'expected_revision': 2}}},
        ]
        mcp_env = dict(os.environ, BASALT_DATA_DIR=str(pathlib.Path(directory) / 'mcp-data'))
        mcp = subprocess.run([str(exe), '--mcp-stdio', '--mcp-sandbox-port', str(port)],
            input=''.join(json.dumps(item) + '\n' for item in requests), text=True,
            capture_output=True, timeout=20, env=mcp_env, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert mcp.returncode == 0, mcp.stderr
        replies = [json.loads(line) for line in mcp.stdout.splitlines()]
        assert len(replies) == 24
        assert replies[1]['result']['structuredContent']['instance_id'] == instance
        assert replies[2]['result']['structuredContent']['executions'] == recovered_market['executions']
        assert replies[3]['result']['structuredContent']['positions'] == recovered_account['positions']
        assert replies[4]['result']['structuredContent']['error']['code'] == 'SANDBOX_INSTANCE_CHANGED'
        assert replies[5] == replies[6] and replies[5]['result']['structuredContent']['advanced_ns'] == '1000000000'
        assert replies[7]['result']['structuredContent']['revision'] == 3
        assert replies[7]['result']['structuredContent']['virtual_time_ns'] == recovered_legacy['virtual_time_ns'] + 1000000000
        assert replies[8]['result']['structuredContent']['error']['code'] == 'SANDBOX_INSTANCE_CHANGED'
        assert replies[9] == replies[10] and not replies[9]['result']['isError']
        assert replies[11]['result']['structuredContent']['filled_quantity'] == 1
        assert replies[12]['result']['structuredContent']['cumulative_filled'] == 1
        assert replies[13]['result']['isError']
        assert not replies[14]['result']['isError']
        assert replies[15]['result']['structuredContent']['error']['code'] == 'KILL_SWITCH_ACTIVE'
        assert replies[16]['result']['structuredContent']['status'] == 'CANCELLED'
        assert replies[17]['result']['structuredContent']['current_status'] == 'CANCELLED'
        assert replies[18]['result']['structuredContent']['revision'] == 6
        assert all(item['result']['isError'] for item in replies[19:23])
        assert replies[23]['result']['structuredContent']['error']['code'] == 'REVISION_MISMATCH'
        with urllib.request.urlopen(route_base + '/status', timeout=5) as response:
            assert json.load(response)['revision'] == 6
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, after_mcp = custom_run()
    try:
        assert after_mcp['revision'] == 6 and after_mcp['accounts'][0]['cash'] == 918
        assert after_mcp['accounts'][0]['assets'] == 2 and after_mcp['accounts'][1]['assets'] == 8
        assert sum(a['cash'] for a in after_mcp['accounts']) == after_mcp['issued_cash']
        assert sum(a['assets'] for a in after_mcp['accounts']) == after_mcp['issued_assets']
        restart_requests = [
            {'jsonrpc': '2.0', 'id': 1, 'method': 'initialize', 'params': {'protocolVersion': '2025-11-25'}},
            {'jsonrpc': '2.0', 'id': 2, 'method': 'tools/call', 'params': {'name': 'cancel_sandbox_order', 'arguments': {
                'world_route_id': after_mcp['world_route_id'], 'instance_id': after_mcp['instance_id'], 'participant_id': 2, 'order_id': 3}}},
        ]
        retry = subprocess.run([str(exe), '--mcp-stdio', '--mcp-sandbox-port', str(port)],
            input=''.join(json.dumps(item) + '\n' for item in restart_requests), text=True,
            capture_output=True, timeout=20, env=mcp_env, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert retry.returncode == 0, retry.stderr
        retry_replies = [json.loads(line) for line in retry.stdout.splitlines()]
        assert len(retry_replies) == 2 and retry_replies[1]['result']['structuredContent']['status'] == 'CANCELLED'
        with urllib.request.urlopen(route_base + '/status', timeout=5) as response:
            assert json.load(response)['revision'] == 6
    finally:
        proc.terminate(); proc.wait(timeout=10)
    print('PASS: legacy world recovers MCP reads, stepping, settlement and cancellation')

    custom_path = pathlib.Path(directory) / 'large-id-genesis.json'
    custom_checkpoint = pathlib.Path(directory) / 'large-id-world.bcp'
    large_buyer, large_seller = 9007199254740993, 9007199254740994
    large_instrument, large_order = 9007199254740995, 9007199254740996
    large_genesis = dict(small, world_id='large-id-world', instrument_id=large_instrument,
                         allocations=[[large_buyer, 1000, 0], [large_seller, 0, 10]])
    custom_path.write_text(json.dumps(large_genesis), encoding='utf-8')
    proc, large_state = custom_run()
    try:
        assert large_state['instrument_id'] == str(large_instrument)
        route, instance = large_state['world_route_id'], large_state['instance_id']
        def tool_request(request_id, name, arguments):
            return {'jsonrpc': '2.0', 'id': request_id, 'method': 'tools/call', 'params': {'name': name, 'arguments': arguments}}
        common = {'world_route_id': route, 'instance_id': instance}
        sell = dict(common, participant_id=str(large_seller), order_id=str(large_order), instrument_id=str(large_instrument), side='SELL', type='LIMIT', price=40, quantity=1)
        buy = dict(common, participant_id=str(large_buyer), order_id=str(large_order + 1), instrument_id=str(large_instrument), side='BUY', type='LIMIT', price=40, quantity=1)
        large_requests = [
            {'jsonrpc': '2.0', 'id': 1, 'method': 'initialize', 'params': {'protocolVersion': '2025-11-25'}},
            tool_request(2, 'submit_sandbox_order', sell), tool_request(3, 'submit_sandbox_order', buy),
            tool_request(4, 'get_sandbox_order', dict(common, participant_id=str(large_buyer), order_id=str(large_order + 1))),
            tool_request(5, 'get_sandbox_market', dict(common, instrument_id=str(large_instrument))),
            tool_request(6, 'get_sandbox_account', dict(common, participant_id=str(large_buyer))),
        ]
        result = subprocess.run([str(exe), '--mcp-stdio', '--mcp-sandbox-port', str(port)],
            input=''.join(json.dumps(item) + '\n' for item in large_requests), text=True, capture_output=True,
            timeout=20, env=dict(os.environ, BASALT_DATA_DIR=str(pathlib.Path(directory) / 'large-id-mcp')),
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        assert result.returncode == 0, result.stderr
        large_replies = [json.loads(line)['result'] for line in result.stdout.splitlines()]
        assert len(large_replies) == 6 and all(not item.get('isError', False) for item in large_replies)
        assert large_replies[2]['structuredContent']['order_id_exact'] == str(large_order + 1)
        assert large_replies[3]['structuredContent']['participant_id_exact'] == str(large_buyer)
        assert large_replies[3]['structuredContent']['instrument_id_exact'] == str(large_instrument)
        assert large_replies[4]['structuredContent']['last_trade_price_minor'] == '40'
        assert large_replies[5]['structuredContent']['cash_minor'] == '960'
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, recovered_large = custom_run()
    try:
        assert recovered_large['revision'] == 2
        assert recovered_large['accounts'][0]['participant_id'] == str(large_buyer)
        assert recovered_large['accounts'][0]['cash'] == 960 and recovered_large['accounts'][0]['assets'] == 1
        assert sum(item['cash'] for item in recovered_large['accounts']) == recovered_large['issued_cash']
        assert sum(item['assets'] for item in recovered_large['accounts']) == recovered_large['issued_assets']
    finally:
        proc.terminate(); proc.wait(timeout=10)
    print('PASS: MCP Sandbox orders preserve identifiers above JavaScript integer precision')


    def check_default_startup():
        private_parent = pathlib.Path(directory) / 'private-parent'
        private_parent.mkdir()
        # Keep only runtime paths so provider credentials and BASALT overrides
        # cannot affect the default startup assertion.
        test_env = {key: os.environ[key] for key in ('SystemRoot', 'TMPDIR', 'TEMP', 'TMP') if key in os.environ}
        test_env['LOCALAPPDATA' if os.name == 'nt' else 'HOME'] = str(private_parent)
        def run_default():
            process = subprocess.Popen([str(exe), '--port', str(port)], env=test_env, stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            # Default startup warms 20 steps and returns a much larger snapshot
            # than the zero-warmup probes. Bound the whole wait, not the retry count.
            deadline = time.monotonic() + 45
            last_error = None
            try:
                while (remaining := deadline - time.monotonic()) > 0:
                    if process.poll() is not None:
                        raise RuntimeError(process.stderr.read().decode(errors='replace'))
                    try:
                        with urllib.request.urlopen(url, timeout=min(10, remaining)) as response:
                            return process, json.load(response)
                    except urllib.error.HTTPError as error:
                        raise RuntimeError(f'default startup returned HTTP {error.code}') from error
                    except OSError as error:
                        last_error = error
                        time.sleep(.05)
                raise RuntimeError(f'default startup timed out after 45s: {last_error}') from last_error
            except BaseException:
                if process.poll() is None:
                    process.terminate()
                process.wait(timeout=10)
                print('startup trace:', process.stderr.read().decode(errors='replace'), flush=True)
                if os.name == 'nt':
                    for keys in [(), ('PATH',), ('WINDIR',), ('PATH','WINDIR','USERPROFILE','SystemDrive')]:
                        env = dict(test_env)
                        env.update({key: os.environ[key] for key in keys if key in os.environ})
                        try:
                            probe = subprocess.run([str(exe), '--help'], env=env, timeout=4,
                                capture_output=True, creationflags=subprocess.CREATE_NO_WINDOW)
                            print('help', keys, probe.returncode, probe.stderr[:200], flush=True)
                        except subprocess.TimeoutExpired:
                            print('help timeout', keys, flush=True)
                raise
        proc, initial_default = run_default()
        try:
            assert initial_default['durable'] is True and initial_default['revision'] == 20
            private_storage = private_parent / 'BasaltGenesis'
            assert (private_storage / 'sandbox-default.bcp').is_file()
            if os.name != 'nt':
                assert (private_storage.stat().st_mode & 0o7777) == 0o700
            assert initial_default['participant_model_version'] == 10
            assert len(initial_default['accounts']) == 100
            assert len(initial_default['additional_markets']) == 11
            assert len(initial_default['companies']) == 12
            assert len(initial_default['indices']) == 3
            assert initial_default['trades'] and all(m['trades'] and m['bars'] for m in initial_default['additional_markets'])
            assert all(i['status'] == 'AVAILABLE' for i in initial_default['indices'])
            assert initial_default['additional_markets'][0]['asset_symbol'] == 'SLATE'
            assert sum(a['additional_assets'][0]['assets'] for a in initial_default['accounts']) == 10000
            assert len(initial_default['participants']) == 100
            assert {p['strategy'] for p in initial_default['participants']} == {
                'NOISE', 'VALUE', 'MARKET_MAKER', 'MOMENTUM', 'MEAN_REVERSION', 'LIQUIDITY_TAKER'}
            platform_url = url.split('/sandbox/', 1)[0]
            with urllib.request.urlopen(platform_url + '/market/watch', timeout=5) as response:
                paper_markets = json.load(response)['instruments']
            assert paper_markets and all(market['source'] in (None, 'SYNTHETIC') for market in paper_markets)
            with urllib.request.urlopen(platform_url + '/portfolio/1', timeout=5) as response:
                paper_portfolio = json.load(response)
            for _ in range(20):
                request = urllib.request.Request(url + '/step', b'{}', {'Content-Type':'application/json'}, method='POST')
                with urllib.request.urlopen(request, timeout=5) as response: assert response.status == 200
            with urllib.request.urlopen(url, timeout=5) as response: before_manual = json.load(response)
            assert before_manual['additional_markets'][0]['trades']
            assert any(p['instrument_id'] == 9002 for p in before_manual['participants'])
            seller = next(account for account in before_manual['accounts'] if account['participant_id'] == 2)
            position = seller['additional_assets'][0]
            unavailable_quantity = position['assets'] - position['reserved_assets'] + 1
            try:
                post({'participant_id': 2, 'id': 3, 'instrument_id': 9002, 'side': 'SELL',
                      'type': 'LIMIT', 'price': 50, 'quantity': unavailable_quantity})
                raise AssertionError('default world accepted an order without available inventory')
            except urllib.error.HTTPError as error:
                assert error.code == 400 and json.load(error)['code'] == 'ORDER_REJECTED'
            with urllib.request.urlopen(url, timeout=5) as response:
                assert json.load(response) == before_manual
            post({'participant_id':2,'id':1,'instrument_id':9002,'side':'SELL','type':'LIMIT','price':50,'quantity':4})
            post({'participant_id':1,'id':2,'instrument_id':9002,'side':'BUY','type':'LIMIT','price':50,'quantity':4})
            with urllib.request.urlopen(url, timeout=5) as response: before_restart = json.load(response)
            prior_trade = before_manual['additional_markets'][0]['trades'][-1]['trade_id']
            slate_trades = before_restart['additional_markets'][0]['trades']
            manual_trades = [trade for trade in slate_trades if trade['trade_id'] > prior_trade]
            assert manual_trades and all(trade['buy_order_id'] == 2 or trade['sell_order_id'] == 1 for trade in manual_trades)
            cash_change, slate_change = Counter(), Counter()
            for trade in manual_trades:
                buyer, seller = trade['buyer_account_id'], trade['seller_account_id']
                quantity = trade['quantity']
                assert buyer != seller and int(trade['buyer_fee_minor']) == 0
                cash_change[buyer] -= trade['price'] * quantity
                cash_change[seller] += trade['price'] * quantity
                slate_change[buyer] += quantity
                slate_change[seller] -= quantity
            previous_accounts = {account['participant_id']: account for account in before_manual['accounts']}
            for account in before_restart['accounts']:
                participant = account['participant_id']
                previous = previous_accounts[participant]
                assert account['cash'] - previous['cash'] == cash_change[str(participant)], participant
                assert account['additional_assets'][0]['assets'] - previous['additional_assets'][0]['assets'] == slate_change[str(participant)], participant
            slate_company = next(item for item in before_restart['companies'] if item['instrument_id'] == 9002)
            slate_price = slate_trades[-1]['price']
            with urllib.request.urlopen(url + f"/companies/{slate_company['company_id']}", timeout=5) as response:
                company_observation = json.load(response)
            assert company_observation['revision'] == str(before_restart['revision'])
            assert company_observation['last_trade_price_minor'] == str(slate_price)
            assert int(company_observation['market_cap_minor']) == slate_price * int(company_observation['outstanding_shares'])
            with urllib.request.urlopen(platform_url + '/portfolio/1', timeout=5) as response:
                assert json.load(response) == paper_portfolio
            with urllib.request.urlopen(platform_url + '/market/watch', timeout=5) as response:
                assert json.load(response)['instruments'] == paper_markets
            with urllib.request.urlopen(url + '/markets/9002/executions?limit=100', timeout=5) as response:
                before_history = json.load(response)
                assert before_history['executions'] and before_history['revision'] == '42'
            with urllib.request.urlopen(url + '/markets/9002/executions?order=desc&limit=2', timeout=5) as response:
                before_reverse = json.load(response)
                assert before_reverse['executions']
            assert before_restart['trades']
            assert before_restart['additional_markets'][0]['trades']
            assert sum(a['additional_assets'][0]['assets'] for a in before_restart['accounts']) == 10000
            assert sum(account['cash'] for account in before_restart['accounts']) == before_restart['issued_cash']
            assert sum(account['assets'] for account in before_restart['accounts']) == before_restart['issued_assets']
            registry_url = url.rsplit('/worlds/', 1)[0] + '/worlds'
            transient_id = 'v-' + before_restart['instance_id'] + '-integration'
            transient_genesis = dict(small, world_id=transient_id)
            create = urllib.request.Request(registry_url, json.dumps({'storage':'VOLATILE', 'genesis':transient_genesis}).encode(),
                {'Content-Type':'application/json', 'X-Basalt-Instance':before_restart['instance_id']}, method='POST')
            with urllib.request.urlopen(create, timeout=5) as response:
                assert response.status == 201 and not json.load(response)['durable']
            transient_url = registry_url + '/' + transient_id
            for order in ({'participant_id':2,'id':1,'side':'SELL','type':'LIMIT','price':50,'quantity':2},
                          {'participant_id':1,'id':2,'side':'BUY','type':'LIMIT','price':50,'quantity':2}):
                request = urllib.request.Request(transient_url + '/orders', json.dumps(order).encode(), {'Content-Type':'application/json'}, method='POST')
                with urllib.request.urlopen(request, timeout=5) as response: assert response.status == 200
            with urllib.request.urlopen(transient_url, timeout=5) as response:
                transient = json.load(response)
                assert transient['revision'] == 2 and transient['accounts'][0]['cash'] == 900
            with urllib.request.urlopen(transient_url + '/integrity', timeout=5) as response:
                integrity = json.load(response)
                assert integrity['ledger_ok'] and integrity['exchange_ok']
            with urllib.request.urlopen(transient_url + '/orders/2?participant_id=1', timeout=5) as response:
                assert json.load(response)['current_status'] == 'FILLED'
            with urllib.request.urlopen(transient_url + '/genesis.json', timeout=5) as response:
                assert json.load(response)['world_id'] == transient_id
            advance = urllib.request.Request(transient_url + '/step', b'{}', {'Content-Type':'application/json'}, method='POST')
            with urllib.request.urlopen(advance, timeout=5) as response: assert response.status == 200
            with urllib.request.urlopen(transient_url + '/status', timeout=5) as response:
                assert json.load(response)['revision'] == 3
            compact = urllib.request.Request(url + '/checkpoint/compact', b'{}', {'Content-Type':'application/json'}, method='POST')
            with urllib.request.urlopen(compact, timeout=20) as response:
                assert json.load(response)['compacted'] is True
        finally:
            proc.terminate(); proc.wait(timeout=10)
        proc, restored_default = run_default()
        try:
            assert restored_default['durable'] is True and restored_default['revision'] == 42
            assert restored_default['virtual_time_ns'] == 40000000001
            assert restored_default['accounts'] == before_restart['accounts']
            assert restored_default['trades'] == before_restart['trades']
            assert restored_default['additional_markets'] == before_restart['additional_markets']
            with urllib.request.urlopen(url + '/markets/9002/executions?limit=100', timeout=5) as response:
                restored_history = json.load(response)
                assert restored_history['executions'] == before_history['executions']
                assert restored_history['next_after'] == before_history['next_after']
                assert restored_history['revision'] == '42' and not restored_history['storage_uncertain']
            with urllib.request.urlopen(url + '/markets/9002/executions?order=desc&limit=2', timeout=5) as response:
                restored_reverse = json.load(response)
                assert restored_reverse['executions'] == before_reverse['executions']
                assert restored_reverse['next_before'] == before_reverse['next_before']
            assert restored_default['indices'] == before_restart['indices']
            try:
                urllib.request.urlopen(transient_url, timeout=5)
                raise AssertionError('volatile world survived restart')
            except urllib.error.HTTPError as error:
                assert error.code == 404
            company = restored_default['companies'][0]
            company_requests = [
                {'jsonrpc': '2.0', 'id': 1, 'method': 'initialize', 'params': {'protocolVersion': '2025-11-25'}},
                {'jsonrpc': '2.0', 'id': 2, 'method': 'tools/call', 'params': {'name': 'get_sandbox_company', 'arguments': {
                    'world_route_id': restored_default['world_route_id'], 'instance_id': restored_default['instance_id'],
                    'company_id': company['company_id']}}},
                {'jsonrpc': '2.0', 'id': 3, 'method': 'tools/call', 'params': {'name': 'get_sandbox_catalog', 'arguments': {
                    'world_route_id': restored_default['world_route_id'], 'instance_id': restored_default['instance_id']}}},
                {'jsonrpc': '2.0', 'id': 4, 'method': 'tools/call', 'params': {'name': 'list_sandbox_participants', 'arguments': {
                    'world_route_id': restored_default['world_route_id'], 'instance_id': restored_default['instance_id'], 'limit': 1}}},
                {'jsonrpc': '2.0', 'id': 5, 'method': 'tools/call', 'params': {'name': 'list_sandbox_participants', 'arguments': {
                    'world_route_id': restored_default['world_route_id'], 'instance_id': restored_default['instance_id'],
                    'after': str(restored_default['accounts'][0]['participant_id']), 'limit': 1}}},
                {'jsonrpc': '2.0', 'id': 6, 'method': 'tools/call', 'params': {'name': 'get_sandbox_events', 'arguments': {
                    'world_route_id': restored_default['world_route_id'], 'instance_id': restored_default['instance_id']}}},
            ]
            company_mcp = subprocess.run([str(exe), '--mcp-stdio', '--mcp-sandbox-port', str(port)],
                input=''.join(json.dumps(item) + '\n' for item in company_requests), text=True, capture_output=True,
                timeout=20, env=dict(os.environ, BASALT_DATA_DIR=str(pathlib.Path(directory) / 'company-mcp')),
                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            assert company_mcp.returncode == 0, company_mcp.stderr
            company_response = json.loads(company_mcp.stdout.splitlines()[1])['result']['structuredContent']
            assert company_response['company_id'] == str(company['company_id'])
            assert company_response['market_cap_minor'] == company['market_cap_minor']
            assert company_response['last_trade_price_minor'] == str(company['last_trade_price'])
            catalog_response = json.loads(company_mcp.stdout.splitlines()[2])['result']['structuredContent']
            assert len(catalog_response['companies']) == len(restored_default['companies'])
            assert any(item['company_id'] == str(company['company_id']) for item in catalog_response['companies'])
            participant_page = json.loads(company_mcp.stdout.splitlines()[3])['result']['structuredContent']
            assert participant_page['participants'][0]['participant_id'] == str(restored_default['accounts'][0]['participant_id'])
            assert participant_page['next_after'] == participant_page['participants'][0]['participant_id']
            assert participant_page['participants'][0]['strategy'] in {'NOISE', 'VALUE', 'MARKET_MAKER', 'MOMENTUM', 'MEAN_REVERSION', 'LIQUIDITY_TAKER'}
            second_page = json.loads(company_mcp.stdout.splitlines()[4])['result']['structuredContent']
            assert second_page['participants'][0]['participant_id'] == str(restored_default['accounts'][1]['participant_id'])
            event_response = json.loads(company_mcp.stdout.splitlines()[5])['result']['structuredContent']
            assert len(event_response['events']) == len(restored_default['events'])
            assert [item['status'] for item in event_response['events']] == [item['status'] for item in restored_default['events']]

            def clock_status():
                with urllib.request.urlopen(url + '/status', timeout=5) as response:
                    return json.load(response)

            def clock_command(action, payload):
                request = urllib.request.Request(url + '/' + action, json.dumps(payload).encode(),
                    {'Content-Type': 'application/json', 'X-Basalt-Instance': restored_default['instance_id']}, method='POST')
                with urllib.request.urlopen(request, timeout=10) as response:
                    return json.load(response)

            assert clock_status()['clock_mode'] == 'PAUSED'
            assert clock_command('play', {'speed': 10})['clock_mode'] == 'RUNNING'
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                running = clock_status()
                if running['revision'] > restored_default['revision']:
                    break
                time.sleep(.05)
            else:
                raise AssertionError('playing did not advance the default world')
            assert running['clock_mode'] == 'RUNNING' and running['speed'] == 10
            assert int(running['virtual_time_ns']) > int(restored_default['virtual_time_ns'])

            assert clock_command('pause', {})['clock_mode'] == 'PAUSED'
            paused = clock_status()
            time.sleep(.35)  # More than three scheduled intervals at 10×.
            idle = clock_status()
            assert idle['clock_mode'] == 'PAUSED'
            assert idle['revision'] == paused['revision']
            assert idle['virtual_time_ns'] == paused['virtual_time_ns']

            assert clock_command('step', {'expected_revision': paused['revision']})['advanced_ns'] == 1_000_000_000
            stepped = clock_status()
            assert stepped['clock_mode'] == 'PAUSED'
            assert stepped['revision'] == paused['revision'] + 1
            assert int(stepped['virtual_time_ns']) == int(paused['virtual_time_ns']) + 1_000_000_000
            with urllib.request.urlopen(url + '/integrity', timeout=5) as response:
                health = json.load(response)
            assert health['revision'] == stepped['revision']
            assert health['ledger_ok'] and health['exchange_ok']
        finally:
            proc.terminate(); proc.wait(timeout=10)
        proc, resumed = run_default()
        try:
            assert resumed['clock_mode'] == 'PAUSED'
            assert resumed['revision'] == stepped['revision']
            assert int(resumed['virtual_time_ns']) == int(stepped['virtual_time_ns'])
        finally:
            proc.terminate(); proc.wait(timeout=10)
        print('PASS: default private Sandbox survives actual server restart')
        print('PASS: credential-free default startup and isolation from the paper portfolio and market data')
        print('PASS: default-world inventory rejection, bilateral ledger settlement, and company valuation')
        print('PASS: paced clock advances, pauses, steps once, and persists across restart')

    check_default_startup()
