"""Windows preview of four --dense-archive 200000 copies. --write also merges and resumes."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

import win32api
import win32con
import win32process


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def check(exe, sample, root, write=False):
    original = digest(sample)
    sources = []
    for i in range(4):
        folder = root / str(i)
        folder.mkdir()
        sources.append(shutil.copyfile(sample, folder / 'same.pst'))
    target = root / 'out.pst'
    request = dict(action='preview', options=dict(mode='merge'),
                   paths=list(map(str, sources)), output=str(target))
    result = invoke(exe, request)
    assert not target.exists()
    if write:
        request.update(action='execute', digest=result['digest'], destinationId=result['destinationId'])
        done = invoke(exe, request)
        assert done['completed'] == 1 and done['results'][0]['written'] == 800000
        assert [s['written'] for s in done['outcomes']] == [200000] * 4
        assert all(not s['failed'] and not s['remaining'] for s in done['outcomes'])
        stamp = target.stat().st_mtime_ns, digest(target)
        print('output', target.stat().st_size, stamp[1], flush=True)
        resumed = invoke(exe, dict(request, resume=True))
        assert resumed['results'] == done['results']
        assert stamp == (target.stat().st_mtime_ns, digest(target))
    assert not list(root.glob('scratch-pages-*'))
    assert all(digest(src) == original for src in sources)
    print('source unchanged', original, flush=True)


def invoke(exe, request):
    start = time.perf_counter()
    with subprocess.Popen([exe, '--archive-worker'], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as worker:
        handle = win32api.OpenProcess(win32con.PROCESS_QUERY_INFORMATION |
                                     win32con.PROCESS_VM_READ, False, worker.pid)
        try:
            output = worker.communicate((json.dumps(request)+'\n').encode(), timeout=7200)[0]
            info = win32process.GetProcessMemoryInfo(handle)
        finally:
            handle.Close()
    elapsed = time.perf_counter() - start
    result = json.loads(output.splitlines()[-1])
    print(json.dumps(dict(action=request['action'], resume=request.get('resume', False),
                          seconds=elapsed, peak_commit=info['PeakPagefileUsage'],
                          peak_working_set=info['PeakWorkingSetSize'],
                          **{key: result.get(key) for key in ('activePeak', 'activeNow', 'selected',
                              'planPeak', 'planSpilled', 'space', 'error', 'detail', 'completed')})), flush=True)
    assert worker.returncode == result['exit'] == 0, result.get('error')
    assert [src['items'] for src in result['sources']] == [200000] * 4
    assert result['selected'] == 800000 and result['duplicates'] == 0
    assert result['activePeak'] == 1 and result['activeNow'] == 0
    assert int(result['planPeak']) <= 32 << 20 and int(result['planSpilled']) > 0
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe')
    parser.add_argument('sample', type=Path)
    parser.add_argument('--write', action='store_true')
    parser.add_argument('--keep', type=Path)
    args = parser.parse_args()
    if args.keep:
        args.keep.mkdir()
        check(args.exe, args.sample, args.keep.resolve(), args.write)
    else:
        with tempfile.TemporaryDirectory(dir='build') as temporary:
            check(args.exe, args.sample, Path(temporary).resolve(), args.write)
