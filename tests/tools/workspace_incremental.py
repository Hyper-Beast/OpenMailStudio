"""Measure retained metadata after each worker exits. PYTHONPATH=tests and psutil."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from time import perf_counter

import psutil
from multi_workspace import Workspace


build = Path(sys.argv[1]).resolve()
tools = build / 'tests/Release'
with tempfile.TemporaryDirectory() as tmp:
    w = Workspace(tools / 'workspace_driver.exe', build / 'Release/openmailstudio-workspace.exe')
    host = psutil.Process(w.p.pid)
    try:
        w.call('list')
        idle = host.memory_info().private
        for count in range(1, 11):
            path = Path(tmp) / f'{count}.pst'
            subprocess.run([tools / 'cli_fixture_builder.exe', path, '--center', '2000'],
                           stdout=subprocess.DEVNULL, check=True)
            start = perf_counter()
            w.call('add', paths=[str(path)], extend=count > 1)
            if count == 1:
                first = w.drain()['sources'][0]['id']
                w.call('query', scope=[first], kind='attachments', filter={}, sort='date')
            result = w.drain()
            elapsed = perf_counter() - start
            assert not result['partial'] and not host.children()
            assert result['matches'] == 2000 * count, result['matches']
            opens = [s['opens'] for s in result['sources']]
            assert opens == [2] + [1] * (count - 1)
            if count == 1:
                w.call('select', source=first, ref=result['rows'][0]['ref'], checked=True)
            else:
                assert result['selected'] == 1
            print(json.dumps(dict(sources=count, matches=result['matches'], opens=opens,
                                  scratch=result['scratch'], idle=idle, seconds=elapsed,
                                  retained=host.memory_info().private-idle)), flush=True)
        for key in ('size', 'source', 'sender', 'title', 'date'):
            ordered = w.call('sort', sort=key, descending=True)
            assert ordered['selected'] == 1 and not ordered['busy']
            assert [s['opens'] for s in ordered['sources']] == opens
        start = perf_counter()
        ids = [s['id'] for s in ordered['sources']]
        repeated = w.call('query', scope=ids, kind='attachments', filter={}, sort='date',
                          descending=True, reuse=True)
        assert not repeated['busy'] and repeated['matches'] == result['matches']
        assert [s['opens'] for s in repeated['sources']] == opens
        print('repeat_ms', (perf_counter() - start) * 1000)
        for source in ids:
            closed = w.call('close', source=source)
        assert not closed['scratch'] and not closed['sources'] and not host.children()
        print('closed_scratch', closed['scratch'])
    finally:
        w.close()
