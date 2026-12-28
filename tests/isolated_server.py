"""Run the built HTTP server with a disposable working directory and loopback port."""
from contextlib import contextmanager
import socket
import subprocess
import tempfile
import time
import urllib.request


@contextmanager
def isolated_server(exe):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        port = sock.getsockname()[1]
    origin = f"http://127.0.0.1:{port}"
    with tempfile.TemporaryDirectory(prefix="basalt-http-") as directory:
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
