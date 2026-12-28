"""Kill only test processes and damage only synthetic staged files. Requires tests on PYTHONPATH."""
from contextlib import closing
import argparse
import hashlib
import json
import os
from pathlib import Path
import random
import sqlite3
import subprocess
import sys
import tempfile
import time

import psutil

from mcp_test import Client, run


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def inventory(root):
    return {p.relative_to(root): (p.stat().st_ino, digest(p))
            for p in root.rglob('*') if p.is_file()}


class Conversion:
    def __init__(self, folder):
        self.root = folder
        self.root.mkdir()
        self.out = folder / 'converted.pst'
        self.work = folder / 'converted.pst.work'
        self.report = folder / 'converted.pst.report.json'
        self.items = folder / 'converted.pst.items.jsonl'
        self.journal = self.work / 'journal.bin'

    def command(self, resume):
        return [exe, '--events-json', *(['--resume'] if resume else []), source, self.out]

    def finish(self, resume=True):
        result = subprocess.run(self.command(resume), capture_output=True, timeout=120)
        event = json.loads(result.stdout.splitlines()[-1])
        assert result.returncode == event['exit_code'] == 0
        assert event['event'] == 'result' and event['status'] == 'complete'
        report = json.loads(self.report.read_bytes())
        assert report == event['report']
        assert report['source_sha256'] == original == digest(source)
        assert report['terminal'] == report['items'] == report['converted_normal'] == count
        assert report['internal_verification'] == 'passed'
        assert report['output_verified'] == report['committed']
        assert report['pst_bytes'] == self.out.stat().st_size
        return event

    def refuse(self):
        before = inventory(self.root)
        result = subprocess.run(self.command(True), capture_output=True, timeout=120)
        event = json.loads(result.stdout.splitlines()[-1])
        assert result.returncode == event['exit_code'] == 1
        assert event['event'] == 'result' and event['status'] == 'failed'
        assert before == inventory(self.root), 'failed resume changed the evidence'

    def interrupt(self, assembly=False, block=None, *, resume=False, minimum=16000):
        with subprocess.Popen(self.command(resume), stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL) as proc:
            try:
                watch = self.work / 'candidate.tmp' if assembly else self.journal
                deadline = time.monotonic() + 60
                while not watch.exists() or watch.stat().st_size < minimum:
                    assert proc.poll() is None and time.monotonic() < deadline
                    time.sleep(.001)
                if block is None:
                    psutil.Process(proc.pid).suspend()
                    proc.kill()
                    proc.wait(timeout=10)
                    assert not any(p.exists() for p in (self.out, self.items, self.report))
                else:
                    # Force a real no-overwrite failure between publication renames.
                    with block.open('xb') as stream:
                        stream.write(b'occupied')
                    stdout, _ = proc.communicate(timeout=120)
                    assert proc.returncode == json.loads(stdout.splitlines()[-1])['exit_code'] == 1
                    assert self.out.is_file() and block.read_bytes() == b'occupied'
            finally:
                if proc.poll() is None:
                    proc.kill()

    def verify_recovery(self):
        event = self.finish()
        assert self.out.read_bytes() == control.out.read_bytes()
        assert self.items.read_bytes() == control.items.read_bytes()
        published = inventory(self.root)
        assert self.finish() == event and inventory(self.root) == published
        print('PASS', self.root.name, 'PST and item ledger byte-identical, replay unchanged', flush=True)


