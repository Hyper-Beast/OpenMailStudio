"""Sustained synthetic workloads. Set PYTHONPATH to tests and install psutil."""
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import time

import psutil

from browse_worker_test import Worker
from center_worker import center, ok, scan
from mcp_test import Client, run
from multi_workspace import Workspace


def sample(root, case):
    path = root / f'case-{case}.pst'
    subprocess.run([builder, path, '--center', str(case)], stdout=subprocess.DEVNULL, check=True)
    return str(path)


class Meter:
    def __init__(self, pid):
        self.process = psutil.Process(pid)
        self.start = self.last = time.monotonic()
        self.warm = None

    def elapsed(self):
        return time.monotonic() - self.start

    def record(self, cycles, history_handles=0, expected_children=0, **fields):
        process = self.process
        memory = process.memory_info()
        handles = process.num_handles()
        children = len(process.children())
        now = time.monotonic()
        if cycles in (1, 10, 50, 100, 200, 500, 1000) or now - self.last >= 120 or fields.get('done'):
            self.last = now
            print(json.dumps(dict(cycles=cycles, seconds=round(self.elapsed(), 2),
                                  private=memory.private, rss=memory.rss, peak=memory.peak_wset,
                                  handles=handles, threads=process.num_threads(), children=children,
                                  **fields)), flush=True)
        assert children == expected_children, (cycles, children, expected_children)
        if cycles >= 50:
            if not self.warm:
                self.warm = (memory.private, handles)
            # Allow allocator high-water marks and short-lived system thread pools.
            assert memory.private - self.warm[0] < 48 * 1024 * 1024, (cycles, memory.private, self.warm)
            assert handles - self.warm[1] < 32 + history_handles, (cycles, handles, self.warm)


def paging(root):
    box = sample(root, 150)
    with Client(exe) as client:
        meter = Meter(client.p.pid)
        first = run(client, 'search_attachments', sources=[box], pageSize=100, view='detail')
        assert first['total'] == 150
        reports = [first]
        for i in range(1, 1001):
            page = run(client, 'get_results', resultId=first['resultId'], pageSize=100, view='detail')
            assert page['rows'] == first['rows'] and page.get('nextCursor')
            if i in (1, 51, 501, 1000):
                reports.append(page)
            meter.record(i)
        for view in ('count', 'summary', 'detail'):
            kwargs = {} if view == 'count' else dict(cursor=reports[1]['nextCursor'])
            page = run(client, 'get_results', resultId=first['resultId'], pageSize=100,
                       view=view, **kwargs)
            assert len(page['rows']) == (0 if view == 'count' else 50)
            reports.append(page)
        # Replay is a receipt, not a new read. New pages still check source identity.
        offline = Path(box).rename(Path(box).with_suffix('.offline'))
        for report in reports:
            assert client.call('get_job_report', jobId=report['jobId']) == report
        failed = run(client, 'get_results', 'failed', resultId=first['resultId'])
        assert failed['error'] == 'not_found', failed
        offline.rename(box)
        assert run(client, 'get_results', resultId=first['resultId'])['total'] == 150
        meter.record(1000, done=True, replays=len(reports))


def duplicates(root):
    box = sample(root, 2000)
    driver = test_bin / 'mcp_config_driver.exe'
    with Client(exe) as client:
        meter = Meter(client.p.pid)
        hits = run(client, 'search_attachments', sources=[box], view='count')
        assert hits['total'] == 2000
        baseline = meter.process.num_handles()
        first = None
        for i in range(1, args.comparisons + 1):
            report = run(client, 'find_duplicate_attachments', resultId=hits['resultId'])
            assert report['examined'] == 2000 and report['duplicates'] == 1990
            if first is None:
                first = report
            assert report['groups'] == first['groups']
            # The desktop can open live job details until the history is cleared.
            meter.record(i, history_handles=min(i, 500), examined=2000 * i)
        offline = Path(box).rename(Path(box).with_suffix('.offline'))
        missing = run(client, 'find_duplicate_attachments', 'failed', resultId=hits['resultId'])
        assert missing['error'] == 'not_found' and 'groups' not in missing
        offline.rename(box)
        restored = run(client, 'find_duplicate_attachments', resultId=hits['resultId'])
        assert restored['groups'] == first['groups']
        subprocess.check_output([driver, root, 'clear', ''])
        deadline = time.monotonic() + 8
        while meter.process.num_handles() > baseline + 12:
            assert time.monotonic() < deadline, (baseline, meter.process.num_handles())
            time.sleep(.1)
        for stored in (first, report, missing, restored):
            assert client.call('get_job_report', jobId=stored['jobId']) == stored
        meter.record(i, examined=2000 * (i + 1), replays=4, done=True)


