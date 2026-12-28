"""Simulate path loss and reuse with a temporary Windows drive alias, never a disk eject."""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time

import psutil

from browse_worker_test import Worker
from center_worker import center, ok, scan
from mcp_test import Client, hold_queue, run
from multi_workspace import Workspace
from power_loss import inventory


class TestDrive:
    def __init__(self, sandbox):
        self.kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        self.kernel.DefineDosDeviceW.argtypes = (wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR)
        self.kernel.QueryDosDeviceW.argtypes = (wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.DWORD)
        self.sandbox = sandbox.resolve()
        self.target = None
        self.name = next(ch + ':' for ch in 'ZYXWVUTSRQPONMLKJIHGF' if self.free(ch + ':'))
        self.root = Path(self.name + '\\')

    def free(self, name):
        buf = ctypes.create_unicode_buffer(32768)
        return (not self.kernel.GetLogicalDrives() & (1 << (ord(name[0]) - ord('A'))) and
                not self.kernel.QueryDosDeviceW(name, buf, len(buf)) and ctypes.get_last_error() == 2)

    def attach(self, path):
        path = path.resolve(strict=True)
        if not path.is_relative_to(self.sandbox) or not path.is_dir() or self.target:
            raise RuntimeError('only an isolated test directory may be attached')
        target = '\\??\\' + str(path)
        if not self.free(self.name):
            raise RuntimeError('test drive letter is occupied')
        if not self.kernel.DefineDosDeviceW(1 | 8, self.name, target):
            raise ctypes.WinError(ctypes.get_last_error())
        self.target = target
        if not self.root.samefile(path):
            raise RuntimeError('drive does not point to test directory')

    def detach(self):
        if self.target:
            # DDD_REMOVE_DEFINITION | EXACT_MATCH_ON_REMOVE only for this mapping.
            if not self.kernel.DefineDosDeviceW(1 | 2 | 4 | 8, self.name, self.target):
                raise ctypes.WinError(ctypes.get_last_error())
            self.target = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.detach()


def fixture(path, count):
    subprocess.run([builder, path, '--center', str(count)], stdout=subprocess.DEVNULL, check=True)
    return str(path)


def inputs(root, drive, first, second):
    good = fixture(root / 'good.pst', 19)
    source = fixture(first / 'input.pst', 'A')
    replacement = fixture(second / 'input.pst', 'B')
    assert Path(source).stat().st_size == Path(replacement).stat().st_size
    original_hash = hashlib.sha256(Path(source).read_bytes()).digest()
    drive.attach(first)
    box = str(drive.root / 'input.pst')
    with Client(exe) as client:
        query = run(client, 'search_attachments', sources=[box])
        both = run(client, 'search_attachments', sources=[box, good], view='count')
        mail = run(client, 'search_messages', sources=[box, good], view='count')
        drive.detach()
        missing = run(client, 'get_results', 'failed', resultId=query['resultId'])
        assert missing['error'] == 'local_path_required'
        assert client.call('get_job_report', jobId=query['jobId']) == query
        for mode, page, kwargs in (('files', both, {}), ('expanded', mail, {}),
                                   ('mail', mail, {'format': 'eml'})):
            out = root / mode
            action = 'export_messages' if mode == 'mail' else 'export_attachments'
            result = run(client, action, 'partial', resultId=page['resultId'],
                         directory=str(out), requestId=mode, **kwargs)
            assert result['perSource'][0]['exportError'] == 'local_path_required'
            assert result['saved'] == len(list(out.iterdir())) == 19
            assert not result['writeFailed'] and not result['remaining']
            if mode == 'expanded':
                assert result['unscannedMessages'] == 150 and not result['readFailed']
            else:
                assert result['readFailed'] == 150 and result['selected'] == result['processed'] == 169
        drive.attach(second)
        changed = run(client, 'get_results', 'failed', resultId=query['resultId'])
        assert changed['error'] == 'source_changed'
        drive.detach()
        drive.attach(first)
        assert run(client, 'get_results', resultId=query['resultId'])['rows'] == query['rows']
        drive.detach()
        assert hashlib.sha256(Path(source).read_bytes()).digest() == original_hash
        print('PASS source offline, other source saved, replacement refused, original restored')


def output_files(path):
    result = {p.relative_to(path): p.stat().st_size for p in path.rglob('*') if p.is_file()}
    assert all(size > 0 and name.suffix.lower() != '.tmp' for name, size in result.items())
    return result


