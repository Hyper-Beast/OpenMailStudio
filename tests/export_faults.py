"""Check uncertain publication, disk-full handling and the unmodified source."""
from contextlib import closing
import hashlib
import os
from pathlib import Path
import sqlite3
import stat
import subprocess
import sys
import tempfile

from eml_export_test import Worker
from mcp_test import Client, run


def stamp(path):
    s = path.stat()
    return (s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_file_attributes,
            s.st_nlink, hashlib.sha256(path.read_bytes()).digest())


def publication(driver, root, source):
    out = root / 'pending'
    out.mkdir()
    note = out / 'unrelated.tmp'
    note.write_bytes(b'keep')
    old = stamp(note)
    os.environ['OPENMAILSTUDIO_TEST_PENDING_DIR'] = str(out)
    try:
        with Client(driver) as client:
            rows = run(client, 'search_messages', sources=[str(source)], view='count')
            assert rows['total'] == 19
            for fmt in ('eml', 'msg'):
                args = dict(requestId='lost-' + fmt, directory=str(out),
                            resultId=rows['resultId'], format=fmt)
                report = run(client, 'export_messages', 'partial', **args)
                assert report['exportError'] == 'reconcile_output'
                assert report['perSource'][0]['exportError'] == 'reconcile_output'
                assert Path(report['unverifiedOutput']).parent == out
                assert report['remaining'] == report['selected'] == 19
                assert report['saved'] == report['processed'] == 0
                assert report['readFailed'] == report['writeFailed'] == 0
                assert not report['failures'] and not report['outputs']
                assert client.call('export_messages', **args) == report
                with closing(sqlite3.connect(root / 'state/activity.db')) as db:
                    row = db.execute('SELECT state,saved,error FROM activity WHERE k=?',
                                     (report['jobId'],)).fetchone()
                    assert row == ('partial', 0, 'reconcile_output')
            repair = run(client, 'repair_pst', 'failed', source=str(source),
                         output=str(out / 'restored.pst'), requestId='repair')
            assert repair['error'] == 'reconcile_output' and not repair['retryable']
    finally:
        del os.environ['OPENMAILSTUDIO_TEST_PENDING_DIR']
    assert list(out.iterdir()) == [note] and stamp(note) == old


def protect(exe, root, source):
    aliases = [source, source.with_suffix('.PST')]
    link = root / 'alias.pst'
    try:
        os.link(source, link)
    except OSError as error:
        if error.winerror not in (1, 50):  # Volumes without hard links.
            raise
    else:
        aliases.append(link)
    for readonly in (False, True):
        if readonly:
            source.chmod(stat.S_IREAD)
        original = stamp(source)
        with closing(Worker(exe)) as reader:
            assert reader.call('hello')['status'] == 'ok'
            assert reader.call('open', path=str(source))['status'] == 'ok'
            folders = reader.call('folders', offset=0, count=64)['data']['folders']
            folder = next(f for f in folders if f['normal'])
            page = reader.call('page', nid=folder['nid'], associated=False, offset=0, count=64)
            mid = page['data']['items'][0]['nid']
            for fmt in ('eml', 'msg'):
                def prepare(path):
                    return reader.call('export_prepare', nid=mid, path=str(path), format=fmt)
                for path in aliases:
                    assert prepare(path)['status'] == 'error'
                target = root / (str(readonly) + '.' + fmt)
                ticket = prepare(target)['data']['token']
                assert reader.call('export_abort', token=ticket)['status'] == 'ok'
                assert not target.exists()
                ticket = prepare(target)['data']['token']
                target.write_bytes(b'taken after prepare')
                guard = stamp(target)
                assert reader.call('export_commit', token=ticket)['status'] == 'error'
                assert stamp(target) == guard and stamp(source) == original
        with Client(exe) as client:
            for i, alias in enumerate(aliases):
                report = run(client, 'repair_pst', 'failed', source=str(source),
                             output=str(alias), requestId=f'protect-{readonly}-{i}')
                assert report['error'] == 'target_exists'
        assert stamp(source) == original and not list(root.glob('*.tmp'))


def check(exe, driver, builder, root):
    os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
    source = root / 'original.pst'
    subprocess.run([builder, source, '--center', '19'], check=True, stdout=subprocess.DEVNULL)
    before = stamp(source)
    subprocess.run([driver, '--errors', root], check=True)
    for option in ('--mail', '--files'):
        out = root / option
        out.mkdir()
        subprocess.run([driver, option, source, out], check=True)
        saved, = out.iterdir()
        assert saved.is_file() and saved.suffix != '.tmp'
    publication(driver, root, source)
    assert stamp(source) == before
    try:
        protect(exe, root, source)
    finally:
        source.chmod(stat.S_IWRITE | stat.S_IREAD)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='export-faults-') as tmp:
        check(*sys.argv[1:], Path(tmp))
