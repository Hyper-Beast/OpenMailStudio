from center_worker import *

def verify(root,builder,exe):
    w=Worker(exe)
    try:
        ok(w,'hello')
        path=make(root,builder,'350')
        ok(w,'open',path=str(path))
        r=center(w,'start')
        job=r['job']
        r=center(w,'step',job=job)
        assert r['matches']>0 and r['state']=='running'
        snapshot=r['found']
        r=center(w,'step',job=job)
        assert r['state']=='running' and r['found']>snapshot
        r=center(w,'select',job=job,revision=r['revision'],mode='all',through=snapshot)
        assert r['selected']==snapshot
        r=center(w,'cancel',job=job)
        assert r['state']=='canceled' and 'rows' in r
        ok(w,'open',path=str(make(root,builder,'150')))
        job=scan(w)['job']
        q=lambda **f:center(w,'query',job=job,filter=f)
        r=q(name='*.pdf',types=['excel'])
        assert r['matches']==0
        assert q(name='*.pdf',sensitive=True)['matches']==0
        assert q(sender='anonymous@EXAMPLE')['matches']==150
        # The fixture's MAPI size includes the UTF-16 name. The separator in
        # 合同-采购 adds two bytes to both the PDF and XLSX records.
        assert q(low=36,high=36)['matches']==0
        for size,kind in [(38,'pdf'),(40,'excel')]:
            assert q(low=size,high=size)['matches']==75
            assert q(low=size,high=size,types=[kind])['matches']==75
        assert q(high=0)['matches']==0
        when=133000000000000000//10000
        assert q(**{'from':when,'to':when+1})['matches']==150
        assert q(to=when)['matches']==0
        assert request(w,'query',job=job,filter={'custom':{'x':['../pdf']}})['status']=='error'
        r=q(name='合同-采购021*')
        assert r['matches']==2 and all(x['supported'] for x in r['rows'])
        r=q()
        r=center(w,'select',job=job,revision=r['revision'],mode='all')
        dest=root/'target'
        dest.mkdir()
        csv=center(w,'begin',job=job,selection=r['selection'],mode='csv',directory=str(dest))
        csv=center(w,'advance',job=job,batch=csv['batch'])
        assert csv['remaining']==86 and not csv['finished']
        csv=center(w,'stop',job=job,batch=csv['batch'])
        assert csv['finished'] and csv['remaining']==150 and not csv['checked']
        assert not list(dest.iterdir())
        assert request(w,'begin',job=job,selection=r['selection'],mode='extract',directory=str(dest),group='../')["status"]=="error"
        (dest/'2022').write_bytes(b'collision')
        batch=center(w,'begin',job=job,selection=r['selection'],mode='extract',directory=str(dest),group='year')
        result=center(w,'advance',job=job,batch=batch['batch'])
        assert result['finished'] and result['writeErrors']==1 and result['remaining']==149
        assert (dest/'2022').read_bytes()==b'collision'
        assert not list(dest.rglob('*.tmp'))
        r=center(w,'begin',job=job,selection=r['selection'],mode='extract',directory=str(dest))
        while not r['finished']:r=center(w,'advance',job=job,batch=r['batch'])
        assert r['saved']==150 and not r['remaining']
        # Another writer takes the requested name after the user confirms.
        raced=root/'race'
        raced.mkdir()
        batch=center(w,'begin',job=job,selection=r['selection'],mode='extract',directory=str(raced))
        (raced/'合同-采购000.PDF').write_bytes(b'other writer')
        first=center(w,'advance',job=job,batch=batch['batch'])
        assert first['saved']==1
        assert (raced/'合同-采购000.PDF').read_bytes()==b'other writer'
        assert (raced/'合同-采购000 (1).PDF').read_bytes()==b'A0'
        center(w,'stop',job=job,batch=batch['batch'])
        batch=center(w,'begin',job=job,selection=r['selection'],mode='csv',directory=str(raced))
        assert not center(w,'advance',job=job,batch=batch['batch'])['finished']
        assert center(w,'stop',job=job,batch=batch['batch'])['finished']
        assert request(w,'advance',job=job,batch=batch['batch'])['status']=='error'
        assert request(w,'open_chunk',job=job,key=21)['status']=='ok'
        assert not list(raced.glob('*.tmp')) and not list(raced.glob('*.csv'))
        ok(w,'open',path=str(path))
        restored=scan(w)
        assert all(row['supported'] for row in restored['rows'])
    finally:w.close()
if __name__=='__main__':
    with tempfile.TemporaryDirectory() as tmp:verify(Path(tmp),*sys.argv[1:])
