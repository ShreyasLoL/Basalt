import json, pathlib, socket, subprocess, tempfile, time, urllib.request
exe = pathlib.Path('build-genesis/basalt_server.exe').resolve()
with tempfile.TemporaryDirectory(prefix='basalt-startup-') as directory:
    checkpoint = str(pathlib.Path(directory) / 'world.bcp')
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0)); port = probe.getsockname()[1]
    url = f'http://127.0.0.1:{port}/api/v1/sandbox/worlds/sandbox-default'
    def run():
        proc = subprocess.Popen([str(exe), '--port', str(port), '--sandbox-checkpoint', checkpoint], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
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
        assert initial['durable'] is True and initial['revision'] == 0
        post({'participant_id':2,'id':1,'side':'SELL','type':'LIMIT','price':50,'quantity':4})
        post({'participant_id':1,'id':2,'side':'BUY','type':'LIMIT','price':60,'quantity':4})
    finally:
        proc.terminate(); proc.wait(timeout=10)
    proc, restored = run()
    try:
        assert restored['revision'] == 2 and len(restored['trades']) == 1
        assert restored['accounts'][0]['cash'] == 999800 and restored['accounts'][1]['cash'] == 200
    finally:
        proc.terminate(); proc.wait(timeout=10)
    print('PASS: durable HTTP trade survives actual server restart')

