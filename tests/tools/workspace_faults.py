"""Exercise a stalled and an exited reader owned by this test driver only."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import psutil
from multi_workspace import Workspace


def child(host, exe):
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        for process in host.children():
            if Path(process.exe()).samefile(exe):
                return process
        time.sleep(.01)
    raise TimeoutError('test reader did not start')


build = Path(sys.argv[1]).resolve()
exe = build / 'Release/openmailstudio-workspace.exe'
tools = build / 'tests/Release'
with tempfile.TemporaryDirectory() as tmp:
    paths = [str(Path(tmp) / ('same.' + ext)) for ext in ('pst', 'ost')]
    for i, path in enumerate(paths):
        subprocess.run([tools / 'cli_fixture_builder.exe', path, '--archive', str(i+2)], check=True)
    w = Workspace(tools / 'workspace_driver.exe', exe)
    host = psutil.Process(w.p.pid)
    try:
        w.call('add',paths=paths)
        ids = [s['id'] for s in w.drain()['sources']]
        w.call('query', kind='mail', scope=ids, query='Recovery')
        child(host, exe).kill()
        r = w.drain()
        assert r['partial'] and r['sources'][0]['error']=='worker_failed' and r['matches']==3, r
        w.call('retry',source=ids[0])
        assert w.drain()['matches']==5
        old = w.call('query', kind='mail', scope=ids, query='Recovery')
        reader = child(host, exe)
        reader.suspend()
        try:
            assert w.call('drain',ms=150)['busy']
            w.call('query', kind='mail', scope=ids[1:], query='Recovery')
        finally:
            if reader.is_running():
                reader.resume()
        w.call('stop',job=old['job'],expect=False)
        assert w.drain()['matches']==3 and not host.children()
        print('Worker exit, retry, stalled reader replacement and stale cancel OK')
    finally:
        w.close()