def retention(root):
    """Fill the session, let the UI history roll over, clear it and reconnect."""
    box = sample(root, 19)
    directory = root / 'manifests'
    driver = test_bin / 'mcp_config_driver.exe'
    db = root / 'state' / 'activity.db'
    op = 'export_manifest'
    with Client(exe) as client:
        meter = Meter(client.p.pid)
        hits = run(client, 'search_messages', sources=[box], view='count')
        assert hits['total'] == 19
        args = dict(resultId=hits['resultId'], directory=str(directory))
        baseline = meter.process.num_handles()
        first = None
        for i in range(1, 1024):
            receipt = run(client, op, **args, requestId=str(i))
            assert receipt['saved'] == 1 and 'historyError' not in receipt
            if first is None:
                first = receipt
                expected = Path(first['outputs'][0]).read_bytes()
            meter.record(i, history_handles=2*i)
        client.call(op, err='busy', **args, requestId='over-limit')
        assert client.call(op, **args, requestId='1') == first
        assert client.call(op, **args, requestId='1023') == receipt
        with closing(sqlite3.connect(db)) as connection:
            for table in ('activity', 'receipts'):
                assert connection.execute('SELECT count(*) FROM ' + table).fetchone() == (500,)
        def check_handles(limit):
            deadline = time.monotonic() + 8
            while meter.process.num_handles() > baseline + limit:
                assert time.monotonic() < deadline, (baseline, meter.process.num_handles(), limit)
                time.sleep(.1)
        # At most one input and one outcome mapping per visible activity.
        check_handles(2 * 500 + 12)
        pruned = meter.process.num_handles()
        subprocess.check_output([driver, root, 'clear', ''])
        check_handles(12)
        assert client.call('get_job_report', jobId=first['jobId']) == first
        meter.record(i, prunedHandles=pruned, done=True)
    with Client(exe) as fresh:
        hits = run(fresh, 'search_messages', sources=[box], view='count')
        fresh.call(op, err='reconcile_output', resultId=hits['resultId'],
                   directory=str(directory), requestId='1023')
    outputs = list(directory.iterdir())
    assert len(outputs) == 1023 and all(f.read_bytes() == expected for f in outputs)
    with closing(sqlite3.connect(db)) as connection:
        assert connection.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        assert connection.execute('SELECT count(*) FROM live').fetchone() == (0,)
        assert connection.execute('SELECT count(*) FROM activity WHERE z=0').fetchone() == (0,)
    print('PASS 1024 jobs, 500 retained, clear, reconnect, 1023 identical manifests', flush=True)


