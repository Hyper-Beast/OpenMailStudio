"""Synthetic sessions deliberately reuse local item numbers and worker tokens."""
from center_worker import *
import ctypes
from ctypes import wintypes

def handles(w):
    n=wintypes.DWORD()
    assert ctypes.windll.kernel32.GetProcessHandleCount(wintypes.HANDLE(int(w.process._handle)),ctypes.byref(n))
    return n.value

def first_page(w):
    # The worker yields every 45 ms. Compare the same 64 rows across workers
    # while both 150-item scans are still running and can be cancelled.
    r=center(w,'start')
    while r['state']=='running' and len(r['rows'])<64:
        r=center(w,'step',job=r['job'])
    assert r['state']=='running' and len(r['rows'])==64
    return r

def run_sources(root,builder,exe):
    workers=[]
    try:
        for label in ['A','B','C']:
            base=root/label
            base.mkdir()
            path=base/'box.pst'
            args=['--recovery-bad','4'] if label=='C' else ['--center',label]
            subprocess.run([builder,path,*args],check=True,stdout=subprocess.DEVNULL)
            w=Worker(exe)
            workers.append(w)
            ok(w,'hello')
            ok(w,'open',path=str(path))
        a,b,c=workers
        assert a.snapshot!=b.snapshot
        ra,rb=first_page(a),first_page(b)
        assert ra['job']==rb['job'] and ra['rows']==rb['rows']
        for w,r in [(a,ra),(b,rb)]:
            assert center(w,'locate',job=r['job'],key=1)['nid']>0
        assert center(a,'open_chunk',job=ra['job'],key=1)['hex']=='4130'
        assert center(b,'open_chunk',job=rb['job'],key=1)['hex']=='4230'
        sel=center(b,'select',job=rb['job'],mode='only',key=1,revision=rb['revision'])
        assert center(a,'cancel',job=ra['job'])['state']=='canceled'
        rc=center(c,'start')
        while rc['state']=='running':rc=center(c,'step',job=rc['job'])
        assert rc['state']=='partial' and rc['bad']==1,rc
        saved=a.snapshot
        old=a.generation
        ok(a,'unload')
        samples=[]
        for i in range(20):
            ok(a,'open',path=str(root/'A'/'box.pst'))
            assert a.snapshot==saved and a.generation!=old
            now=a.generation
            a.generation=old
            assert request(a,'open_chunk',job=ra['job'],key=1)['status']=='error'
            a.generation=now
            r=center(a,'start')
            assert request(a,'open_chunk',job=ra['job'],key=1)['status']=='error'
            center(a,'cancel',job=r['job'])
            center(a,'release',job=r['job'])
            ok(a,'unload')
            samples.append(handles(a))
        assert max(samples[2:])-min(samples[2:])<=2,samples
        # Substitute an equal-length synthetic store only after unloading A.
        source=root/'A'/'box.pst'
        changed=root/'B'/'box.pst'
        assert source.stat().st_size==changed.stat().st_size
        source.write_bytes(changed.read_bytes())
        ok(a,'open',path=str(source))
        assert a.snapshot!=saved
        assert request(a,'open_chunk',job=ra['job'],key=1)['status']=='error'
        new=first_page(a)
        assert center(a,'open_chunk',job=new['job'],key=1)['hex']=='4230'
        assert center(b,'page',job=rb['job'],revision=rb['revision'])['selected']==1
        batch=center(b,'begin',mode='extract',selection=sel['selection'],job=rb['job'],directory=str(root))
        assert center(b,'advance',job=rb['job'],batch=batch['batch'])['saved']==1
        assert (root/'合同-采购000.PDF').read_bytes()==b'B0'
        print('20 unload handle samples',samples)
        # Same legacy identity and folder IDs, differing SMTP pairs in the final folder.
        for suffix,addr in [('A','alpha@example.invalid'),('B','bravo@example.invalid')]:
            box=make(root,builder,'exchange-'+suffix)
            ok(a,'open',path=str(box))
            r=center(a,'start',filter={'sender':addr},sort='sender')
            assert r['state']=='running' and not r['matches']
            while r['state']=='running':
                r=center(a,'step',job=r['job'])
            assert r['state']=='complete' and r['matches']==r['counts']['all']==150
            assert all(row['address']==addr for row in r['rows'])
            assert ok(a,'stats')['attachment_payload_reads']==0
            if suffix=='A':
                ok(b,'open',path=str(box))
                left=scan(b)
            else:
                first=center(b,'page',job=left['job'],revision=left['revision'])
                assert first['rows'][0]['address']=='alpha@example.invalid'
                assert center(a,'query',job=r['job'],filter={'sender':'alpha@'})['matches']==0
    finally:
        for w in workers:w.close()

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as tmp:run_sources(Path(tmp),*sys.argv[1:])
