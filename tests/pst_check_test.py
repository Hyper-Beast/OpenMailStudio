"""Generated Unicode PSTs only. Test ordinary checks and unpublished candidate rejection."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from browse_worker_test import Worker
from pst_recovery_test import crc, header

# [MS-PST] 5.1 forward substitution for external blocks only.
PERMUTE = bytes.fromhex(
    '41361362a8216ebbf416cc047f64e85d1ef2cb2a74c55e35d295479e962d9a88'
    '4c7d843fdbac31b6485ff6c4d8398be7233b388ec8c1df25b120a546604e9cfb'
    'aad35651457c550007c92b9d859b09a08fadb30f63ab894bd7a7155a716642bf'
    '264a6b98faea7753b270052cfd593a867ece06eb827857c78d43afb41cd45bcd'
    'e2e9274fc3087280cfb0eff5286dbe304d3492d50e3c2232e5e4f99fc2d10a81'
    '12e1ee918376e397e6618a1779a4b7dc907a5c8c02a6ca69de501a1193b95287'
    '58fced1d37491b6ae0293399bd6cd994f340546ff0c673b8d63e6518441fdd67'
    '10f10c19ecae03a1147ba90bfff8a3c0a201f72ebc2468750dfeba2fb5d0da3d'
)


def blocks(data):
    for page in range(0, len(data), 512):
        if data[page+496:page+498] != b'\x80\x80' or data[page+491]:
            continue
        for i in range(data[page+488]):
            slot = page + 24*i
            yield page, slot, *struct.unpack_from('<QQH', data, slot)


def fix_page(data, page):
    struct.pack_into('<I', data, page+500, crc(data[page:page+496]))


def deleted_slot(original):
    # Insert an unreferenced slot between two live rows in the inline matrix.
    # Relocate its heap in the same AMap region and preserve the original BID.
    data = bytearray(original)
    row = original.index(struct.pack('<IIIII', 0x200024, 0, 0x200044, 1, 0x200024)) + 16
    page, slot, bid, ib, cb = next(b for b in blocks(original) if b[3] <= row < b[3]+b[4])
    heap = data[ib:ib+cb]
    matrix = row-ib
    width = struct.unpack_from('<H', heap, 20)[0]
    table = struct.unpack_from('<H', heap)[0]
    count = struct.unpack_from('<H', heap, table)[0]
    ends = list(struct.unpack_from('<'+'H'*(count+1), heap, table+4))
    assert ends[ends.index(matrix)+1] == matrix + 2*width
    struct.pack_into('<I', heap, matrix-4, 2)
    struct.pack_into('<H', heap, 0, table+width)
    for i, end in enumerate(ends):
        if end > matrix:
            struct.pack_into('<H', heap, table+4+2*i, end+width)
    heap[matrix+width:matrix+width] = bytes(width)
    old = (cb+79)//64
    new = (len(heap)+79)//64
    amap = 0x4400
    start = data.index(bytes((new+7)//8), amap+1, amap+496)
    dest = amap + (start-amap)*512
    for offset, units in [(ib, old), (dest, new)]:
        for n in range(units):
            bit = (offset-amap)//64+n
            data[amap+bit//8] ^= 128 >> (bit%8)
    free = struct.unpack_from('<Q', data, 0xc8)[0]
    struct.pack_into('<Q', data, 0xc8, free-(new-old)*64)
    header(data)
    fix_page(data, amap)
    struct.pack_into('<QH', data, slot+8, dest, len(heap))
    fix_page(data, page)
    data[dest:dest+len(heap)] = heap
    sig = dest ^ bid
    struct.pack_into('<HHIQ', data, dest+64*new-16, len(heap), (sig ^ (sig>>16)) & 65535, crc(heap), bid)
    return data


def faults(original):
    yield 'size', original[:-1]
    data = bytearray(original)
    page, slot, _, _, _ = next(blocks(data))
    data[slot+18] ^= 1
    fix_page(data, page)
    yield 'BBTENTRY.cRef', data
    first = 0x200024
    row = original.index(struct.pack('<IIIII', first, 0, first+32, 1, first)) + 16
    page, slot, bid, ib, cb = next(b for b in blocks(original) if b[3] <= row < b[3]+b[4])
    for field, tag in [('TC.row_id', None), ('TC.message_size', 0x0e080003)]:
        data = bytearray(original)
        column = 0 if not tag else struct.unpack_from('<H', data, data.index(struct.pack('<I', tag), ib, row)+4)[0]
        data[row+column] ^= 1
        struct.pack_into('<I', data, ib+((cb+79)//64)*64-12, crc(data[ib:ib+cb]))
        yield field, data


def run(root, exe, builder, driver, ost):
    source = root/'source.pst'
    subprocess.run([builder, source, '--complete', '2'], check=True, stdout=subprocess.DEVNULL)
    original = source.read_bytes()
    worker = Worker(exe)

    def call(op, **kwargs):
        result = worker.call(op, **kwargs)
        assert result['status'] == 'ok', result
        return result['data']

    def inject(path):
        result = subprocess.check_output([driver, source, path], text=True)
        assert not list(root.glob('*.tmp'))
        return result

    try:
        call('hello')
        assert call('open', path=ost)['source_kind'] == 'ost'
        assert worker.call('check_pst')['data']['code'] == 'pst_check.session'
        call('open', path=str(source), recover=True)
        assert worker.call('check_pst')['data']['code'] == 'pst_check.session'
        target = root/'rebuilt.pst'
        token = call('export_prepare', nid=0, format='pst', path=str(target))['token']
        call('export_commit', token=token)
        assert inject(target) == 'ok'
        # A structurally clean substitute of identical length and item count
        # still fails the per-message population check against the original.
        substitute = root/'varied.pst'
        other = root/'other.pst'
        subprocess.run([builder, substitute, '--varied', '2'], check=True, stdout=subprocess.DEVNULL)
        assert call('open', path=str(substitute), recover=True)['recovery']['confirmed'] == 2
        token = call('export_prepare', nid=0, format='pst', path=str(other))['token']
        call('export_commit', token=token)
        assert other.stat().st_size == target.stat().st_size
        assert inject(other) == 'recovery.verify_population'
        call('open', path=str(target))
        request = worker.send('check_pst', progress=True)
        phases = []
        while True:
            reply = worker.receive(allow_progress=True)
            assert (reply['id'], reply['snapshot']) == (request, worker.snapshot)
            if reply['done']:
                assert reply['data'] == {'clean': True}, reply
                break
            phases.append(reply['data']['phase'])
        assert list(dict.fromkeys(phases)) == ['blocks', 'tables', 'references']
        sparse = root/'sparse.pst'
        sparse.write_bytes(deleted_slot(target.read_bytes()))
        call('open', path=str(sparse))
        assert call('check_pst')['clean']
        assert inject(sparse) == 'recovery.verify_TC.row_index'
        for field, changed in faults(target.read_bytes()):
            path = root/(field+'.pst')
            path.write_bytes(changed)
            result = inject(path)
            assert result == 'recovery.verify_'+field, (field, result)
            if field != 'size':
                call('open', path=str(path))
                reply = worker.call('check_pst')
                assert reply['status'] == 'error' and reply['data']['code'] == field, reply
                assert call('folders', offset=0, count=64)['folders']
            assert path.read_bytes() == changed
        for kind in ('ost', 'permute'):
            data = bytearray(original)
            if kind == 'ost':
                data[8:10] = b'SO'
            else:
                data[0x201] = 1
                for _, _, bid, ib, cb in blocks(original):
                    if not bid & 2:
                        data[ib:ib+cb] = data[ib:ib+cb].translate(PERMUTE)
                        struct.pack_into('<I', data, ib+((cb+79)//64)*64-12, crc(data[ib:ib+cb]))
            header(data)
            path = root/(kind+'.pst')
            path.write_bytes(data)
            call('open', path=str(path))
            refusal = worker.call('check_pst')['data']
            assert refusal['kind'] == 'unsupported'
            assert refusal['code'] == ('pst_check.session' if kind == 'ost' else 'pst_check.permute')
            assert sum(f['normal'] for f in call('folders', offset=0, count=64)['folders']) == 2
        large = root/'cancel.pst'
        subprocess.run([builder, large, '--complete', '800'], check=True, stdout=subprocess.DEVNULL)
        call('open', path=str(large))
        check = worker.send('check_pst', progress=True)
        assert worker.receive(allow_progress=True)['status'] == 'progress'
        cancel = worker.send('cancel', target=check)
        replies = {}
        while len(replies) < 2:
            result = worker.receive(allow_progress=True)
            if result['done']:
                replies[result['id']] = result['status']
        assert replies == {check: 'canceled', cancel: 'ok'}, replies
        assert call('folders', offset=0, count=64)['folders']
        assert source.read_bytes() == original
    finally:
        worker.close()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp), *sys.argv[1:])