def staged_faults():
    task = Conversion(root / 'journal-tail')
    task.interrupt()
    # Preserve each file identity. Restore synthetic bytes in place between cases.
    for name in ('data.bin', 'journal.bin', 'manifest.bin', 'publication.bin'):
        file = task.work / name
        good = file.read_bytes()
        file.write_bytes(good[:8])
        task.refuse()
        changed = bytearray(good)
        changed[len(good) // 4] ^= 1
        file.write_bytes(changed)
        task.refuse()
        file.write_bytes(good)
    print('PASS eight damaged staging cases refused with file identities and bytes preserved')
    # The last frame is incomplete. Uncommitted staged payload may also be present.
    with task.journal.open('r+b') as stream:
        stream.truncate(task.journal.stat().st_size - 1)
    with (task.work / 'data.bin').open('ab') as stream:
        stream.write(b'uncommitted tail')
    task.verify_recovery()
    for path in (task.work / 'completion.bin', task.report, task.items, task.out):
        good = path.read_bytes()
        path.write_bytes(good[:-1])
        task.refuse()
        path.write_bytes(good)
        task.finish()
    print('PASS truncated completion, report, item ledger and PST all refused')
    task = Conversion(root / 'assembly')
    task.interrupt(assembly=True)
    task.verify_recovery()


def publication_faults():
    for stage in ('report', 'items'):
        task = Conversion(root / ('before-' + stage))
        occupied = task.report if stage == 'report' else task.items
        task.interrupt(block=occupied)
        published = task.out.stat()
        task.refuse()
        assert occupied.read_bytes() == b'occupied'
        occupied.rename(task.root / 'occupied-by-test')
        # Simulate a torn append to the final publication marker, leaving
        # the complete ready record and the already published prefix intact.
        with (task.work / 'publication.bin').open('ab') as stream:
            stream.write(b'interrupted')
        task.verify_recovery()
        after = task.out.stat()
        assert (published.st_ino, published.st_mtime_ns) == (after.st_ino, after.st_mtime_ns)


def repeated_crashes(cycles):
    # Exercise different transaction and assembly boundaries on separate runs.
    # Every interruption kills a child launched for this synthetic destination.
    rng = random.Random(7319)
    for i in range(cycles):
        task = Conversion(root / ('repeated-' + str(i)))
        task.interrupt(minimum=rng.randint(2048, 8192))
        prior = task.journal.stat().st_size
        other = task.work / 'keep-this-note.txt'
        other.write_bytes(b'unrelated file')
        note = other.stat().st_ino
        task.interrupt(resume=True, minimum=prior + rng.randint(4096, 12000))
        assert task.journal.stat().st_size > prior
        task.interrupt(resume=True, assembly=True,
                       minimum=rng.randint(16384, control.out.stat().st_size // 2))
        task.verify_recovery()
        assert other.read_bytes() == b'unrelated file' and other.stat().st_ino == note
    if cycles:
        print('PASS repeated crashes', cycles * 3, 'forced exits,', cycles, 'intact recoveries')


def interrupted_history():
    out = root / 'exported'
    client = Client(exe)
    args = dict(directory=str(out), requestId='power-cut')
    try:
        result = run(client, 'search_attachments', sources=[str(source)], view='count')
        job = client.call('export_attachments', resultId=result['resultId'], waitMs=0, **args)
        process = psutil.Process(client.p.pid)
        deadline = time.monotonic() + 30
        while True:
            status = client.call('get_job_status', jobId=job['jobId'])
            assert status['status'] in ('queued', 'running') and time.monotonic() < deadline
            if status['processed'] >= 4:
                break
            time.sleep(.002)
        children = process.children(recursive=True)
        client.p.kill()
        client.p.wait(timeout=10)
        gone, alive = psutil.wait_procs(children, timeout=8)
        assert gone and not alive
    finally:
        if client.p.poll() is None:
            client.close()
        for stream in (client.p.stdin, client.p.stdout, client.p.stderr):
            stream.close()
    prefix = inventory(out)
    assert 4 <= len(prefix) < count and all(p.suffix != '.tmp' for p in prefix)

    # A small page cache forces SQLite to spill uncommitted pages to the
    # isolated database. Kill its writer before COMMIT, then let the real
    # application be the first process to open the hot rollback journal.
    db = root / 'state' / 'activity.db'
    writer = """import sqlite3,sys,time
db=sqlite3.connect(sys.argv[1])
db.execute("PRAGMA cache_size=3")
db.execute("PRAGMA synchronous=FULL")
db.execute("BEGIN IMMEDIATE")
db.execute("DELETE FROM receipts")
db.execute("DELETE FROM live")
db.execute("UPDATE activity SET state='succeeded', saved=9999")
db.execute("CREATE TABLE extra(data blob)")
db.execute("INSERT INTO extra VALUES(zeroblob(2097152))")
print("ready", flush=True)
time.sleep(60)
"""
    with subprocess.Popen([sys.executable, '-c', writer, db], stdout=subprocess.PIPE) as txn:
        try:
            assert txn.stdout.readline().strip() == b'ready'
        finally:
            txn.kill()
            txn.wait(timeout=5)
    assert db.with_name('activity.db-journal').stat().st_size > 512
    with Client(exe) as fresh:
        with closing(sqlite3.connect(db)) as conn:
            assert conn.execute('PRAGMA integrity_check').fetchone() == ('ok',)
            assert conn.execute("SELECT count(*) FROM sqlite_master WHERE name='extra'").fetchone() == (0,)
            state, saved, end = conn.execute('SELECT state,saved,z FROM activity WHERE k=?',
                                             (job['jobId'],)).fetchone()
            assert state == 'interrupted' and saved <= len(prefix) and end > 0
        page = run(fresh, 'search_attachments', sources=[str(source)], view='count')
        fresh.call('export_attachments', err='reconcile_output', resultId=page['resultId'], **args)
        assert inventory(out) == prefix
        target = root / 'clean'
        done = run(fresh, 'export_attachments', directory=str(target),
                   requestId='separate-test', resultId=page['resultId'])
        clean = inventory(target)
        assert done['saved'] == len(clean) == count
        assert all(clean[path][1] == stamp[1] for path, stamp in prefix.items())
    print('PASS interrupted history rolled back, reader exited, preserved', len(prefix),
          'intact files, duplicate request refused')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--cycles', type=int, default=0, help='Extra runs with three forced exits each')
    args = parser.parse_args()
    build = args.build.resolve()
    exe = build / 'Release/openmailstudio-workspace.exe'
    builder = build / 'tests/Release/cli_fixture_builder.exe'
    with tempfile.TemporaryDirectory(prefix='OpenMailStudio-power-test-') as tmp:
        root = Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
        count = 550
        source = root / 'synthetic.pst'
        subprocess.run([builder, source, '--center', str(count)], check=True, stdout=subprocess.DEVNULL)
        original = digest(source)
        control = Conversion(root / 'control')
        control.finish(resume=False)
        staged_faults()
        publication_faults()
        interrupted_history()
        repeated_crashes(args.cycles)
        assert digest(source) == original
