"""Generate and verify a larger synthetic damaged PST in a new directory."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pst_recovery_test import Worker, header


def check(worker, operation, **kwargs):
    reply = worker.call(operation, **kwargs)
    assert reply['status'] == 'ok', reply
    return reply['data']


def inspect_mail(worker):
    folders = check(worker, 'folders', offset=0, count=64)['folders']
    contents = {}
    for folder in folders:
        if not folder['normal']:
            continue
        subjects = []
        for offset in range(0, folder['normal'], 64):
            rows = check(worker, 'page', nid=folder['nid'], offset=offset, count=64, associated=False)['items']
            subjects.extend(r['subject'] for r in rows)
            item = check(worker, 'item', nid=rows[-1]['nid'])
            serial = rows[-1]['subject'].split()[-1]
            assert 'Synthetic archive message ' + serial in item['body']
            attachment = item['attachments'][0]
            # PidTagAttachSize includes the fixture's 38 bytes of attachment
            # properties. The binary stream below still contains 12,000 bytes.
            assert attachment['name'] == 'synthetic.bin' and attachment['size'] == 12038, attachment
            payload = check(worker, 'attachment_chunk', nid=rows[-1]['nid'], attachment=attachment['nid'], offset=0)
            num = int(serial)
            expected = bytes((i * 31 + num + (i // 257) * (num >> 8)) & 255 for i in range(12000))
            assert payload['total'] == 12000 and bytes.fromhex(payload['hex']) == expected
        assert len(subjects) == folder['normal'] and folder['name'] not in contents
        contents[folder['name']] = sorted(subjects)
    return contents


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('builder', type=Path)
    parser.add_argument('worker', type=Path)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    work = args.directory.resolve()
    work.mkdir(parents=True, exist_ok=False)
    count = 1200
    damaged = work / f'archive-{count}-damaged.pst'
    rebuilt = work / (damaged.stem + '_recovery.pst')
    subprocess.run([args.builder, damaged, '--recovery-bad', str(count)], check=True, stdout=subprocess.DEVNULL)
    # Same broken root reference as the small recovery corpus; preserve the root BID.
    with damaged.open('r+b') as f:
        data = bytearray(f.read(564))
        struct.pack_into('<Q', data, 0xe0, 512)
        header(data)
        f.seek(0)
        f.write(data)
    digest = hashlib.sha256(damaged.read_bytes()).hexdigest()
    worker = Worker(args.worker, receive_timeout=240)
    try:
        check(worker, 'hello')
        assert worker.call('open', path=str(damaged))['status'] == 'error'
        stats = check(worker, 'open', path=str(damaged), recover=True)['recovery']
        print('Scan:', stats, flush=True)
        assert (stats['confirmed'], stats['ambiguous'], stats['unreadable']) == (count-1, 0, 1)
        before = inspect_mail(worker)
        subjects = [s for group in before.values() for s in group]
        assert len(before) == 12 and len(subjects) == len(set(subjects)) == count-1
        prepared = check(worker, 'export_prepare', nid=0, format='pst', path=str(rebuilt))
        check(worker, 'export_commit', token=prepared['token'])
        check(worker, 'open', path=str(rebuilt))
        assert inspect_mail(worker) == before
    finally:
        worker.close()
    assert hashlib.sha256(damaged.read_bytes()).hexdigest() == digest
    print(f'{damaged.name}: {damaged.stat().st_size:,} bytes; SHA256 {digest}')
    print(f'{rebuilt.name}: ordinary open verified, {len(before)} folders, {len(subjects)} unique messages')


if __name__ == '__main__':
    main()
