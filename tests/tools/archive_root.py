"""Opt-in integration test. Use a writable Windows drive root and generated inputs only."""
import json
from datetime import datetime
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pst_recovery_test import Worker, header, prepare_with_progress
from shared_conversion_test import convert


def verify(build, drive):
    assert drive.is_absolute() and drive == Path(drive.anchor) and len(drive.drive) == 2
    exe = build / 'Release/openmailstudio-workspace.exe'
    builder = build / 'tests/Release/cli_fixture_builder.exe'
    prefix = 'OpenMailStudio-QA-' + uuid.uuid4().hex

    def target(label):
        return drive / (prefix + '-' + label + '.pst')

    def cleanup(path):
        assert path.parent == drive and path.name.startswith(prefix + '-')
        for suffix in ('', '.report.json', '.items.jsonl'):
            Path(str(path) + suffix).unlink(missing_ok=True)
        work = Path(str(path) + '.work')
        if work.exists() and not work.is_symlink() and not work.is_junction():
            for leaf in ('run.lock', 'manifest.bin', 'data.bin', 'journal.bin', 'publication.bin',
                         'completion.bin'):
                (work / leaf).unlink(missing_ok=True)
            work.rmdir()

    def invoke(request):
        p = subprocess.run([exe, '--archive-worker'], input=(json.dumps(request)+'\n').encode(),
                           capture_output=True, timeout=60)
        result = json.loads(p.stdout.splitlines()[-1])
        assert result['exit'] == p.returncode == 0, result
        return result

    with tempfile.TemporaryDirectory() as tmp:
        a, b, ost = [Path(tmp) / s for s in ('a.pst', 'b.pst', 'c.ost')]
        for source in (a, b, ost):
            subprocess.run([builder, source, '--archive', '2' if source == b else '3'],
                           check=True, stdout=subprocess.DEVNULL)
        full = target('full')
        print('full and resume', convert(exe, ost, full, 0))
        cleanup(full)
        same = datetime.fromisoformat('2023-12-31T23:59:59+00:00').astimezone().year == 2024
        leap = datetime.fromisoformat('2024-02-29T00:00:00+00:00').astimezone().date().isoformat()
        years = ['2024', 'undated'] if same else ['2023', '2024', 'undated']
        for mode, sources, counts in [('select', [ost], [1]), ('merge', [a, b], [5]),
                                      ('year', [a], [2, 1] if same else [1, 1, 1])]:
            options = dict(mode=mode)
            q = dict(action='preview', options=options, paths=list(map(str, sources)),
                     output=str(target(mode)))
            if mode == 'select':
                info = invoke(dict(q, action='folders'))
                options.update(snapshot=info['sources'][0]['hash'], complete=True, all=True,
                               folders=[], **{'from': leap, 'until': leap})
            plan = invoke(q)
            files = [target(mode + '-' + n) for n in years] if mode == 'year' else [target(mode)]
            assert [v['name'] for v in plan['volumes']] == [p.name for p in files]
            q.update(action='execute', digest=plan['digest'], destinationId=plan['destinationId'])
            result = invoke(q)
            assert [row['written'] for row in result['results']] == counts
            assert invoke(dict(q, resume=True))['results'] == result['results']
            for path in files:
                assert path.is_file()
                cleanup(path)
            print(mode, counts, 'and resume OK')
        damaged = Path(tmp) / 'damaged.pst'
        data = bytearray(a.read_bytes())
        struct.pack_into('<Q', data, 0xe0, 512)
        header(data)
        damaged.write_bytes(data)
        worker = Worker(exe)
        rebuilt = target('rebuilt')
        try:
            worker.call('hello')
            stats = worker.call('open', path=str(damaged), recover=True)['data']['recovery']
            assert stats['confirmed'] == 3
            result = prepare_with_progress(worker, rebuilt, 3)
            assert worker.call('export_commit', token=result['data']['token'])['status'] == 'ok'
            assert worker.call('open', path=str(rebuilt))['status'] == 'ok'
            folders = worker.call('folders', offset=0, count=64)['data']['folders']
            assert sum(f['normal'] for f in folders) == 3
            assert damaged.read_bytes() == data
        finally:
            worker.close()
        cleanup(rebuilt)
        print('rebuild and reopen OK')


if __name__ == '__main__':
    verify(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
