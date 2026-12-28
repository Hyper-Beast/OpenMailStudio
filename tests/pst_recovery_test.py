"""Only generated Unicode PSTs. Verify both distinct failures and original SHA-256."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
from email import policy
from email.parser import BytesParser
from browse_worker_test import Worker


def crc(data):
    return zlib.crc32(data, 0xffffffff) ^ 0xffffffff


def header(data):
    # MS-PST 2.2.2.1 HEADER: partial and full CRCs of the synthetic header.
    struct.pack_into('<I', data, 4, crc(data[8:479]))
    struct.pack_into('<I', data, 524, crc(data[8:524]))


def prepare_with_progress(worker, path, expected_count):
    request = worker.send('export_prepare', nid=0, format='pst', path=str(path), progress=True)
    counts, finalizing = [], False
    while True:
        reply = worker.receive(allow_progress=True)
        assert (reply['id'], reply['generation'], reply['snapshot']) == (request, worker.generation, worker.snapshot)
        assert not path.exists(), 'progress or preparation must never publish the destination'
        if reply['done']:
            assert reply['status'] == 'ok' and finalizing, reply
            return reply
        data = reply['data']
        if data['phase'] == 'finalize':
            assert counts and counts[0] == 0
            finalizing = True
        else:
            assert not finalizing, 'message progress after finalization began'
            assert data['phase'] == 'messages' and data['total'] == expected_count, data
            assert (not counts or counts[-1] <= data['completed']) and data['completed'] < expected_count
            counts.append(data['completed'])


def attachment_recovery(args, work, layout, pristine):
    # MS-PST 2.2.2.8.3.3 and 2.2.2.7.7.3. Keep trailer/CRC valid so that
    # the recovery decision has to come from the attachment, not a bad block.
    for mode in ('orphan-row', 'missing-data', 'empty-data', 'bad-stream'):
        data = bytearray(pristine)
        for block in layout['blocks']:
            at, size = block['ib'], block['cb']
            value = data[at:at + size]
            if mode == 'orphan-row':
                if value[:2] != b'\x02\x00' or len(value) < 32:
                    continue
                count = struct.unpack_from('<H', value, 2)[0]
                if not count or struct.unpack_from('<Q', value, 8)[0] & 31 != 5:
                    continue
                assert len(value) == 8 + count * 24
                struct.pack_into('<H', value, 2, count - 1)
                value[8:] = value[32:] + bytes(24)
            elif mode == 'bad-stream':
                if value != b'Z' * size or size < 1024:
                    continue
                data[at] ^= 1  # Intentionally bad payload CRC.
                break
            else:
                p = value.find(bytes.fromhex('01370201'))
                if p < 0:
                    continue
                if mode == 'missing-data':
                    value[p] = 0  # unrelated binary property, no PidTagAttachDataBinary
                else:
                    struct.pack_into('<I', value, p + 4, 0)  # present, HNID zero
            trailer_crc = at + ((size + 16 + 63) // 64) * 64 - 12
            assert struct.unpack_from('<I', data, trailer_crc)[0] == crc(data[at:at + size])
            data[at:at + size] = value
            struct.pack_into('<I', data, trailer_crc, crc(value))
            break
        else:
            raise AssertionError(mode)
        struct.pack_into('<Q', data, 0xe0, 512)
        header(data)
        damaged = work / (mode + '.pst')
        damaged.write_bytes(data)
        worker = Worker(args.worker)
        try:
            worker.call('hello')
            preview = worker.call('open', path=str(damaged), auto_preview=True)
            assert preview['data']['preview']['found'] == 3, preview
            if mode in ('orphan-row', 'missing-data'):
                folders = worker.call('folders', offset=0, count=64)['data']['folders']
                f = next(folder for folder in folders if folder['normal'])
                rows = worker.call('page', nid=f['nid'], offset=0, count=64, associated=False)
                items = [worker.call('item', nid=r['nid'])['data'] for r in rows['data']['items']]
                if mode == 'orphan-row':
                    assert sum(i['attachments_state'] == 'unavailable' and not i['attachments']
                               for i in items) == 1
                else:
                    assert sum(i['attachments'][0]['state'] == 'unavailable' for i in items) == 1
                assert worker.call('stats')['data']['attachment_payload_reads'] == 0
            stats = worker.call('open', path=str(damaged), recover=True)['data']['recovery']
            expected = 3 if mode == 'empty-data' else 2
            assert (stats['confirmed'], stats['unreadable']) == (expected, 3 - expected), (mode, stats)
            target = work / (mode + '-rebuilt.pst')
            result = prepare_with_progress(worker, target, expected)
            assert worker.call('export_commit', token=result['data']['token'])['status'] == 'ok'
            assert worker.call('open', path=str(target))['status'] == 'ok'
            folders = worker.call('folders', offset=0, count=64)['data']['folders']
            assert sum(f['normal'] for f in folders) == expected
            folder = next(f for f in folders if f['normal'])
            rows = worker.call('page', nid=folder['nid'], offset=0, count=64, associated=False)
            recovered = []
            for row in rows['data']['items']:
                dest = work / (mode + '-' + str(row['nid']) + '.eml')
                prepared = worker.call('export_prepare', nid=row['nid'], path=str(dest), format='eml')
                assert prepared['status'] == 'ok', prepared
                assert worker.call('export_commit', token=prepared['data']['token'])['status'] == 'ok'
                message = BytesParser(policy=policy.default).parsebytes(dest.read_bytes())
                part, = message.iter_attachments()
                recovered.append(part.get_payload(decode=True))
            assert sorted(recovered) == ([b''] if mode == 'empty-data' else []) + [b'Z' * 12000] * 2
            assert not list(work.glob('.openmailstudio-export-*'))
        finally:
            worker.close()
        assert damaged.read_bytes() == data


def run(args, work):
    original=work/'fixture.pst'
    layout=json.loads(subprocess.check_output([args.builder,str(original),'--recovery','3']))
    pristine=original.read_bytes()
    attachment_recovery(args, work, layout, pristine)
    nested = work / 'nested.pst'
    subprocess.run([args.builder, nested, '--attachment-review', '7'], check=True,
                   stdout=subprocess.DEVNULL)
    worker = Worker(args.worker)
    try:
        worker.call('hello')
        stats = worker.call('open', path=str(nested), recover=True)['data']['recovery']
        assert (stats['confirmed'], stats['unreadable']) == (6, 1), stats
        target = work / 'nested-rebuilt.pst'
        result = prepare_with_progress(worker, target, 6)
        assert worker.call('export_commit', token=result['data']['token'])['status'] == 'ok'
        assert worker.call('open', path=str(target))['status'] == 'ok'
        folders = worker.call('folders', offset=0, count=64)['data']['folders']
        folder = next(f for f in folders if f['normal'])
        rows = worker.call('page', nid=folder['nid'], offset=0, count=64, associated=False)
        assert sorted(r['subject'][-1] for r in rows['data']['items']) == list('ABCDEG')
    finally:
        worker.close()
    nbt=layout['nbt']
    for mode in ('broken','truncated','versions','bad-item'):
        data=bytearray(pristine)
        if mode=='bad-item':
            original_bad=work/'fixture-bad.pst'
            subprocess.run([args.builder,str(original_bad),'--recovery-bad','3'],stdout=subprocess.DEVNULL,check=True)
            data=bytearray(original_bad.read_bytes())
        # A broken root offset with its original, authoritative page BID intact.
        if mode!='truncated':struct.pack_into('<Q',data,0xe0,512)
        if mode=='truncated':
            # Remove the final index page. The surviving tree must not invent its contents.
            del data[nbt+256:]
        if mode=='versions':
            # Second correctly signed and checksummed candidate for the same root BID.
            # Change its first entry to make these different versions.
            page=data[nbt:nbt+512];page[0]^=0x20
            target=len(data);bid=struct.unpack_from('<Q',page,504)[0]
            sig=(target^bid)&0xffffffff
            struct.pack_into('<HI',page,498,(sig^(sig>>16))&0xffff,crc(page[:496]))
            data.extend(page)
            struct.pack_into('<Q',data,0xb8,len(data))
        header(data)
        damaged=work/(mode+'.pst');damaged.write_bytes(data)
        digest=hashlib.sha256(data).hexdigest()
        worker=Worker(args.worker)
        try:
            worker.call('hello')
            assert worker.call('open',path=str(damaged))['status']=='error',mode
            healthy=worker.call('open',path=str(original),auto_preview=True)
            assert healthy['status']=='ok' and 'preview' not in healthy['data'],healthy
            preview=worker.call('open',path=str(damaged),auto_preview=True)
            if mode in ('broken','bad-item'):
                assert preview['status']=='ok' and preview['data']['preview']['found']==3,preview
                detail=preview['data']['preview']
                assert (detail['relocated'],detail['missing'],detail['ambiguous'])==(1,0,0) and detail['field'],detail
                assert 'recovery' not in preview['data'] and worker.snapshot==digest
                assert worker.call('check_pst')['data']['code']=='pst_check.session'
                assert worker.call('export_prepare',nid=0,format='pst',path=str(work/'unchecked.pst'))['status']=='error'
                assert not (work/'unchecked.pst').exists()
                folders=worker.call('folders',offset=0,count=64)['data']['folders']
                folder=next(f for f in folders if f['normal'])
                rows=worker.call('page',nid=folder['nid'],offset=0,count=64,associated=False)['data']['items']
                assert len(rows)==3 and any('Recovery' in r['subject'] for r in rows),rows
                broken_rows=[r for r in rows if r['state']=='corrupt']
                assert len(broken_rows)==int(mode=='bad-item'),rows
                if broken_rows:
                    item=worker.call('item',nid=broken_rows[0]['nid'])['data']
                    assert item['body_state']=='unavailable' and not item['body'] and not item['subject'],item
            else:
                assert preview['status']=='error',preview
            opened=worker.call('open',path=str(damaged),recover=True)
            assert opened['status']=='ok',opened
            stats=opened['data']['recovery']
            if mode=='versions':
                assert stats['ambiguous_pages'] and not stats['confirmed'],stats
            elif mode=='truncated':
                assert stats['missing_pages'] or stats['bad_blocks'],stats
            else:
                assert stats['confirmed']==(3 if mode=='broken' else 2),stats
                assert stats['unreadable']==(0 if mode=='broken' else 1),stats
                hits=worker.call('search',nid=0,query='Recovery',include_body=False)
                while not hits['data']['finished']:
                    hits=worker.call('search_step',token=hits['data']['token'])
                assert hits['data']['matches']==stats['confirmed'],hits
                folders=worker.call('folders',offset=0,count=64)['data']['folders']
                folder=next(f for f in folders if f['normal'])
                rows=worker.call('page',nid=folder['nid'],offset=0,count=64,associated=False)['data']['items']
                for row in rows:
                    item=worker.call('item',nid=row['nid'])['data']
                    assert all(row.get(k)==item.get(k) for k in ('subject','sender','date'))
                dest=work/(mode+'.eml')
                prepared=worker.call('export_prepare',nid=rows[0]['nid'],path=str(dest),format='eml')
                assert prepared['status']=='ok',prepared
                assert worker.call('export_commit',token=prepared['data']['token'])['status']=='ok'
                assert dest.is_file()
                target=work/(mode+'-rebuilt.pst')
                for collision in (damaged,original):
                    denied=worker.call('export_prepare',nid=0,format='pst',path=str(collision))
                    assert denied['status']=='error',denied
                prepared=prepare_with_progress(worker,target,len(rows))
                assert worker.call('export_abort',token=prepared['data']['token'])['status']=='ok'
                assert not target.exists()
                occupied=work/(mode+'-occupied.pst')
                prepared=worker.call('export_prepare',nid=0,format='pst',path=str(occupied))
                assert prepared['status']=='ok',prepared
                occupied.write_bytes(b'already saved by someone else')
                assert worker.call('export_commit',token=prepared['data']['token'])['status']=='error'
                assert occupied.read_bytes()==b'already saved by someone else'
                prepared=worker.call('export_prepare',nid=0,format='pst',path=str(target))
                assert prepared['status']=='ok',prepared
                assert worker.call('export_commit',token=prepared['data']['token'])['status']=='ok'
                assert worker.call('open',path=str(target))['status']=='ok'
                assert worker.call('export_prepare',nid=0,format='pst',path=str(work/'not-recovering.pst'))['status']=='error'
                reopened=worker.call('folders',offset=0,count=64)['data']['folders']
                assert sum(f['normal'] for f in reopened)==len(rows)
            print(mode,stats,flush=True)
        finally:
            worker.close()
        assert hashlib.sha256(damaged.read_bytes()).hexdigest()==digest

    # Profile probing reads the BBT root before the ordinary NBT walk: it has a
    # different failure path. Neither unsupported encryption nor a bad HEADER
    # may be reinterpreted as a damaged directory.
    worker=Worker(args.worker)
    try:
        worker.call('hello')
        for mode in ('bad-bbt','unsupported','header-crc'):
            data=bytearray(pristine)
            if mode=='bad-bbt':struct.pack_into('<Q',data,0xf0,512)
            elif mode=='unsupported':data[0x201]=2
            header(data)
            if mode=='header-crc':data[4]^=1
            path=work/(mode+'.pst');path.write_bytes(data)
            result=worker.call('open',path=str(path),auto_preview=True)
            if mode=='bad-bbt':
                assert result['data']['preview']['found']==3 and result['data']['preview']['relocated']==1,result
            else:
                assert result['status']=='error' and 'preview' not in result['data'],result
    finally:
        worker.close()

    # The NBT parent relation, not a globally unique display name, identifies a folder.
    tree=work/'teams.pst'
    subprocess.run([args.builder,str(tree),'--recovery-tree','3'],check=True,stdout=subprocess.DEVNULL)
    damaged=work/'teams-index.pst';buf=bytearray(tree.read_bytes())
    struct.pack_into('<Q',buf,0xe0,512);header(buf);damaged.write_bytes(buf)
    w=Worker(args.worker)
    def call(op,**kw):
        r=w.call(op,**kw);assert r['status']=='ok',r
        return r['data']
    try:
        call('hello')
        assert call('open',path=str(damaged),recover=True)['recovery']['confirmed']==4
        new=work/'teams-rebuilt.pst'
        prep=call('export_prepare',nid=0,format='pst',path=str(new))
        call('export_commit',token=prep['token']);call('open',path=str(new))
        by={f['nid']:f for f in call('folders',offset=0,count=64)['folders']}
        observed={(by[f['parent']]['name'],f['name']):f['normal'] for f in by.values() if f['name'] in ('Contracts','Empty')}
        assert observed=={('Team A','Contracts'):3,('Team B','Contracts'):1,('Team A','Empty'):0},observed
        lhs=next(f for f in by.values() if f['name']=='Contracts' and f['normal']==3)
        results={}
        for row in call('page',nid=lhs['nid'],offset=0,count=3,associated=False)['items']:
            out=work/(row['subject']+'.msg')
            r=w.call('export_prepare',nid=row['nid'],format='msg',path=str(out))
            results[row['subject']]=r['data'].get('code','ok')
            if r['status']=='ok': call('export_commit',token=r['data']['token'])
        assert list(sorted(results.values()))==['candidate.class','ok','ok'],results
        assert damaged.read_bytes()==buf
    finally:w.close()


if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('builder');parser.add_argument('worker')
    parser.add_argument('--keep',type=Path);args=parser.parse_args()
    if args.keep:
        args.keep.mkdir(parents=True,exist_ok=False);run(args,args.keep)
    else:
        with tempfile.TemporaryDirectory() as tmp:run(args,Path(tmp))