def opening(root, drive, first, second):
    # The handle used by the old reader stays valid after a drive alias changes.
    # Its query must never acquire the new file's metadata as the original stamp.
    fixture(first / 'loading.pst', 2000)
    fixture(second / 'loading.pst', 19)
    box = str(drive.root / 'loading.pst')

    def replace_during_read(proc, pump=None):
        host = psutil.Process(proc.pid)
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            if pump:
                assert pump()['busy']
            children = host.children()
            if children:
                reader = children[0]
                break
            time.sleep(.002)
        else:
            raise TimeoutError('no reader for fixture')
        while reader.io_counters().read_bytes < 4 * 1024 * 1024:
            assert time.monotonic() < deadline
            if pump:
                assert pump()['busy']
            else:
                time.sleep(.001)
        drive.detach()
        drive.attach(second)

    drive.attach(first)
    with Client(exe) as client:
        with hold_queue():
            task = client.call('search_messages', sources=[box], view='count')
        replace_during_read(client.p)
        report = client.wait(**task)
        print('MCP open swap', report['status'], report.get('error'), report.get('total'))
        assert run(client, 'search_messages', sources=[box], view='count')['total'] == 19
    drive.detach()
    drive.attach(first)
    instance = Workspace(build / 'tests/Release/workspace_driver.exe', exe)
    try:
        instance.call('add', paths=[box])
        source = instance.drain()['sources'][0]
        instance.call('query', kind='attachments', filter={}, scope=[source['id']], sort='date')
        replace_during_read(instance.p, lambda: instance.call('drain', ms=1))
        state = instance.drain()
        print('Workspace open swap', state['sources'][0]['state'], state['matches'])
        assert report.get('error') == 'source_changed' and 'resultId' not in report
        assert state['partial'] and not state['matches'] and not state['rows']
        assert state['sources'][0]['state'] == 'invalid'
    finally:
        instance.close()
        drive.detach()


def switch_during_export(client, job, drive, replacement):
    proc = psutil.Process(client.p.pid)
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        status = client.call('get_job_status', jobId=job['jobId'])
        assert status['status'] in ('queued', 'running'), status
        if status['processed'] >= 5:
            proc.suspend()
            try:
                drive.detach()
                if replacement:
                    drive.attach(replacement)
            finally:
                proc.resume()
            return
        time.sleep(.001)
    raise TimeoutError('no export progress before drive switch')


def outputs(root, drive, first, second):
    box = fixture(root / 'outputs.pst', 150)
    with Client(exe) as client:
        for i, (kind, extra, swap) in enumerate((
                ('attachments', {}, False), ('attachments', {}, True),
                ('attachments', {'groupBy': 'month'}, True),
                ('messages', {'format': 'eml'}, True), ('messages', {'format': 'msg'}, False))):
            name = f'out-{i}'
            before, after = first / name, second / name
            before.mkdir()
            after.mkdir()
            drive.attach(first)
            page = run(client, 'search_' + kind, sources=[box], pageSize=100)
            tail = run(client, 'get_results', resultId=page['resultId'], pageSize=100,
                       cursor=page['nextCursor'])
            keys = [r[kind[:-1]] for r in page['rows'] + tail['rows']]
            assert len(keys) == 150
            args = dict(resultId=page['resultId'], directory=str(drive.root / name),
                        requestId=name, waitMs=0, **extra)
            op = 'export_' + kind
            job = client.call(op, **args)
            switch_during_export(client, job, drive, second if swap else None)
            result = client.wait(**job)
            drive.detach()
            assert not list(after.iterdir()), 'wrote to the replacement drive'
            prior = output_files(before)
            assert result['status'] == result['coverage'] == 'partial', str(result)[:300]
            assert result['saved'] == len(prior) >= 5
            assert result['writeFailed'] == 1 and result['remaining'] > 0
            assert result['saved'] + 1 + result['remaining'] == result['selected'] == 150
            assert result['processed'] == result['saved'] + 1
            assert result['failures'] == [dict(item=keys[result['saved']], error='destination_changed')]
            drive.attach(first)
            assert client.call(op, **args) == result and output_files(before) == prior
            # Only an explicit new request for the unsaved suffix may write again.
            retry = run(client, op, directory=args['directory'], requestId=name + '-retry',
                        **{kind: keys[len(prior):]}, **extra)
            assert retry['saved'] + len(prior) == len(output_files(before)) == 150
            assert prior.items() <= output_files(before).items()
            drive.detach()
            print('PASS', kind, extra, 'switch' if swap else 'offline', len(prior), retry['saved'])


