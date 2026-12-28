"""Reopen exports through ordinary drive paths even without system-wide long paths."""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from browse_worker_test import Worker
from mcp_test import Client, run


def disk(path):
    # Only the test's filesystem checks and cleanup need extended paths.
    return Path('\\\\?\\' + str(path))


def check(exe, builder, root):
    os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / 'state')
    sample = root / 'sample.pst'
    subprocess.run([builder, sample, '--center', '19'], check=True, stdout=subprocess.DEVNULL)
    names = root / 'names.pst'
    subprocess.run([builder, names, '--archive-names', '3'], check=True, stdout=subprocess.DEVNULL)
    deep = root / ('归档' * 40) / ('a' * 90) / ('b' * 90)
    original = deep / '邮箱.pst'
    disk(deep).mkdir(parents=True)
    shutil.copyfile(sample, disk(original))
    out = deep / '导出'
    with Client(exe) as client:
        # An internal I/O spelling is not a public input or a returned path.
        run(client, 'find_mailboxes', 'failed', path=str(disk(original)))
        found = run(client, 'find_mailboxes', path=str(deep.parent.parent), recursive=True)
        assert found['total'] == 1
        key = found['rows'][0]['source']
        assert run(client, 'check_pst', source=str(original))['clean']
        messages = run(client, 'search_messages', sources=[key], view='count')
        assert messages['total'] == 19
        selection = dict(resultId=messages['resultId'], directory=str(out))
        saved = []
        for fmt in ('eml', 'msg'):
            first = run(client, 'export_messages', format=fmt, requestId=fmt, **selection)
            assert first['saved'] == 19
            file = Path(first['outputs'][0])
            assert file.parent == out and len(str(file)) > 260
            saved.append(file)
            before = disk(file).read_bytes()
            again = run(client, 'export_messages', format=fmt, requestId=fmt+'-2', **selection)
            assert again['saved'] == 19 and len(list(disk(out).glob('*.'+fmt))) == 38
            assert disk(file).read_bytes() == before
        manifest = run(client, 'export_manifest', requestId='csv', **selection)
        assert disk(manifest['outputs'][0]).read_bytes().startswith(b'\xef\xbb\xbfmailbox,')
        files = run(client, 'export_attachments', requestId='attachments', **selection)
        assert files['saved'] == 19 and all(disk(f).is_file() for f in files['outputs'])
        options = dict(source=str(names), output=str(out / 'split.pst'), mode='folder')
        parts = run(client, 'split_pst', requestId='split', **options)
        assert parts['saved'] == 6 and len(parts['outputs']) == 6
        for part in parts['outputs']:
            report = json.loads(disk(part+'.report.json').read_text(encoding='utf-8'))
            assert report['converted_normal'] == 1 and Path(part).parent == out
        resumed = run(client, 'split_pst', requestId='resume', resume=True, **options)
        assert resumed['outputs'] == parts['outputs']
        longest = max(parts['outputs'], key=len)
        assert run(client, 'check_pst', source=longest)['clean']
    with contextlib.closing(Worker(exe)) as worker:
        worker.call('hello')
        for path in [original, *saved]:
            opened = worker.call('open', path=str(path))
            assert opened['status'] == 'ok', opened
            assert worker.snapshot == hashlib.sha256(disk(path).read_bytes()).hexdigest()
    assert disk(original).read_bytes() == sample.read_bytes()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir=disk(tempfile.gettempdir())) as tmp:
        check(sys.argv[1], sys.argv[2], Path(tmp[4:]))