def frozen(root):
    """Fill the 100,000-row session budget without dropping old results."""
    box = sample(root, 2000)
    with Client(exe) as client:
        meter = Meter(client.p.pid)
        initial = meter.process.memory_info().private
        reports = []
        for i in range(1, 51):
            page = run(client, 'search_attachments', sources=[box], view='detail', pageSize=100)
            assert page['total'] == 2000 and len(page['rows']) == 100
            reports.append(page)
            meter.record(i, indexed=i * 2000)
        full = meter.process.memory_info().private
        assert full - initial < (256 << 20), (initial, full)
        assert run(client, 'search_attachments', 'failed', sources=[box])['error'] == 'result_limit'
        for index in (0, 24, -1):
            page = reports[index]
            keys = []
            while True:
                keys.extend(row['attachment'] for row in page['rows'])
                if 'nextCursor' not in page:
                    break
                page = run(client, 'get_results', resultId=page['resultId'], view='detail',
                           pageSize=100, cursor=page['nextCursor'])
            assert len(keys) == len(set(keys)) == 2000
        outputs = []
        for index in (0, -1):
            manifest = run(client, 'export_manifest', resultId=reports[index]['resultId'],
                           requestId=str(index), directory=str(root / 'out'))
            outputs.append(Path(manifest['outputs'][0]).read_bytes())
        assert outputs[0] == outputs[1] and len(outputs[0].splitlines()) == 2001
        Path(box).rename(Path(box).with_suffix('.offline'))
        for report in reports:
            assert client.call('get_job_report', jobId=report['jobId']) == report
        meter.record(len(reports), indexed=100000, replays=len(reports), done=True)


def batches(root):
    """Large rejected selections must not keep every JSON tree until disconnect."""
    box = sample(root, 1024)
    with Client(exe) as client:
        batch = run(client, 'search_messages', sources=[box], pageSize=100)
        selected = []
        while True:
            selected.extend(row['message'] for row in batch['rows'])
            if 'nextCursor' not in batch:
                break
            batch = run(client, 'get_results', resultId=batch['resultId'],
                        cursor=batch['nextCursor'], pageSize=100)
        assert len(set(selected)) == 1024
        meter = Meter(client.p.pid)
        directory = root / 'out'
        args = dict(messages=selected, directory=str(directory), format='unsupported')
        receipts = {}
        for i in range(1, 201):
            read = run(client, 'search_messages', 'failed', sources=selected)
            assert read['error'] == 'source_limit'
            write = run(client, 'export_messages', 'failed', **args, requestId=str(i))
            assert write['error'] == 'unsupported'
            if i in (1, 100, 200):
                receipts[str(i)] = (read, write)
            meter.record(i, history_handles=2*i)
        for key, (read, write) in receipts.items():
            assert client.call('get_job_report', jobId=read['jobId']) == read
            # Reordering object keys preserves a request. Reordering the input list does not.
            reordered = dict(reversed(args.items()))
            assert client.call('export_messages', requestId=key, **reordered) == write
            changed = dict(args, messages=selected[::-1])
            client.call('export_messages', err='idempotency_conflict', **changed, requestId=key)
        assert not directory.exists()
        meter.record(i, history_handles=2*i, done=True)


def messages(root, varied=False):
    """Repeated full reads keep independent reports, even after the source is offline."""
    box = sample(root, 'many')
    with Client(exe) as client:
        item = run(client, 'search_messages', sources=[box])['rows'][0]['message']
        meter = Meter(client.p.pid)
        reports = []
        for i in range(1, 801):
            length = i + 1 if varied else (32768 if i % 2 else 127)
            options = dict(message=item, fields=['subject', 'body', 'attachments'], length=length)
            reply = run(client, 'get_message', **options)
            assert len(reply['attachments']) == 21
            if length == 32768:
                assert len(reply['body']) > 127
            else:
                assert len(reply['body']) == length
            if i in (1, 2, 301, 800):
                reports.append(reply)
            meter.record(i, history_handles=2 * min(i, 500))
            if i == 50:
                warm = meter.process.memory_info().private
            if args.interval and 50 <= i < 800:
                assert client.call('get_job_report', jobId=reports[0]['jobId']) == reports[0]
                time.sleep(args.interval)
        assert meter.process.memory_info().private - warm < (24 << 20)
        assert len({r['jobId'] for r in reports}) == len(reports)
        plain = run(client, 'get_message', message=item, fields=['subject', 'body'], length=length)
        assert 'attachments' not in plain and plain['body'] == reply['body']
        reports.append(plain)
        Path(box).rename(Path(box).with_suffix('.offline'))
        missing = run(client, 'get_message', 'failed', **options)
        assert missing['error'] == 'not_found' and 'body' not in missing
        for report in reports:
            assert client.call('get_job_report', jobId=report['jobId']) == report
        meter.record(i, history_handles=1000, replays=len(reports), done=True)


