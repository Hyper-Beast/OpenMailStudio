"""Race two synthetic conversions and recover after two process exits. Requires psutil."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import psutil


build = Path(sys.argv[1]).resolve()
exe = build / 'Release/openmailstudio-workspace.exe'
builder = build / 'tests/Release/cli_fixture_builder.exe'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').digest()


def command(source, output, resume):
    return [exe, '--events-json', *(['--resume'] if resume else []), source, output]


def convert(source, output, resume=False):
    proc = subprocess.run(command(source, output, resume), capture_output=True, timeout=180)
    last = json.loads(proc.stdout.splitlines()[-1])
    assert proc.returncode == last['exit_code'] == 0 and last['status'] == 'complete'
    assert last['event'] == 'result'
    assert last['report'] == json.loads(Path(str(output) + '.report.json').read_bytes())
    return last


def interrupt(source, output, resume):
    journal = Path(str(output) + '.work') / 'journal.bin'
    size = journal.stat().st_size if resume else 0
    with subprocess.Popen(command(source, output, resume), stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL) as proc:
        try:
            deadline = time.monotonic() + 60
            while not journal.exists() or journal.stat().st_size <= size + 8192:
                assert proc.poll() is None and time.monotonic() < deadline
                time.sleep(.002)
            # Pause only our own child while it holds the staging lock.
            owner = psutil.Process(proc.pid)
            owner.suspend()
            try:
                before = journal.stat()
                rival = subprocess.run(command(source, output, True), capture_output=True, timeout=15)
                last = json.loads(rival.stdout.splitlines()[-1])
                assert last['event'] == 'result' and last['status'] == 'failed'
                assert last['exit_code'] == rival.returncode == 1
                after = journal.stat()
                assert (before.st_size, before.st_mtime_ns) == (after.st_size, after.st_mtime_ns)
            finally:
                if owner.is_running():
                    owner.resume()
            proc.kill()
            proc.wait(timeout=10)
        finally:
            if proc.poll() is None:
                proc.kill()
    assert not output.exists()


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    source, output, control = (root / (s + '.pst') for s in ('input', 'interrupted', 'control'))
    subprocess.run([builder, source, '--center', '2000'], check=True, stdout=subprocess.DEVNULL)
    original = digest(source)
    interrupt(source, output, False)
    interrupt(source, output, True)
    recovered = convert(source, output, True)
    convert(source, control)
    assert digest(output) == digest(control)
    assert convert(source, output, True) == recovered
    assert digest(output) == digest(control) and digest(source) == original
    print('Competing resume rejected twice, recovered PST identical, repeated resume unchanged')
