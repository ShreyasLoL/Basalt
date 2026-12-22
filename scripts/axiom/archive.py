"""Local research artifacts. Every attempt is immutable after publication."""
import gzip
import hashlib
import json
import os
import stat
import tempfile
from dataclasses import dataclass
from pathlib import Path

from .config import require

MAX_TRACE = 128 * 1024**2


def canonical(data):
    return json.dumps(data, sort_keys=True, separators=(',', ':'), allow_nan=False).encode()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def file_hash(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def regular(path, limit):
    st = path.lstat()
    require(stat.S_ISREG(st.st_mode) and st.st_size <= limit and st.st_nlink == 1,
            'invalid or oversized artifact ' + path.name)
    return path


def directory(path):
    require(path.is_dir() and not path.is_symlink() and not getattr(path, 'is_junction', lambda: False)(),
            'expected dedicated research directory')
    return path


def read(path, limit=5*1024**2):
    raw = regular(path, limit).read_bytes()
    value = json.loads(raw)
    require(raw == canonical(value), 'noncanonical or duplicate fields in ' + path.name)
    return value


def publish(path, value):
    # Only called on new files in a uniquely claimed directory.
    require(not path.exists() and not path.is_symlink(), 'artifact already exists')
    tmp_path = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
            tmp_path = f.name
            f.write(canonical(value))
            f.flush()
            os.fsync(f.fileno())
        # Never replace a concurrent writer's result after a stale existence check.
        if os.name == 'nt':
            os.rename(tmp_path, path)
            tmp_path = None
        else:
            os.link(tmp_path, path)
            os.unlink(tmp_path)
            tmp_path = None
    finally:
        if tmp_path is not None:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass


def rows(path):
    total = 0
    with gzip.open(regular(path, MAX_TRACE + 1024**2), 'rb') as f:
        while True:
            line = f.readline(8 * 1024**2 + 1)
            if not line:
                break
            total += len(line)
            require(total <= MAX_TRACE and line.endswith(b'\n'), 'trace exceeds budget or incomplete row')
            yield json.loads(line)


def genesis_digest(g):
    # Native canonical Genesis uses literal UTF-8. Artifact JSON uses ASCII escapes.
    raw = json.dumps(g, sort_keys=True, ensure_ascii=False, separators=(',', ':'), allow_nan=False)
    return digest(raw.encode())


@dataclass(frozen=True)
class Inspection:
    status: str
    # Completed slot, or the next slot to claim when resuming.
    number: int
    marker: dict | None = None
    completed: Path | None = None
    genesis: dict | None = None


def verify(attempt, expected, job):
    directory(attempt)
    m = read(attempt/'run.json')
    require(type(m) is dict and type(m['schema']) is int and m['schema'] == 1 and
            m['identity'] == expected and canonical(m['job']) == canonical(job),
            'incompatible run identity')
    require(isinstance(m['source']['revision'], str) and type(m['source']['dirty']) is bool and
            type(m['wall_ms']) in (int,float) and m['wall_ms'] >= 0, 'invalid provenance')
    require(m['status'] in ('complete','failed'), 'unexpected status')
    g = None
    if m['status'] == 'complete':
        for file in ('genesis.json', 'trace.gz'):
            path = regular(attempt/file, MAX_TRACE + 1024**2)
            require(file_hash(path) == m['hashes'][file], 'digest mismatch: ' + file)
        g = read(attempt/'genesis.json')
        require(m['exit_code'] == 0 and g['seed'] == job['seed'] and
                m['worker']['genesis_sha256'] == genesis_digest(g) and
                m['worker']['steps'] == m['result']['step'] == job['config']['steps'] and
                m['worker']['sample'] == job['config']['sample'] and
                m['compressed_bytes'] == (attempt/'trace.gz').stat().st_size,
                'inconsistent run metadata')
    else:
        require('result' not in m and 'hashes' not in m and isinstance(m['error'], str)
                and 0 < len(m['error']) <= 640, 'inconsistent failure marker')
    return m, g


def inspect(root, collection, index, job):
    expected = identity(collection, index, job)
    folder = root/f'{index:04d}'
    if not folder.exists() and not folder.is_symlink():
        return Inspection('pending', 0)
    directory(folder)
    result = Inspection('interrupted', 0)
    indices = set()
    for entry in folder.iterdir():
        require(entry.name in {str(i) for i in range(32)}, 'unexpected attempt identifier')
        indices.add(int(entry.name))
    require(indices == set(range(len(indices))), 'missing intermediate attempt')
    for i in range(32):
        attempt = folder/str(i)
        if i not in indices:
            return result
        directory(attempt)
        marker = attempt/'run.json'
        if marker.exists() or marker.is_symlink():
            m, g = verify(attempt, expected, job)
            if m['status'] == 'complete':
                require(i+1 == len(indices), 'duplicate completed job')
                return Inspection('complete', i, m, attempt, g)
            result = Inspection('failed', i+1, m)
        else:
            result = Inspection('interrupted', i+1)
    raise ValueError('attempt budget exhausted')


def identity(collection, index, job):
    return digest(canonical([collection,index,job]))