def conversion(root, drive, first, second):
    count = 550
    source = root / 'convert.ost'
    fixture(source, count)
    original = hashlib.sha256(source.read_bytes()).digest()
    with Client(exe) as client:
        op = 'convert_ost_to_pst'
        control = root / 'control.pst'
        normal = run(client, op, source=str(source), output=str(control), requestId='control')
        assert normal['saved'] == count
        for swap in (False, True):
            name = 'convert-swap' if swap else 'convert-offline'
            before, after = first / name, second / name
            before.mkdir()
            after.mkdir()
            drive.attach(first)
            args = dict(source=str(source), output=str(drive.root / name / 'out.pst'))
            with hold_queue():
                task = client.call(op, **args, requestId=name)
            journal = before / 'out.pst.work' / 'journal.bin'
            deadline = time.monotonic() + 45
            while not journal.exists() or journal.stat().st_size < 12000:
                assert time.monotonic() < deadline
                time.sleep(.002)
            child, = psutil.Process(client.p.pid).children()
            assert '--events-json' in child.cmdline() and Path(child.exe()).samefile(exe)
            child.suspend()
            try:
                drive.detach()
                if swap:
                    drive.attach(second)
                time.sleep(.3)
            finally:
                if child.is_running():
                    try:
                        child.resume()
                    except psutil.NoSuchProcess:
                        pass
            report = client.wait(**task)
            drive.detach()
            print(name, report['status'], report.get('error'), 'PST', (before / 'out.pst').exists(),
                  'replacement', len(list(after.iterdir())), flush=True)
            assert not list(after.iterdir())
            assert report['status'] == 'failed' and report.get('error') == 'destination_changed'
            assert not (before / 'out.pst').exists() and journal.is_file()
            if swap:
                # Matching bytes and the same drive letter must not authorize a
                # copied work tree with different directory and file identities.
                shutil.copytree(before / 'out.pst.work', after / 'out.pst.work')
                staged = inventory(after)
                drive.attach(second)
                denied = run(client, op, 'failed', **args, requestId='foreign-copy', resume=True)
                assert not denied.get('saved') and inventory(after) == staged
                drive.detach()
                print('PASS copied work tree refused and preserved', flush=True)
            drive.attach(first)
            assert client.call(op, **args, requestId=name) == report
            resumed = run(client, op, **args, requestId=name + '-resume', resume=True)
            assert resumed['saved'] == count
            for ext in ('', '.items.jsonl'):
                assert (before / ('out.pst' + ext)).read_bytes() == Path(str(control) + ext).read_bytes()
            assert hashlib.sha256(source.read_bytes()).digest() == original
            drive.detach()
            print('PASS', name, 'resumed, PST and item ledger byte-identical', flush=True)


def queued(root, drive, first, second):
    box = fixture(root / 'queue.pst', 19)
    sample = 'queue-input.pst'
    fixture(first / sample, 19)
    fixture(second / sample, 21)
    for directory in (first, second):
        (directory / 'queued-target').mkdir()
    drive.attach(first)
    with Client(exe) as client:
        hits = run(client, 'search_attachments', sources=[box], view='count')
        args = dict(resultId=hits['resultId'], requestId='queued-swap', waitMs=0,
                    directory=str(drive.root / 'queued-target' / 'new' / 'mail'))
        with hold_queue():
            write = client.call('export_attachments', **args)
            read = client.call('search_messages', sources=[str(drive.root / sample)], view='count')
            assert read['status'] == write['status'] == 'queued'
            drive.detach()
            drive.attach(second)
        saved = client.wait(**write)
        found = client.wait(**read)
        print('queued export', saved['status'], saved.get('error'), saved.get('saved'))
        print('queued search', found['status'], found.get('error'), found.get('total'))
        assert saved.get('error') == 'destination_changed' and not saved.get('saved')
        assert found.get('error') == 'source_changed' and 'resultId' not in found
        assert all(not list((path / 'queued-target').iterdir()) for path in (first, second))
        drive.detach()
        drive.attach(first)
        assert client.call('export_attachments', **args) == saved
        retry = run(client, 'export_attachments', **dict(args, requestId='queued-retry'))
        assert retry['saved'] == len(output_files(first / 'queued-target' / 'new' / 'mail')) == 19
        assert not list((second / 'queued-target').iterdir())
        drive.detach()


