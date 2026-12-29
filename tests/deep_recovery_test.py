"""Synthetic, offline recovery tests. Only copies inside the temporary directory are modified."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from collections import Counter
from email import policy
from email.parser import BytesParser
from tempfile import TemporaryDirectory

from pst_recovery_test import Worker, crc, prepare_with_progress


def ident(data, offset):
    return struct.unpack_from('<Q', data, offset)[0]


def sign_page(data, pos):
    sig = (pos ^ ident(data, pos + 504)) & 0xffffffff
    struct.pack_into('<HI', data, pos + 498, (sig ^ (sig >> 16)) & 0xffff,
                     crc(data[pos:pos + 496]))


def check(root, cli, name, data, expected, mode='deep', partial=False, groups=None):
    path = root / (name + '.pst')
    path.write_bytes(data)
    digest = hashlib.sha256(data).digest()
    worker = Worker(cli)
    try:
        worker.call('hello')
        options = dict(recovery_mode=mode, keep_partial=partial) if mode != 'strict' else {}
        result = worker.call('open', path=str(path), recover=True, **options)
        assert result['status'] == 'ok', (name, result)
        stats = result['data']['recovery']
        assert stats['confirmed'] == expected, (name, stats)
        if mode != 'strict':
            assert stats['mode'] == mode and stats['blocks'] > 0
        if not expected:
            return stats
        out = root / (name + '-out.pst')
        prepared = prepare_with_progress(worker, out, expected)
        assert worker.call('export_commit', token=prepared['data']['token'])['status'] == 'ok'
        for preview in (True, False):
            if not preview:
                assert worker.call('open', path=str(out))['status'] == 'ok'
            folders = worker.call('folders', offset=0, count=64)['data']['folders']
            populated = {f['name']: f for f in folders if f['normal']}
            assert sum(f['normal'] for f in populated.values()) == expected
            for label, count in (groups or {}).items():
                f = populated[label]
                assert f['normal'] == count
                rows = worker.call('page', nid=f['nid'], offset=0, count=64, associated=False)
                assert len(rows['data']['items']) == count
                for row in rows['data']['items']:
                    assert row['folder'] == f['nid']
                    detail = worker.call('item', nid=row['nid'])
                    assert detail['status'] == 'ok'
                    assert detail['data']['folder'] == f['nid']
                    if not preview and 'body only' in label:
                        assert not detail['data']['attachments']
        return stats
    finally:
        worker.close()
        assert hashlib.sha256(path.read_bytes()).digest() == digest


def check_embedded(builder, cli, root):
    # This fixture contains three embedded notes with their own tables and
    # multiblock payloads. Use an ordinary binary property in place of the
    # writer-generated, store-specific EntryID, keeping the PC keys sorted.
    fixture = root / 'nested.pst'
    layout = json.loads(subprocess.check_output([builder, fixture, '--center', 'embedded']))
    source = bytearray(fixture.read_bytes())
    title = 'Inside only'.encode('utf-16-le')
    outer = 'Outer private'.encode('utf-16-le')
    entry = struct.pack('<HH', 0x0fff, 0x0102)
    custom = struct.pack('<HH', 0x0ef0, 0x0102)
    size_tag = struct.pack('<HH', 0x0e08, 3)
    targets = []
    parents = []

    def replace_block(pos, body):
        source[pos:pos + len(body)] = body
        trailer = pos + ((len(body) + 16 + 63) // 64) * 64 - 16
        struct.pack_into('<I', source, trailer + 4, crc(body))

    for block in layout['blocks']:
        pos = block['ib']
        body = bytes(source[pos:pos + block['cb']])
        if body[2:4] != b'\xec\xbc' or entry not in body or (title not in body and outer not in body):
            continue
        assert body.count(entry) == body.count(size_tag) == 1
        original = body.replace(entry, custom)
        if title in body:
            targets.append((pos, original))
        else:
            parents.append(original)
        replace_block(pos, original)
    assert len(targets) == len(parents) == 3
    for mode in ('strict', 'deep'):
        name = 'embedded-' + mode
        check(root, cli, name, source, 21, mode)
        result = (root / (name + '-out.pst')).read_bytes()
        for _, original in targets:
            assert result.count(original) == sum(v == original for _, v in targets)
        for parent in parents:
            assert result.count(parent) == (parents.count(parent) if mode == 'deep' else 0)

    # A stale "has attachment" bit requires a fresh parent, but that must
    # not invalidate a fully verified embedded note inside it.
    parent = parents[0]
    pos = source.index(parent)
    flags = struct.pack('<HH', 0x0e07, 3)
    assert parent.count(flags) == 1
    changed = bytearray(parent)
    assert changed[changed.index(flags) + 4] & 0x10
    changed[changed.index(flags) + 4] &= ~0x10
    replace_block(pos, changed)
    check(root, cli, 'nested-flags', source, 21)
    fixed = (root / 'nested-flags-out.pst').read_bytes()
    assert changed not in fixed
    assert sum(fixed.count(p) for p in set(parents)) == 2
    for _, original in targets:
        assert fixed.count(original) == sum(v == original for _, v in targets)
    replace_block(pos, parent)

    # Stale size and source-specific EntryID must independently prevent raw
    # copying. Keep valid CRCs so both items remain readable for normal repair.
    first, second, third = targets
    wrong = bytearray(first[1])
    struct.pack_into('<I', wrong, wrong.index(size_tag) + 4, 123)
    replace_block(first[0], wrong)
    foreign = bytearray(second[1].replace(custom, entry))
    # The first allocation is the BTH header. The EntryID HID points at the
    # binary value in this single-page heap. Mark the source store GUID.
    hid = struct.unpack_from('<I', foreign, foreign.index(entry) + 4)[0]
    page = struct.unpack_from('<H', foreign)[0]
    offset = struct.unpack_from('<H', foreign, page + 4 + 2 * ((hid >> 5) - 1))[0]
    foreign[offset + 4:offset + 20] = b'old-store-guid!!'
    replace_block(second[0], foreign)
    check(root, cli, 'nested-repair', source, 21)
    repaired = (root / 'nested-repair-out.pst').read_bytes()
    assert wrong not in repaired and b'old-store-guid!!' not in repaired
    assert repaired.count(third[1]) == 1
    assert sum(repaired.count(p) for p in set(parents)) == 1
    assert repaired.count(title) >= 3


def attachment_inventory(root, cli, name):
    # Exercise normal open and EML extraction after saving. Counting rows
    # or hashing the set of attachments alone would miss a transposition.
    worker = Worker(cli)
    result = Counter()
    try:
        worker.call('hello')
        assert worker.call('open', path=str(root / (name + '.pst')))['status'] == 'ok'
        for folder in worker.call('folders', offset=0, count=64)['data']['folders']:
            if not folder['normal']:
                continue
            page = worker.call('page', nid=folder['nid'], offset=0, count=64, associated=False)
            for item in page['data']['items']:
                path = root / (name + '-' + str(item['nid']) + '.eml')
                prep = worker.call('export_prepare', nid=item['nid'], path=str(path), format='eml')
                assert worker.call('export_commit', token=prep['data']['token'])['status'] == 'ok'
                msg = BytesParser(policy=policy.default).parsebytes(path.read_bytes())
                part, = msg.iter_attachments()
                result[(str(msg['Subject']), hashlib.sha256(part.get_payload(decode=True)).digest())] += 1
    finally:
        worker.close()
    return result


def missing_index(builder, cli, root, data, layout):
    original = bytearray(data)
    directories = []

    def sign_block(pos, size):
        at = pos + ((size + 79) // 64) * 64 - 12
        struct.pack_into('<I', original, at, crc(original[pos:pos+size]))

    for block in layout['blocks']:
        pos, size = block['ib'], block['cb']
        body = original[pos:pos+size]
        if size >= 1024 and body == b'Z' * size:
            struct.pack_into('<Q', original, pos, pos)
            sign_block(pos, size)
        if body[:2] == b'\x02\x00' and size == 104 and ident(body, 32) == 0x5f:
            directories.append((pos, size))
    assert len(directories) == 24
    (root / 'fingerprints.pst').write_bytes(original)
    before = attachment_inventory(root, cli, 'fingerprints')
    assert len({digest for subject, digest in before}) == 24

    damaged = bytearray(original)
    damaged[0] ^= 1
    assert check(root, cli, 'magic', damaged, 24)['header_damaged']
    for name, offset in [('magic-crc', 4), ('magic-root', layout['nbt'])]:
        bad = bytearray(damaged)
        bad[offset] ^= 1
        path = root / (name + '.pst')
        path.write_bytes(bad)
        worker = Worker(cli)
        try:
            worker.call('hello')
            r = worker.call('open', path=str(path), recover=True, recovery_mode='deep')
            assert r['status'] == 'error' and r['data']['code'] == 'HEADER.dwMagic', r
        finally:
            worker.close()

    for kind, name in [(0x81, 'missing-nbt'), (0x80, 'missing-both')]:
        for pos in range(0, len(original), 512):
            if original[pos+496:pos+498] == bytes([kind, kind]):
                original[pos:pos+512] = bytes(512)
        stats = check(root, cli, name, original, 24, groups={'M7 synthetic corpus': 24})
        assert stats['reconstructed'] and stats['detached'] == 24
        assert before == attachment_inventory(root, cli, name + '-out')
    check(root, cli, 'missing-deleted', original, 0, 'deleted')
    check(root, cli, 'missing-strict', original, 0, 'strict')

    # Corrupt the allocation maps. Free and unverified candidates must
    # never become current messages merely because their CRCs still match.
    stale = bytearray(original)
    for pos in range(0, len(stale), 512):
        if stale[pos+496:pos+498] == b'\x84\x84':
            stale[pos+500] ^= 1
    check(root, cli, 'no-live-map', stale, 0)

    # Break two otherwise valid allocation runs by exchanging external
    # body references. Both directories still have the same overall size.
    (a, sa), (b, sb) = directories[:2]
    original[a+40:a+48], original[b+40:b+48] = original[b+40:b+48], original[a+40:a+48]
    sign_block(a, sa)
    sign_block(b, sb)
    flags = check(root, cli, 'incompatible-runs', original, 22, groups={'Uncertain origin': 22})
    assert flags['ambiguous'] >= 2
    after = attachment_inventory(root, cli, 'incompatible-runs-out')
    assert sum(after.values()) == 22 and not after - before
    short = root / 'short.pst'
    indexes = json.loads(subprocess.check_output([builder, short, '--recovery', '3']))
    check(root, cli, 'cut-in-index', short.read_bytes()[:indexes['nbt']+256], 3)


def main(builder, cli, root):
    check_embedded(builder, cli, root)
    source = root / 'pristine.pst'
    layout = json.loads(subprocess.check_output([builder, source, '--recovery', '24']))
    data = source.read_bytes()
    missing_index(builder, cli, root, data, layout)
    nbt = layout['nbt']
    assert data[nbt + 491] == 1
    no_bbt = bytearray(data)
    for pos in range(0, len(data), 512):
        if data[pos+496:pos+498] == b'\x80\x80':
            no_bbt[pos:pos+512] = bytes(512)
    check(root, cli, 'no-bbt-strict', no_bbt, 0, 'strict')
    check(root, cli, 'no-bbt', no_bbt, 24)
    no_bbt[nbt:nbt+512] = bytes(512)
    check(root, cli, 'no-roots', no_bbt, 24)
    no_bbt[4] ^= 1
    assert check(root, cli, 'crc', no_bbt, 24)['header_damaged']
    check(root, cli, 'no-deleted', data, 0, 'deleted')
    missing_map = bytearray(data)
    first = ident(data, nbt + 16)
    entry = next(first + i*32 for i in range(data[first+488]) if ident(data, first+i*32) == 97)
    struct.pack_into('<Q', missing_map, entry, 98)
    sign_page(missing_map, first)
    check(root, cli, 'no-map', missing_map, 24)
    # Preserve a real prior leaf outside the tree. Only one ID is new. All
    # other rows are duplicates and must stay out of deleted-mail recovery.
    leaf = ident(data, nbt + (data[nbt+488]-1)*24 + 16)
    last = leaf + (data[leaf+488]-1)*32
    assert ident(data, last) & 31 == 4
    history = bytearray(data)
    history.extend(data[leaf:leaf+512])
    struct.pack_into('<Q', history, len(data) + last - leaf, ident(data, last)+32)
    struct.pack_into('<Q', history, len(data) + 504, 0x10000001)
    sign_page(history, len(data))
    check(root, cli, 'history-deep', history, 24)
    check(root, cli, 'history-deleted', history, 1, 'deleted', groups={'Possibly deleted': 1})
    history[-512] ^= 1
    check(root, cli, 'history-bad-crc', history, 0, 'deleted')
    # A still reachable node absent from the readable contents table.
    moved = bytearray(data)
    struct.pack_into('<Q', moved, last, ident(data, last)+32)
    sign_page(moved, leaf)
    check(root, cli, 'unlisted', moved, 1, 'deleted', groups={'Possibly deleted': 1})
    check(root, cli, 'listed', moved, 23)
    broken = bytearray(data)
    block = next(b for b in layout['blocks'] if b['cb'] >= 1024 and
                 data[b['ib']:b['ib']+b['cb']] == b'Z'*b['cb'])
    broken[block['ib']] ^= 1
    check(root, cli, 'bad-attachment', broken, 23)
    stats = check(root, cli, 'partial', broken, 24, partial=True, groups={'Partial - body only': 1})
    assert stats['partial'] == 1 and stats['bad_blocks'] >= 1


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        main(sys.argv[1], sys.argv[2], Path(directory))