def connected(root):
    """Keep the same stdio service and result IDs live across work and idle periods."""
    box = sample(root, 150)
    with Client(exe) as client:
        meter = Meter(client.p.pid)
        first = run(client, 'search_attachments', sources=[box], pageSize=100, view='detail')
        assert first['total'] == 150 and first.get('nextCursor')
        second = run(client, 'get_results', resultId=first['resultId'], cursor=first['nextCursor'],
                     pageSize=100, view='detail')
        assert len(second['rows']) == 50 and not second.get('nextCursor')
        message = first['rows'][0]['message']
        fields = dict(message=message, fields=['subject', 'body', 'attachments'], length=32768)
        original = run(client, 'get_message', **fields)
        # Leave room under the 1024-job session limit. Each replay is read-only.
        interval = max(1., args.seconds / 900)
        cycles = updates = 0
        next_read = 0
        current = original
        while cycles < 50 or meter.elapsed() < args.seconds:
            if meter.elapsed() >= next_read and updates < 900:
                current = run(client, 'get_message', **fields)
                assert current == dict(original, jobId=current['jobId'])
                assert current['jobId'] != original['jobId']
                updates += 1
                next_read = meter.elapsed() + interval
            expected = (first, second, original, current)[cycles % 4]
            assert client.call('get_job_report', jobId=expected['jobId']) == expected
            cycles += 1
            meter.record(cycles, history_handles=2 * min(updates, 500), reads=updates)
            if cycles >= 50:
                time.sleep(args.interval)
        assert client.call('get_job_report', jobId=first['jobId']) == first
        meter.record(cycles, history_handles=2 * min(updates, 500), reads=updates, done=True)
    with closing(sqlite3.connect(root / 'state' / 'activity.db')) as db:
        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        assert db.execute('SELECT count(*) FROM live').fetchone() == (0,)
    print('PASS disconnect and history integrity', flush=True)


def reconnect(root):
    """Rotate other clients through the activity of a still-connected reader."""
    box = sample(root, 'many')
    database = root / 'state' / 'activity.db'
    fields = ['subject', 'body', 'attachments']
    with Client(exe) as active:
        meter = Meter(active.p.pid)
        baseline = meter.process.num_handles()
        first = run(active, 'search_messages', sources=[box])
        message = first['rows'][0]['message']
        saved = [run(active, 'get_message', message=message, fields=fields, length=i+2)
                 for i in range(64)]
        with closing(sqlite3.connect(database)) as db:
            owner, = db.execute('SELECT s FROM live').fetchone()
        cycles = 0
        while cycles < 125 or meter.elapsed() < args.seconds:
            with Client(exe) as peer:
                peer.call('get_job_report', err='unknown_job', jobId=first['jobId'])
                results = run(peer, 'search_messages', sources=[box])
                fresh = run(peer, 'get_message', message=results['rows'][0]['message'],
                            fields=fields, length=2)
                assert fresh == dict(saved[0], jobId=fresh['jobId'])
            cycles += 1
            with closing(sqlite3.connect(database)) as db:
                assert db.execute('SELECT s FROM live').fetchall() == [(owner,)]
                count, pending, retained = db.execute(
                    'SELECT count(*), sum(z=0), sum(s=?) FROM activity', (owner,)).fetchone()
                assert pending == 0 and count == min(500, 66 + 4*cycles), (count, pending)
            # Once all 500 slots have turned over, the old input and outcome
            # mappings should disappear even if this reader has made no new jobs.
            if cycles == 125:
                assert not retained
                deadline = time.monotonic() + 8
                while meter.process.num_handles() > baseline + 12:
                    assert time.monotonic() < deadline, (baseline, meter.process.num_handles())
                    time.sleep(.1)
            report = saved[cycles % len(saved)]
            assert active.call('get_job_report', jobId=report['jobId']) == report
            meter.record(cycles, history=count, retained=retained, dbBytes=database.stat().st_size)
            if cycles >= 125:
                time.sleep(args.interval)
        for report in [first, *saved]:
            assert active.call('get_job_report', jobId=report['jobId']) == report
        meter.record(cycles, history=count, retained=retained, dbBytes=database.stat().st_size,
                     replays=len(saved)+1, done=True)
    with closing(sqlite3.connect(database)) as db:
        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        assert db.execute('SELECT count(*) FROM live').fetchone() == (0,)


