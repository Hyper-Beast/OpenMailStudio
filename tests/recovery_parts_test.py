"""Damage only disposable, locally generated PSTs. Check the full rebuild and EML content."""
from collections import Counter
from email import policy
from email.parser import BytesParser
import hashlib
import io
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

from pst_recovery_test import Worker, crc, prepare_with_progress
from tools.check_recovery_scale import lookup


def generate(root, name, mode, count):
    path = root / (name + '.pst')
    subprocess.run([builder, path, mode, str(count)], check=True, stdout=subprocess.DEVNULL)
    return path.read_bytes()


def location(data):
    reader = io.BytesIO(data)
    nbt, bbt = struct.unpack_from('<Q8xQ', data, 224)

    def node(serial):
        nid = ((65536 + serial) << 5) | 4
        return lookup(reader, nbt, nid, '<QQQI')[1:3]

    def block(bid):
        return lookup(reader, bbt, bid & ~1, '<QQHH')[1:3]
    return node, block


def resign(data, position, length):
    struct.pack_into('<I', data, position + ((length+79)//64)*64 - 12,
                     crc(data[position:position+length]))


def review(w, total):
    records = []
    for start in range(0, total, 64):
        page = w.call('review_page', offset=start, count=64)['data']
        assert page['total'] == total and page['offset'] == start
        assert len(page['items']) == min(total-start, 64)
        records.extend(page['items'])
    assert len({row['nid'] for row in records}) == total
    assert w.call('review_page', offset=total, count=1)['data']['items'] == []
    assert w.call('review_page', offset=total+1, count=1)['status'] == 'error'
    return records


def save_eml(w, path, nid):
    ticket = w.call('export_prepare', nid=nid, path=str(path), format='eml')
    assert ticket['status'] == 'ok', ticket
    assert w.call('export_commit', token=ticket['data']['token'])['status'] == 'ok'
    return BytesParser(policy=policy.default).parsebytes(path.read_bytes())


def check_read_failure(root):
    import msvcrt

    # The last folder is reached only after 2,048 ordinary messages. Lock a
    # single byte after the physical scan so only the later lookup fails.
    count = 2048 + 32
    data = bytearray(generate(root, 'read-fault', '--dense-recovery', count))
    node, block = location(data)
    first = ((65536 + 2049) << 5) | 4
    rows = struct.pack('<IIII', first, 0, first + 32, 1)  # [MS-PST] 2.3.4.3
    assert data.count(rows) == 1
    # [MS-PST] 2.2.2.8.3.3.1.1-2. Remove the first attachment SLENTRY.
    directory, length = block(node(count)[1])
    assert data[directory+8] == 0x25
    pc, _ = block(struct.unpack_from('<Q', data, directory+16)[0])
    data[directory+2] -= 1
    data[directory+8:directory+length] = data[directory+32:directory+length] + bytes(24)
    resign(data, directory, length)
    path = root / 'locked.pst'
    path.write_bytes(data)
    # Exercise the detached Row Matrix when the NBT has been lost, too.
    # Lock its last row beyond the preceding table's read-ahead window.
    # [MS-PST] 2.2.2.8, 2.3.4.4. The fixture's matrix is one external block.
    matrix, = [i for i in range(0, len(data), 64) if data.startswith(rows[:4], i)]
    last_row = data.index(struct.pack('<I', first + 31*32), matrix)
    missing = root / 'no-index.pst'
    orphan = bytearray(data)
    # [MS-PST] 2.2.2.7.1, 3.4. Check page CRC before clearing NBT pages.
    for pos in range(0, len(data), 512):
        if (data[pos+496:pos+498] == b'\x81\x81'
                and struct.unpack_from('<I', data, pos+500)[0] == crc(data[pos:pos+496])):
            orphan[pos:pos+512] = bytes(512)
    missing.write_bytes(orphan)
    w = Worker(cli, receive_timeout=120)
    try:
        w.call('hello')
        for source, position in ((path, data.index(rows)), (path, pc), (missing, last_row)):
            with source.open('rb', buffering=0) as lock:
                w.send('open', path=str(source), recover=True, recovery_mode='deep', progress=True)
                locked = False
                while True:
                    r = w.receive(allow_progress=True)
                    if r['done']:
                        break
                    if not locked and r['data']['step'] == 3:  # walk_pages
                        lock.seek(position)
                        msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
                        locked = True
                assert locked and r['status'] == 'error', r
                assert r['data']['kind'] == 'io' and r['data']['code'] == 'FileReader.read', r
        # Closing the handles releases the locks. The same worker can retry
        # and recover the detached attachment without touching the input.
        r = w.call('open', path=str(path), recover=True, recovery_mode='deep')
        stats = r['data']['recovery']
        assert stats['confirmed'] == count and stats['repaired_attachments'] == 1, stats
        assert path.read_bytes() == data and missing.read_bytes() == orphan
    finally:
        w.close()


def scan(root, name, data, count, expected, reasons, *, rebuild=False, mode='deep'):
    path = root / (name + '.pst')
    path.write_bytes(data)
    digest = hashlib.sha256(data).digest()
    w = Worker(cli, receive_timeout=120)
    try:
        w.call('hello')
        opt = {} if mode == 'strict' else dict(recovery_mode=mode)
        r = w.call('open', path=str(path), recover=True, **opt)
        assert r['status'] == 'ok', (name, r)
        stats = r['data']['recovery']
        print(name, stats, flush=True)
        assert stats['confirmed'] == expected and stats['unreadable'] == count-expected
        assert not stats.get('partial')
        assert 'recovery_review' not in r['data']
        rows = review(w, r['data'].get('review_count', 0))
        assert Counter(row['reason'] for row in rows) == Counter(reasons), rows[:5]
        if reasons.get('unreadable'):
            skipped = next(row for row in rows if row['reason'] == 'unreadable')
            assert w.call('item', nid=skipped['nid'])['status'] == 'error'
        if count > 2048:
            assert {row['subject'] for row in rows} == {f'Scale message {i}' for i in range(1, count+1)}
            last = rows[-1]
            eml = save_eml(w, root / (name + '.eml'), last['nid'])
            assert str(eml['Subject']) == last['subject']
            assert not list(eml.iter_attachments())
        if not rebuild:
            return
        output = root / (name + '-out.pst')
        prep = prepare_with_progress(w, output, expected)
        assert w.call('export_commit', token=prep['data']['token'])['status'] == 'ok'
        assert w.call('open', path=str(output))['status'] == 'ok'
        assert w.call('review_page', offset=0, count=1)['status'] == 'error'
        folders = w.call('folders', offset=0, count=64)['data']['folders']
        folder, = [f for f in folders if f['normal']]
        items = w.call('page', nid=folder['nid'], offset=0, count=64, associated=False)['data']['items']
        assert len(items) == expected
        # Three identical names. Check order and content, including the inline sibling.
        second = next(row for row in items if row['subject'] == 'Recovery sample B')
        eml = save_eml(w, root / (name + '.eml'), second['nid'])
        parts = list(eml.iter_attachments())
        assert [p.get_filename() for p in parts] == ['synthetic.bin'] * 3
        assert [p.get_payload(decode=True) for p in parts] == [b'i'*12000, b'j'*12000, b'k'*16]
        return hashlib.sha256(output.read_bytes()).digest()
    finally:
        w.close()
        assert hashlib.sha256(path.read_bytes()).digest() == digest


def main(root):
    plain = generate(root, 'mixed', '--recovery-parts', 4)
    node, block = location(plain)
    original = scan(root, 'intact', plain, 4, 4, {}, rebuild=True)
    # No attachment, duplicate filenames, one external block, then a leaf in
    # the last XBLOCK of a 34 MiB XXBLOCK. No changes to stored checksums.
    damage = bytearray(plain)
    message, _ = block(node(1)[0])
    assert damage[message+2:message+4] == b'\xec\xbc'
    damage[message+3] ^= 0x40
    damage[plain.index(b'j'*2000)+123] ^= 1
    damage[plain.index(b'm'*2000)+555] ^= 8
    damage[plain.rindex(b'q'*500)+200] ^= 2
    assert scan(root, 'four', damage, 4, 4, {'bit': 4}, rebuild=True) == original
    scan(root, 'strict-four', damage, 4, 0, {'unreadable': 4}, mode='strict')
    damage[plain.index(b'i'*2000)+23] ^= 2
    scan(root, 'two-broken-parts', damage, 4, 3, {'bit': 3, 'unreadable': 1})

    # Reconnect only a unique absent row. An already populated, same-size
    # attachment may never be reused to fill a second row.
    small = generate(root, 'several', '--recovery-parts', 2)
    node, block = location(small)
    original = scan(root, 'small', small, 2, 2, {}, rebuild=True)
    start, cb = block(node(2)[1])
    assert small[start+2] == 6 and small[start+32] == 0x45
    orphan = bytearray(small)
    orphan[start+2] -= 1
    orphan[start+32:start+cb] = orphan[start+56:start+cb] + bytes(24)
    resign(orphan, start, cb)
    assert scan(root, 'link', orphan, 2, 2, {'link': 1}, rebuild=True) == original
    orphan[start+2] -= 1
    orphan[start+8:start+cb] = orphan[start+32:start+cb] + bytes(24)
    resign(orphan, start, cb)
    scan(root, 'ambiguous', orphan, 2, 1, {'unreadable': 1})

    tag = bytearray(small)
    pc, length = block(struct.unpack_from('<Q', small, start+40)[0])
    tag[small.index(bytes.fromhex('01370201'), pc, pc+length)] = 0
    resign(tag, pc, length)
    assert scan(root, 'tag', tag, 2, 2, {'link': 1}, rebuild=True) == original

    # One independently verified error on each of more than 2,048 items.
    count = 2053
    many = bytearray(generate(root, 'many', '--dense-mailbox', count))
    node, block = location(many)
    for i in range(1, count+1):
        start, _ = block(node(i)[0])
        assert many[start+2:start+4] == b'\xec\xbc'
        many[start+3] ^= 0x40
    scan(root, 'many-bits', many, count, count, {'bit': count})


if __name__ == '__main__':
    builder, cli = sys.argv[1:3]
    with TemporaryDirectory() as directory:
        main(Path(directory))
        check_read_failure(Path(directory))
