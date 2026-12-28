"""Check cancellation and restart of local synthetic archive jobs with a stalled reader."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import time

import psutil

from mcp_test import Client, hold_queue, run


def paused_archive(client, target, writing):
    owner = psutil.Process(client.p.pid)
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        if not writing or any(target.glob('*.pst.work/journal.bin')):
            for child in owner.children():
                try:
                    if Path(child.exe()).samefile(exe) and '--archive-worker' in child.cmdline():
                        child.suspend()
                        return child
                except psutil.NoSuchProcess:
                    pass
        time.sleep(.002)
    raise TimeoutError('did not reach expected archive phase')


def interrupt(root, source, writing, disconnect):
    phase = 'execute' if writing else 'preview'
    case = phase + ('-eof' if disconnect else '-cancel')
    target = root / case
    target.mkdir()
    args = dict(source=str(source), output=str(target / 'split.pst'), mode='month', requestId=case)
    with Client(exe) as other, Client(exe) as client:
        with hold_queue():
            job = client.call('split_pst', **args)
            assert job['status'] == 'queued'
        child = paused_archive(client, target, writing)
        try:
            next_job = other.call('find_mailboxes', path=str(root))
            assert next_job['status'] == 'queued'
            start = time.monotonic()
            if disconnect:
                client.p.stdin.close()
            else:
                assert client.call('cancel_job', jobId=job['jobId'])['status'] == 'cancelling'
            while other.call('get_job_status', jobId=next_job['jobId'])['status'] != 'succeeded':
                if time.monotonic() - start > 10:
                    raise TimeoutError(case + ': stalled archive still owns the queue')
                time.sleep(.05)
            child.wait(timeout=3)
            if disconnect:
                assert client.p.wait(timeout=5) == 0
            else:
                result = client.wait(**job)
                if writing:
                    assert result['status'] == 'failed' and result['error'] == 'reconcile_output', result
                else:
                    assert result['status'] == 'cancelled', result
                assert client.call('split_pst', **args) == result
            print('Released queue', case, round(time.monotonic() - start, 3), 'seconds')
        finally:
            if child.is_running():
                child.resume()
        other.call('split_pst', err='reconcile_output', **args)
        if not writing:
            assert not list(target.iterdir())
            return
        assert not list(target.glob('*.pst')) and list(target.glob('*.pst.work'))
        retry = dict(args, resume=True, requestId=case + '-retry')
        result = run(other, 'split_pst', **retry)
        assert result['saved'] == count and len(result['outputs']) == result['completed']
        for path in map(Path, result['outputs']):
            expected = root / 'control' / path.name
            for suffix in ('', '.items.jsonl'):
                assert Path(str(path) + suffix).read_bytes() == Path(str(expected) + suffix).read_bytes()
        assert other.call('split_pst', **retry) == result
        print('Restored split volumes and ledgers match control', case, result['completed'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--phase', choices=('preview', 'execute'))
    args = parser.parse_args()
    build = args.build.resolve()
    exe = build / 'Release/openmailstudio-workspace.exe'
    builder = build / 'tests/Release/cli_fixture_builder.exe'
    with tempfile.TemporaryDirectory(prefix='OpenMailStudio-stalled-') as tmp:
        root = Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
        source = root / 'input.pst'
        count = 550
        subprocess.run([builder, source, '--center', str(count)], check=True,
                       stdout=subprocess.DEVNULL)
        before = hashlib.sha256(source.read_bytes()).digest()
        if args.phase != 'preview':
            (root / 'control').mkdir()
            with Client(exe) as baseline:
                control = run(baseline, 'split_pst', source=str(source), mode='month',
                              output=str(root / 'control/split.pst'), requestId='control')
                assert control['saved'] == count
        for writing in (False, True):
            if args.phase and writing != (args.phase == 'execute'):
                continue
            for disconnect in (False, True):
                interrupt(root, source, writing, disconnect)
        assert before == hashlib.sha256(source.read_bytes()).digest()