def reader(root):
    boxes = [sample(root, k) for k in ('rtf-bitmap', 'locations', 'preview', 'A')]
    w = Worker(exe, receive_timeout=40)
    try:
        meter = Meter(w.process.pid)
        ok(w, 'hello')
        cycles = renders = 0
        baseline = {}
        previous = None
        while cycles < 50 or meter.elapsed() < args.seconds:
            for k, path in enumerate(boxes):
                ok(w, 'open', path=path)
                if previous:
                    stale = w.call('render_resource', token=previous['token'], url=previous['url'],
                                   offset=0, count=4096)
                    assert stale['status'] == 'error'
                previous = None
                assert scan(w)['matches'] == (1, 7, 4, 150)[k]
                folder = next(f for f in ok(w, 'folders', offset=0, count=64)['folders'] if f['normal'])
                items = ok(w, 'page', nid=folder['nid'], offset=0, count=64, associated=False)['items']
                found = ok(w, 'search', nid=0, query='sample', include_body=True)
                while not found['finished']:
                    found = ok(w, 'search_step', token=found['token'])
                sig = found['matches'], found['scanned'], found['incomplete'], len(items)
                assert baseline.setdefault(k, sig) == sig
                last = None
                for index, row in enumerate(sorted(items, key=lambda item: item['subject'])[:7]):
                    reply = w.call('render', nid=row['nid'], rtf_fonts=True, mark_links=True)
                    if reply['status'] != 'ok':
                        assert reply['data']['code'] == 'preview.no_rich_body'
                        continue
                    doc = reply['data']
                    token = doc['token']
                    assert ok(w, 'render_resource', token=token, url=doc['url'], offset=0, count=4096)['hex']
                    if (k == 0 and index == 0) or (k == 1 and index in (0, 1, 4)):
                        image = ok(w, 'render_resource', token=token,
                                   url=f'https://mail.invalid/{token}/image/0', offset=0, count=4096)
                        assert image['mime'] == ('image/png' if k else 'image/bmp')
                    ok(w, 'render_close', token=token)
                    renders += 1
                    last = row['nid']
                stats = ok(w, 'stats')
                assert stats['image_cache_bytes'] == stats['image_cache_entries'] == 0
                if last is not None:
                    previous = ok(w, 'render', nid=last, rtf_fonts=True, mark_links=True)
                    renders += 1
            cycles += 1
            assert renders == 14 * cycles
            meter.record(cycles, opens=4 * cycles, renders=renders)
            if cycles >= 200:
                time.sleep(args.interval)
        if previous:
            ok(w, 'render_close', token=previous['token'])
        assert ok(w, 'stats')['image_cache_bytes'] == 0
        meter.record(cycles, opens=4 * cycles, renders=renders, done=True)
    finally:
        w.close()


