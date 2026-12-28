"""Interrupt only the private readers of these synthetic clients. PYTHONPATH=tests and psutil."""
from pathlib import Path
import os
import sqlite3
import subprocess
import sys
import tempfile
import time

import psutil

from mcp_test import Client, hold_queue, run


build = Path(sys.argv[1]).resolve()
exe = build / 'Release/openmailstudio-workspace.exe'
builder = build / 'tests/Release/cli_fixture_builder.exe'


def busy_reader(client, job, minimum, limit):
    parent = psutil.Process(client.p.pid)
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        status = client.call('get_job_status', jobId=job['jobId'])
        assert status['status'] in ('queued', 'running'), status
        if minimum <= status['processed'] < limit:
            for child in parent.children():
                if Path(child.exe()).samefile(exe) and '--browse-worker' in child.cmdline():
                    return child
        time.sleep(.002)
    raise TimeoutError('test reader did not reach the requested page')


def query_fault(client, main, other):
    with hold_queue():
        job = client.call('search_messages', sources=[main, other], view='count')
    busy_reader(client, job, 64, 1500).kill()
    result = client.wait(**job)
    assert result['status'] == result['coverage'] == 'partial'
    failed, good = result['perSource']
    assert failed['error'] == 'worker_failed' and failed['count'] == 0, failed
    assert good['count'] == result['total'] == 19
    page = run(client, 'get_results', 'partial', resultId=result['resultId'], pageSize=100)
    assert len(page['rows']) == 19 and all(row['sourceIndex'] == 1 for row in page['rows'])
    assert run(client, 'search_messages', sources=[main], view='count')['total'] == 2000


def export_fault(client, main, other, root, kind):
    hits = run(client, 'search_' + kind, sources=[main, other], view='count')
    assert [s['count'] for s in hits['perSource']] == [2000, 19]
    args = dict(resultId=hits['resultId'], directory=str(root / kind), requestId=kind, waitMs=0)
    if kind == 'messages':
        args['format'] = 'eml'
    job = client.call('export_' + kind, **args)
    # Opaque source IDs determine export order. At 21..1499 only the
    # 2000-item mailbox can be active, even if the 19-item one ran first.
    busy_reader(client, job, 21, 1500).kill()
    result = client.wait(**job)
    assert result['status'] == 'partial' and 21 <= result['saved'] < hits['total']
    uncertain = result.get('exportError') == 'reconcile_output'
    if uncertain:
        # A forced exit can land inside the last rename, after all the reads
        # for that message have succeeded. Only acknowledged files are saved.
        assert kind == 'messages' and result['remaining'] > 0
        assert result['processed'] == result['saved'] and not result['failures']
        assert result['selected'] == result['saved'] + result['remaining']
        assert result['readFailed'] == result['writeFailed'] == 0
        assert result['perSource'][0]['exportError'] == 'reconcile_output'
        assert Path(result['unverifiedOutput']).parent == root / kind
    else:
        assert result['readFailed'] + result['saved'] == result['selected'] == result['processed']
        assert result['remaining'] == result['writeFailed'] == 0
        assert result['perSource'][0]['exportError'] == 'worker_failed'
    assert 'exportError' not in result['perSource'][1]
    assert all(f['error'] == 'worker_failed' for f in result['failures'])
    paths = list(result['outputs'])
    page = result
    while 'nextOutputOffset' in page:
        page = client.call('get_job_report', jobId=job['jobId'], outputOffset=page['nextOutputOffset'])
        paths.extend(page['outputs'])
    assert len(set(paths)) == result['saved'] and all(Path(p).is_file() for p in paths)
    before = set((root / kind).iterdir())
    extra = before - set(map(Path, paths))
    assert not extra or (uncertain and extra == {Path(result['unverifiedOutput'])})
    assert client.call('export_' + kind, **args) == result
    assert before == set((root / kind).iterdir())


def stalled_reader(main, root, disconnect):
    with Client(exe) as other:
        client = Client(exe)
        with hold_queue():
            job = client.call('search_messages', sources=[main], view='count')
        child = busy_reader(client, job, 64, 1500)
        child.suspend()
        try:
            pending = other.call('find_mailboxes', path=str(root))
            assert pending['status'] == 'queued'
            if disconnect:
                client.p.stdin.close()
            else:
                client.call('cancel_job', jobId=job['jobId'])
            deadline = time.monotonic() + 8
            while other.call('get_job_status', jobId=pending['jobId'])['status'] != 'succeeded':
                assert time.monotonic() < deadline, 'stalled reader still owns the queue'
                time.sleep(.05)
            if not disconnect:
                assert client.wait(**job)['status'] == 'cancelled'
            child.wait(timeout=3)
        finally:
            if child.is_running():
                child.resume()
            client.close()


def locked_history(root, source, release):
    # EOF withdraws every job. A history lock must not charge a full SQLite
    # busy timeout to each job before the process can exit.
    client = Client(exe)
    out = root / ('early-release' if release else 'held-lock')
    db = sqlite3.connect(root / 'state/activity.db')
    try:
        hits = run(client, 'search_messages', sources=[source])
        with hold_queue():
            jobs = [client.call('export_messages', resultId=hits['resultId'], format='eml',
                                directory=str(out), requestId=f'lock-{release}-{i}', waitMs=0)
                    for i in range(32)]
            assert all(job['status'] == 'queued' for job in jobs)
            db.execute('BEGIN IMMEDIATE')
            client.p.stdin.close()
            if release:
                time.sleep(1)
                db.rollback()
            assert client.p.wait(timeout=7) == 0
            db.rollback()
        assert not out.exists()
        with Client(exe) as reopened:
            rows = dict(db.execute("SELECT k,state FROM activity WHERE op='export_messages'"))
            expected = 'cancelled' if release else 'interrupted'
            assert all(rows[j['jobId']] == expected for j in jobs), rows
            reopened.call('export_messages', err='reconcile_output', resultId=hits['resultId'],
                          format='eml', directory=str(out), requestId=f'lock-{release}-0')
            assert not out.exists()
    finally:
        db.close()
        client.close()


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
    main, other = [str(root / (name + '.pst')) for name in ('main', 'other')]
    for path, n in [(main, 2000), (other, 19)]:
        subprocess.run([builder, path, '--center', str(n)], check=True, stdout=subprocess.DEVNULL)
    with Client(exe) as client:
        query_fault(client, main, other)
        for kind in ('messages', 'attachments'):
            export_fault(client, main, other, root, kind)
    for disconnect in (False, True):
        stalled_reader(main, root, disconnect)
    for release in (True, False):
        locked_history(root, other, release)
    print('Partial queries, fresh retry, export accounting, stalled cancellation and EOF OK')
    print('History lock released during EOF or held through reconnect, 32 withdrawals each OK')