def references(root, drive, first, second):
    name = 'initial.pst'
    fixture(first / name, 19)
    fixture(second / name, 21)
    drive.attach(first)
    box = str(drive.root / name)
    instance = Workspace(build / 'tests/Release/workspace_driver.exe', exe)
    try:
        with Client(exe) as client:
            listed = run(client, 'find_mailboxes', path=box)
            ref = listed['rows'][0]['source']
            assert instance.call('add', paths=[box])['busy']
            # The desktop reader has not received its open command yet.
            drive.detach()
            drive.attach(second)
            state = instance.drain()['sources'][0]
            found = client.wait(**client.call('search_messages', sources=[ref], view='count'))
            print('source reference', found['status'], found.get('error'), found.get('total'))
            print('workspace added source', state['state'], state.get('error'))
            assert found.get('error') == 'source_changed' and 'resultId' not in found
            assert state['state'] == 'invalid'
            assert run(client, 'search_messages', sources=[box], view='count')['total'] == 21
            drive.detach()
            drive.attach(first)
            assert run(client, 'search_messages', sources=[ref], view='count')['total'] == 19
    finally:
        instance.close()


def archive(root, drive, first, second):
    source = root / 'archive.pst'
    subprocess.run([builder, source, '--archive', '3'], check=True, stdout=subprocess.DEVNULL)
    original = hashlib.sha256(source.read_bytes()).digest()
    before, after = (directory / 'volumes' for directory in (first, second))
    before.mkdir()
    after.mkdir()
    drive.attach(first)

    def invoke(request, code=0, switch=False):
        with subprocess.Popen([exe, '--archive-worker'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL) as process:
            watchdog = threading.Timer(60, process.kill)
            watchdog.start()
            try:
                process.stdin.write((json.dumps(request) + '\n').encode())
                process.stdin.flush()
                for line in process.stdout:
                    event = json.loads(line)
                    if event.get('receipt') and event['completed'] == 1 and switch:
                        drive.detach()
                        drive.attach(second)
                    if event['event'] == 'result':
                        assert event['exit'] == process.wait(timeout=10) == code, event
                        assert event['activeNow'] == 0
                        return event
                raise AssertionError('no terminal archive result')
            finally:
                watchdog.cancel()
                if process.poll() is None:
                    process.kill()

    options = dict(mode='month')
    job = dict(paths=[str(source)], options=options, output=str(drive.root / 'volumes' / 'set.pst'))
    preview = invoke(dict(job, action='preview'))
    assert [v['count'] for v in preview['volumes']] == [1, 1, 1]
    job.update(action='execute', digest=preview['digest'], destinationId=preview['destinationId'])
    drive.detach()
    drive.attach(second)
    assert invoke(job, 1)['error'] == 'plan.changed' and not list(after.iterdir())
    drive.detach()
    drive.attach(first)
    partial = invoke(job, 1, switch=True)
    assert partial['error'] == 'plan.changed' and partial['completed'] == 1, partial
    assert len(partial['results']) == 1 and not list(after.iterdir())
    drive.detach()
    drive.attach(first)
    saved, = before.glob('*.pst')
    stamp = saved.stat()
    checksum = hashlib.sha256(saved.read_bytes()).digest()
    resumed = invoke(dict(job, resume=True))
    assert resumed['completed'] == len(list(before.glob('*.pst'))) == 3
    assert resumed['results'][:1] == partial['results'] and resumed['outcomes'][0]['remaining'] == 0
    assert (saved.stat().st_ino, saved.stat().st_mtime_ns) == (stamp.st_ino, stamp.st_mtime_ns)
    assert hashlib.sha256(saved.read_bytes()).digest() == checksum
    assert hashlib.sha256(source.read_bytes()).digest() == original
    assert not list(after.iterdir())
    print('PASS archive drive swap before execution and after 1/3 volumes, resumed 3/3')


def readers(root, drive, first, second):
    box = fixture(root / 'reader.pst', 150)
    worker = Worker(exe)
    try:
        ok(worker, 'hello')
        for mode in ('extract', 'csv', 'eml', 'msg'):
            original = first / mode
            original.mkdir()
            (second / mode).mkdir()
            drive.attach(first)
            dest = drive.root / mode
            ok(worker, 'open', path=box)
            if mode in ('eml', 'msg'):
                folder = next(f for f in ok(worker, 'folders', offset=0, count=64)['folders'] if f['normal'])
                row = ok(worker, 'page', nid=folder['nid'], offset=0, count=64, associated=False)['items'][0]
                prepared = ok(worker, 'export_prepare', nid=row['nid'], format=mode,
                              path=str(dest / ('item.' + mode)))
                drive.detach()
                drive.attach(second)
                done = worker.call('export_commit', token=prepared['token'])
                assert done['status'] == 'error' and done['data']['code'] == 'export.destination_changed'
                assert not output_files(original)
            else:
                query = scan(worker)
                job = query['job']
                chosen = center(worker, 'select', job=job, revision=query['revision'], mode='all')
                batch = center(worker, 'begin', job=job, mode=mode, selection=chosen['selection'],
                               directory=str(dest))
                batch = center(worker, 'advance', job=job, batch=batch['batch'])
                assert not batch['finished']
                drive.detach()
                drive.attach(second)
                while not batch['finished']:
                    batch = center(worker, 'advance', job=job, batch=batch['batch'])
                assert batch['saved'] == len(output_files(original)) == int(mode == 'extract')
                assert not batch['csvSaved'] and not batch['checked']
                assert batch['writeErrors'] == 1
                assert batch['remaining'] + batch['writeErrors'] + batch['saved'] == 150
            drive.detach()
            assert not list((second / mode).iterdir())
            print('PASS prepared reader export', mode)
    finally:
        worker.close()


def desktop(root, drive, first, second):
    driver = build / 'tests/Release/workspace_lifecycle_test.exe'
    fixture(first / 'selected.ost', 19)
    fixture(second / 'selected.ost', 21)
    fixture(root / 'steady.ost', 19)
    for action in ('replaced', 'offline'):
        name = 'desktop-' + action
        before, after = first / name, second / name
        before.mkdir()
        after.mkdir()
        drive.attach(first)
        with subprocess.Popen([driver, '--test-storage', drive.root / name, root],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
            try:
                assert proc.stdout.readline().strip() == b'ready'
                drive.detach()
                if action == 'replaced':
                    drive.attach(second)
                result = proc.communicate(b'!', timeout=15)[0].decode().strip()
                print(action, result)
                assert proc.returncode == 0 and not list(after.iterdir())
                assert list(before.iterdir()) == [before / 'Mail']
                assert not list((before / 'Mail').iterdir())
            finally:
                if proc.poll() is None:
                    proc.kill()
                drive.detach()


def workspace(root, drive, first, second):
    boxes = [fixture(root / f'w-{n}.pst', n) for n in (150, 19)]
    instance = Workspace(build / 'tests/Release/workspace_driver.exe', exe)
    try:
        instance.call('add', paths=boxes)
        ids = [s['id'] for s in instance.drain()['sources']]
        instance.call('query', kind='attachments', filter={}, scope=ids, sort='date', descending=True)
        assert instance.drain()['matches'] == 169
        instance.call('select', all=True, checked=True)
        for parent in (first, second):
            (parent / 'save').mkdir()
        drive.attach(first)
        instance.call('save', directory=str(drive.root / 'save'))
        instance.call('until_saved')
        drive.detach()
        drive.attach(second)
        result = instance.drain()
        drive.detach()
        report = result['report']
        assert not list((second / 'save').iterdir())
        assert result['partial'] and 0 < report['saved'] == len(output_files(first / 'save')) < 150
        assert report['remaining'] + report['writeErrors'] + report['saved'] == 169
        assert report['remaining'] >= 19 and not result['assigned']
        # Release the volume lease, but keep the user's selection available.
        assert result['selected'] == 169
        retry = root / 'retry'
        retry.mkdir()
        instance.call('save', directory=str(retry))
        assert instance.drain()['report']['saved'] == len(output_files(retry)) == 169
        print('PASS multi-workspace interrupted batch and fresh destination', report['saved'])
    finally:
        instance.close()


if __name__ == '__main__':
    cases = dict(inputs=inputs, opening=opening, outputs=outputs, readers=readers, workspace=workspace,
                 desktop=desktop, conversion=conversion, queued=queued, archive=archive,
                 references=references)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--case', choices=cases)
    args = parser.parse_args()
    build = args.build.resolve()
    exe = build / 'Release/openmailstudio-workspace.exe'
    builder = build / 'tests/Release/cli_fixture_builder.exe'
    with tempfile.TemporaryDirectory(prefix='OpenMailStudio-detach-') as tmp:
        root = Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
        first, second = root / 'first', root / 'second'
        first.mkdir()
        second.mkdir()
        for case in ([args.case] if args.case else cases):
            with TestDrive(root) as drive:
                cases[case](root, drive, first, second)
            assert drive.free(drive.name)