def host(root):
    """Close, reopen and reuse the parked worker through the real Windows Session."""
    import _winapi
    box = sample(root, 'locations')
    digest = hashlib.sha256(Path(box).read_bytes()).digest()
    driver = test_bin / 'workspace_lifecycle_test.exe'
    with subprocess.Popen([driver, '--test-session-cycles', box], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True) as p:
        meter = Meter(p.pid)
        cycles = 0
        worker = None
        try:
            while cycles < 50 or meter.elapsed() < args.seconds:
                p.stdin.write('\n')
                p.stdin.flush()
                closed = p.stdout.readline().split()
                cycles += 1
                assert closed[:2] == ['closed', str(cycles)], (cycles, closed)
                assert len(closed) == (6 if args.config == 'Debug' else 4), closed
                metrics = dict(zip(('gdi', 'user', 'liveBlocks', 'liveBytes'),
                                   map(int, closed[2:])))
                # No sharing requested: even a read-only worker must have released the file.
                handle = _winapi.CreateFile(box, _winapi.GENERIC_READ, 0, 0,
                                            _winapi.OPEN_EXISTING, 0, 0)
                _winapi.CloseHandle(handle)
                children = meter.process.children()
                assert len(children) == 1, (cycles, children)
                if worker is None:
                    worker = children[0]
                assert children[0] == worker, (cycles, worker, children)
                private, handles = worker.memory_info().private, worker.num_handles()
                if cycles == 50:
                    warm = private, handles
                    resources = metrics
                if cycles >= 50:
                    assert private - warm[0] < (48 << 20), (cycles, private, warm)
                    assert handles - warm[1] < 32, (cycles, handles, warm)
                    for key in ('gdi', 'user'):
                        assert metrics[key] < resources[key] + 8, (cycles, metrics, resources)
                    if 'liveBytes' in metrics:
                        assert metrics['liveBytes'] < resources['liveBytes'] + (1 << 20), metrics
                meter.record(cycles, expected_children=1, workerPrivate=private,
                             workerHandles=handles, previews=cycles*3, **metrics)
                if cycles >= 50:
                    time.sleep(args.interval)
            meter.record(cycles, expected_children=1, workerPrivate=private,
                         workerHandles=handles, previews=cycles*3, done=True, **metrics)
        finally:
            p.stdin.close()
            try:
                p.wait(timeout=45)
            except subprocess.TimeoutExpired:
                p.kill()
                raise
        assert p.returncode == 0 and 'PASS workspace_lifecycle_test' in p.stdout.read()
        assert not worker.is_running()
    assert digest == hashlib.sha256(Path(box).read_bytes()).digest()


def steady(root):
    """Exercise one open mailbox without resetting its worker or its caches."""
    box = sample(root, 'locations')
    digest = hashlib.sha256(Path(box).read_bytes()).digest()
    w = Worker(exe, receive_timeout=40)
    try:
        meter = Meter(w.process.pid)
        ok(w, 'hello')
        ok(w, 'open', path=box)
        folder = next(f['nid'] for f in ok(w, 'folders', offset=0, count=64)['folders']
                      if f['normal'])
        cycles = 0
        while cycles < 50 or meter.elapsed() < args.seconds:
            desc = bool(cycles % 2)
            page = ok(w, 'page', nid=folder, offset=0, count=64, associated=False,
                      view=dict(by='subject', descending=desc, filter='all'))
            rows = page['items'][::-1] if desc else page['items']
            assert [r['subject'] for r in rows] == ['Recovery sample ' + c for c in 'ABCDEFG']
            search = ok(w, 'search', nid=0, query='absent' if desc else 'sample', include_body=True)
            while not search['finished']:
                search = ok(w, 'search_step', token=search['token'])
            assert search['scanned'] == 7 and search['incomplete'] == 0
            assert search['matches'] == (0 if desc else 7)
            if not desc:
                results = ok(w, 'search_page', offset=0, count=64, token=search['token'])
                assert {r['nid'] for r in results['items']} == {r['nid'] for r in rows}
            files = scan(w)
            assert files['matches'] == 7
            assert center(w, 'query', job=files['job'], filter={'subject': 'absent'})['matches'] == 0
            assert center(w, 'query', job=files['job'], filter={})['matches'] == 7
            for i in (0, 1, 4):
                nid = rows[i]['nid']
                assert ok(w, 'item', nid=nid)['subject'] == rows[i]['subject']
                doc = ok(w, 'render', nid=nid, rtf_fonts=True, mark_links=True)
                token = doc['token']
                image = ok(w, 'render_resource', token=token,
                           url=f'https://mail.invalid/{token}/image/0', offset=0, count=4096)
                assert image['mime'] == 'image/png' and image['hex']
                ok(w, 'render_close', token=token)
            stats = ok(w, 'stats')
            assert stats['index_builds'] == 1
            assert stats['image_cache_bytes'] == stats['image_cache_entries'] == 0
            cycles += 1
            meter.record(cycles, renders=cycles * 3, bodyBytes=stats['body_cache_bytes'])
            if cycles >= 200:
                time.sleep(args.interval)
        ok(w, 'unload')
        assert hashlib.sha256(Path(box).read_bytes()).digest() == digest
        meter.record(cycles, renders=cycles * 3, done=True)
    finally:
        w.close()


