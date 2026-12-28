"""Only generated mail. Exercise the same local attachment RowID across messages."""
import email.policy
import json
import struct
import subprocess
import sys
import tempfile
from email.parser import BytesParser
from pathlib import Path

from browse_worker_test import Worker
from pst_recovery_test import crc


def run(builder, exe, root):
    source = root / 'review.pst'
    layout = json.loads(subprocess.check_output([builder, source, '--attachment-review', '7']))
    original = source.read_bytes()
    worker = Worker(exe)

    def call(op, **params):
        reply = worker.call(op, **params)
        assert reply['status'] == 'ok', (op, reply)
        return reply['data']

    try:
        call('hello')
        call('open', path=str(source))
        folder = next(f for f in call('folders', offset=0, count=64)['folders'] if f['normal'])
        rows = call('page', nid=folder['nid'], offset=0, count=64, associated=False)['items']
        ids = {r['subject'][-1]: r['nid'] for r in rows}
        for label, name, mime in [('A', 'row-only.pdf', 'application/pdf'),
                                  ('B', 'synthetic.bin', 'application/octet-stream'),
                                  ('C', '', None), ('D', 'x' * 2300 + '.pdf', 'application/pdf')]:
            nid = ids[label]
            part, = call('item', nid=nid)['attachments']
            if label == 'D':
                assert part['state'] == 'truncated' and name.startswith(part['name']) and part['name']
            else:
                assert part['name'] == name, (label, part)
            assert part.get('name_from_row', False) == (label in 'AD'), part
            assert part.get('mime_from_row', False) == (label in 'ACD'), part
            assert part.get('metadata_conflict', False) == (label in 'BC'), part
            dest = root / (label + '.eml')
            reply = worker.call('export_prepare', nid=nid, path=str(dest), format='eml')
            if label == 'C':
                assert reply['status'] == 'error' and not dest.exists(), reply
                continue
            assert reply['status'] == 'ok', reply
            call('export_commit', token=reply['data']['token'])
            message = BytesParser(policy=email.policy.default).parsebytes(dest.read_bytes())
            attachment, = message.iter_attachments()
            assert attachment.get_filename() == name, label
            assert attachment.get_content_type() == mime, label
            assert attachment.get_payload(decode=True) == b'Z' * 12000
        assert call('stats')['attachment_payload_reads'] == 0
        stats = call('open', path=str(source), recover=True)['recovery']
        assert (stats['confirmed'], stats['unreadable']) == (6, 1), stats
        rebuilt = root / 'review-rebuilt.pst'
        prepared = call('export_prepare', nid=0, path=str(rebuilt), format='pst')
        assert not rebuilt.exists()
        call('export_commit', token=prepared['token'])
        assert rebuilt.read_bytes().count('IPF.Note.Review'.encode('utf-16-le')) == 2
        call('open', path=str(rebuilt))
        output = next(f for f in call('folders', offset=0, count=64)['folders'] if f['normal'])
        items = call('page', nid=output['nid'], offset=0, count=64, associated=False)['items']
        assert sorted(r['subject'][-1] for r in items) == list('ABCDEG')
        # MS-PST 2.3.4.3.1. Only G has two entries in its Attachment
        # RowIndex. Duplicate the local key while preserving both slot numbers.
        data = bytearray(original)
        keys = struct.pack('<IIII', 0x25, 0, 0x45, 1)
        assert data.count(keys) == 1
        key = data.index(keys)
        block, = [b for b in layout['blocks'] if b['ib'] <= key < b['ib'] + b['cb']]
        start, size = block['ib'], block['cb']
        struct.pack_into('<I', data, key + 8, 0x25)
        trailer_crc = start + ((size + 16 + 63) // 64) * 64 - 12
        struct.pack_into('<I', data, trailer_crc, crc(data[start:start + size]))
        duplicate = root / 'duplicate.pst'
        duplicate.write_bytes(data)
        call('open', path=str(duplicate))
        detail = call('item', nid=ids['G'])
        assert detail['attachments_state'] == 'unavailable'
        assert len(detail['attachments']) == 2
        stats = call('open', path=str(duplicate), recover=True)['recovery']
        assert (stats['confirmed'], stats['unreadable']) == (5, 2), stats
    finally:
        worker.close()
    assert source.read_bytes() == original


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(sys.argv[1], sys.argv[2], Path(tmp))
