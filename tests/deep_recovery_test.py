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
        count = result['data'].get('review_count', 0)
        review = worker.call('review_page', offset=0, count=64)['data']['items']
        assert len(review) == count and len({r['nid'] for r in review}) == count
        reasons = Counter(r['reason'] for r in review)
        assert reasons['unreadable'] + reasons['write'] == stats['unreadable']
        assert reasons['body'] == stats.get('partial', 0)
        for row in review:
            if row['reason'] in ('unreadable', 'write'):
                assert worker.call('item', nid=row['nid'])['status'] == 'error'
        review = [r for r in review if r['reason'] in ('bit', 'link', 'index')]
        corrected = stats.get('corrected_bits', 0) + stats.get('repaired_attachments', 0)
        expected_review = {'one-leaf': 15, 'shared-attachment': 14}.get(name, corrected)
        if expected_review:
            assert len(review) == len({r['nid'] for r in review}) == expected_review
            assert all('Recovery' in r['subject'] for r in review)
            for row in review:
                item = worker.call('item', nid=row['nid'])['data']
                assert item['subject'] == row['subject'] and len(item['attachments']) == 1
                assert item['body_state'] not in ('absent', 'unavailable')
                assert item['attachments'][0]['state'] != 'unavailable'
        else:
            assert not review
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

    def sign_block(pos, size, source=original):
        at = pos + ((size + 79) // 64) * 64 - 12
        struct.pack_into('<I', source, at, crc(source[pos:pos+size]))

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
    # Rebuilding changes store metadata. Use the same writer on the intact
    # source for a byte-level control, in addition to the EML inventory.
    check(root, cli, 'control', original, 24)
    control = (root / 'control-out.pst').read_bytes()

    # [MS-PST] 2.3.4.3, 2.4.4.5.2. Corrupt the second (NID, row) pair
    # or clear the index root while leaving a populated Row Matrix. None
    # of these tables can establish that any message has been deleted.
    first = 0x200024
    rows = struct.pack('<IIII', first, 0, first + 32, 1)
    table, = [b for b in layout['blocks'] if rows in original[b['ib']:b['ib']+b['cb']]]
    start, size = table['ib'], table['cb']
    second = original.index(rows, start, start+size) + 8
    # [MS-PST] 2.3.2.1. The fixture has a single-level RowIndex BTH.
    root_hid = original.index(bytes.fromhex('b5040400'), start, start+size) + 4
    for name, position, change in [
        ('duplicate-id', second, struct.pack('<I', first)),
        ('non-message-id', second, struct.pack('<I', first + 33)),
        ('duplicate-position', second, struct.pack('<II', first + 24*32, 0)),
        ('empty-index', root_hid, bytes(4)),
    ]:
        damaged = bytearray(original)
        damaged[position:position+len(change)] = change
        sign_block(start, size, damaged)
        check(root, cli, name, damaged, 24)
        assert (root / (name + '-out.pst')).read_bytes() == control
        check(root, cli, name + '-deleted', damaged, 0, 'deleted')

    # One lost leaf, with the rest of the NBT still authoritative. Compare
    # each message and its individual payload, including the nine survivors.
    nbt = layout['nbt']
    leaves = [ident(original, nbt + 24*i + 16) for i in range(original[nbt+488])]
    leaf = max(leaves, key=lambda p: sum(original[p+i*32] & 31 == 4
                                         for i in range(original[p+488])))
    gap = bytearray(original)
    gap[leaf:leaf+512] = bytes(512)
    check(root, cli, 'one-leaf-strict', gap, 9, 'strict')
    stats = check(root, cli, 'one-leaf', gap, 24)
    assert stats['reconstructed'] and stats['detached'] == 15 and stats['missing_pages'] == 1
    assert before == attachment_inventory(root, cli, 'one-leaf-out')
    assert (root / 'one-leaf-out.pst').read_bytes() == control
    assert not check(root, cli, 'one-leaf-deleted', gap, 0, 'deleted')['detached']

    # An invalid key range cannot authorize a repair even when the parent
    # still has a valid page checksum and all other leaves are readable.
    unordered = bytearray(gap)
    struct.pack_into('<Q', unordered, nbt+24, ident(original, nbt))
    sign_page(unordered, nbt)
    assert not check(root, cli, 'unordered-parent', unordered, 9).get('reconstructed')

    # A detached message must not borrow a surviving message's attachment,
    # even when their names, sizes and local attachment IDs all agree.
    shared = bytearray(gap)
    a, length = directories[1]
    b, _ = directories[0]
    shared[a+24:a+32] = shared[b+24:b+32]
    sign_block(a, length, shared)
    check(root, cli, 'shared-attachment', shared, 23)
    assert not attachment_inventory(root, cli, 'shared-attachment-out') - before

    def repaired(name, source, field):
        stats = check(root, cli, name, source, 24, partial=True)
        assert stats.get(field) == 1 and stats['partial'] == stats['unreadable'] == 0, stats
        assert before == attachment_inventory(root, cli, name + '-out')
        assert (root / (name + '-out.pst')).read_bytes() == control

    # Damage a different message than the first, then remove a second
    # reference. Two candidate pairs must never be assigned by proximity.
    def remove_link(source, entry):
        p, length = entry
        source[p+2] -= 1
        source[p+8:p+length] = source[p+32:p+length] + bytes(24)
        sign_block(p, length, source)

    orphan = bytearray(original)
    remove_link(orphan, directories[7])
    repaired('orphan', orphan, 'repaired_attachments')
    dirty = bytearray(orphan)
    p, length = directories[7]
    dirty[p+length-1] = 1
    sign_block(p, length, dirty)
    assert not check(root, cli, 'nonempty-slot', dirty, 23).get('repaired_attachments')
    remove_link(orphan, directories[15])
    assert not check(root, cli, 'ambiguous-owners', orphan, 22).get('repaired_attachments')

    tag = struct.pack('<HH', 0x3701, 0x0102)
    pcs = [(b['ib'], b['cb']) for b in layout['blocks']
           if tag in original[b['ib']:b['ib']+b['cb']]]
    assert len(pcs) == 24
    p, length = pcs[12]
    pos = original.index(tag, p, p+length)
    missing = bytearray(original)
    missing[pos] = 0
    sign_block(p, length, missing)
    repaired('tag', missing, 'repaired_attachments')
    wrong_size = bytearray(missing)
    size_tag = struct.pack('<HH', 0x0e20, 3)
    wrong_size[wrong_size.index(size_tag, p, p+length)+4] ^= 1
    sign_block(p, length, wrong_size)
    assert not check(root, cli, 'mismatched-size', wrong_size, 23).get('repaired_attachments')
    missing[pos] = 2
    sign_block(p, length, missing)
    assert not check(root, cli, 'unrelated-tag', missing, 23).get('repaired_attachments')

    damaged = bytearray(original)
    message = next(b['ib'] for b in layout['blocks'] if
                   struct.pack('<HH', 0x0e08, 3) in original[b['ib']:b['ib']+b['cb']]
                   and original[b['ib']+2:b['ib']+4] == b'\xec\xbc')
    damaged[message+3] ^= 0x40
    repaired('pc-signature', damaged, 'corrected_bits')
    damaged = bytearray(original)
    payload = next(b for b in layout['blocks'] if b['cb'] >= 1024 and
                   data[b['ib']:b['ib']+b['cb']] == b'Z'*b['cb'])
    p, length = payload['ib'], payload['cb']
    damaged[p+length-1] ^= 0x80
    repaired('last-bit', damaged, 'corrected_bits')
    damaged = bytearray(original)
    damaged[p+((length+79)//64)*64-12] ^= 1
    assert not check(root, cli, 'trailer-only', damaged, 23).get('corrected_bits')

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
    check(root, cli, 'bad-attachment-strict', broken, 23, 'strict')
    assert check(root, cli, 'bad-attachment', broken, 24)['corrected_bits'] == 1
    broken[block['ib']+57] ^= 0x20
    assert not check(root, cli, 'two-bits', broken, 23).get('corrected_bits')
    stats = check(root, cli, 'partial', broken, 24, partial=True, groups={'Partial - body only': 1})
    assert stats['partial'] == 1 and stats['bad_blocks'] >= 1


if __name__ == '__main__':
    with TemporaryDirectory() as directory:
        main(sys.argv[1], sys.argv[2], Path(directory))