def workspace(root):
    boxes = [sample(root, n) for n in (150, 19)]
    hashes = [hashlib.sha256(Path(box).read_bytes()).digest() for box in boxes]
    w = Workspace(test_bin / 'workspace_driver.exe', exe)
    try:
        meter = Meter(w.p.pid)
        cycles = 0
        while cycles < 50 or meter.elapsed() < args.seconds:
            w.call('add', paths=boxes)
            sources = w.drain()['sources']
            ids = [s['id'] for s in sources]
            assert len(ids) == 2 and all(s['state'] == 'suspended' for s in sources)
            w.call('query', kind='attachments', filter={}, scope=ids, sort='date', descending=True)
            if cycles % 4 == 3:
                w.call('drain', ms=25)
                stopped = w.call('stop')
                assert not stopped['busy'] and not stopped['assigned']
            else:
                assert w.drain()['matches'] == len(w.pages()) == 169
                w.call('select', all=True, checked=True)
                assert w.call('visibility', scope=ids[:1])['selected'] == 150
                assert w.call('visibility', scope=ids)['selected'] == 169
                w.call('sort', sort='title', descending=False)
                assert len(w.pages()) == 169
            for source in ids:
                done = w.call('close', source=source)
            assert not done['scratch'] and not done['sources']
            cycles += 1
            meter.record(cycles, cancellations=cycles // 4)
            if cycles >= 200:
                time.sleep(args.interval)
        assert hashes == [hashlib.sha256(Path(box).read_bytes()).digest() for box in boxes]
        meter.record(cycles, cancellations=cycles // 4, done=True)
    finally:
        w.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    modes = {'paging': paging, 'duplicates': duplicates, 'retention': retention,
             'batches': batches, 'messages': messages, 'slices': lambda root: messages(root, True),
             'frozen': frozen,
             'connected': connected, 'reconnect': reconnect, 'reader': reader, 'host': host,
             'steady': steady,
             'workspace': workspace}
    parser.add_argument('mode', choices=modes)
    parser.add_argument('--config', choices=('Release', 'Debug'), default='Release')
    parser.add_argument('--comparisons', type=int, default=300,
                        help='Duplicate scans in one connection (1–1021)')
    parser.add_argument('--seconds', type=int, default=60, help='Minimum timed workload duration')
    parser.add_argument('--interval', type=float, default=0, help='Pause per cycle after warm-up')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Assertions must be enabled for these checks')
    if args.seconds < 0 or args.interval < 0:
        parser.error('Duration and interval must be non-negative')
    if not 1 <= args.comparisons <= 1021:
        parser.error('Leave space for the search and two additional comparison jobs')
    build = args.build.resolve()
    exe = build / args.config / 'openmailstudio-workspace.exe'
    test_bin = build / 'tests' / args.config
    builder = test_bin / 'cli_fixture_builder.exe'
    with tempfile.TemporaryDirectory(prefix='OpenMailStudio-endurance-') as tmp:
        folder = Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(folder / 'state')
        modes[args.mode](folder)
    print('PASS', args.mode, 'including cleanup', flush=True)
