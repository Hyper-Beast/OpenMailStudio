from center_worker import *
import csv

def check(root,builder,exe):
    path=make(root,builder,"special")
    digest=sha256(path.read_bytes()).digest()
    w=Worker(exe)
    try:
        ok(w,"hello")
        ok(w,"open",path=str(path))
        data=scan(w)
        job=data['job']
        selected=center(w,'select',job=job,revision=data['revision'],mode='all')
        assert selected['selected']==5 and selected['supported']==5
        dest=root/'out'
        dest.mkdir()
        (dest/'same.txt').write_bytes(b'original')
        def begin(mode,**opts):
            return center(w,'begin',job=job,selection=selected['selection'],mode=mode,directory=str(dest),**opts)
        def finish(batch):
            while not batch['finished']:
                batch=center(w,'advance',job=job,batch=batch['batch'])
            return batch
        r=finish(begin('duplicates'))
        assert r['duplicates']==1 and r['readErrors']==0,r
        assert len(list(dest.iterdir()))==1
        r=finish(begin('extract',dedup=True))
        assert (r['saved'],r['duplicates'],r['remaining'])==(4,1,0),r
        assert (dest/'same.txt').read_bytes()==b'original'
        assert sorted(p.read_bytes() for p in dest.iterdir())==[b'',b'A1',b'A3',b'A4',b'original']
        r=finish(begin('csv'))
        assert r['checked']==5 and r['csvSaved'] and r['remaining']==0
        rows=list(csv.reader(next(dest.glob('*.csv')).read_text(encoding='utf-8-sig').splitlines()))
        assert len(rows)==6 and rows[-1][0]=="'=1+1.txt",rows
        assert rows[1][3]=='anonymous@example.invalid' and 'Synthetic sender' not in rows[1]
        r=begin('extract',group='year',naming='{date}-{sender}-{name}',time=True)
        center(w,'advance',job=job,batch=r['batch'])
        r=center(w,'stop',job=job,batch=r['batch'])
        assert r['saved']==1 and r['remaining']==4,r
        assert len(list((dest/'2022').glob('*anonymous@example.invalid*same.txt')))==1
        assert not list(dest.rglob('*.tmp'))
        assert request(w,'begin',job=job,selection=0,mode='extract',directory=str(dest))['status']=='error'
        ok(w,'open',path=str(make(root,builder,'titles')))
        data=scan(w)
        job=data['job']
        selected=center(w,'select',job=job,revision=data['revision'],mode='all')
        dest=root/'with-title'
        dest.mkdir()
        r=finish(begin('extract',naming='{subject}_{name}'))
        assert r['saved']==4,r
        names={p.name for p in dest.iterdir()}
        assert '报价_ A_B_C'+'_'*7+'合同-采购000.PDF' in names,names
        assert selected['sample']['subjectName'] in names
        assert '合同-采购002.PDF' in names
        assert any(n.endswith('_合同-采购003.xlsx') for n in names)
        assert all(len(n)<=180 and not set('<>:"/\\|?*').intersection(n) for n in names)
        # A late match must keep its source subject when naming the attachment.
        ok(w,'open',path=str(make(root,builder,'late')))
        data=scan(w)
        job=data['job']
        selected=center(w,'select',job=job,revision=data['revision'],mode='all')
        assert selected['supported']==1 and selected['sample']['subject']
        dest=root/'with-subject'
        dest.mkdir()
        r=finish(begin('extract',naming='{subject}_{name}'))
        assert r['saved']==1 and [p.name for p in dest.iterdir()]==[selected['sample']['subjectName']]
    finally:w.close()
    assert digest==sha256(path.read_bytes()).digest()

if __name__=='__main__':
    # The 180-character attachment name can push cleanup beyond Windows MAX_PATH.
    # Give tempfile an extended path while exercising the worker with a normal path.
    base = Path(tempfile.gettempdir()).resolve()
    cleanup_base = base
    if sys.platform == 'win32' and not str(base).startswith('\\\\?\\'):
        if base.drive.startswith('\\\\'):
            cleanup_base = Path('\\\\?\\UNC\\' + str(base)[2:])
        else:
            cleanup_base = Path('\\\\?\\' + str(base))
    with tempfile.TemporaryDirectory(dir=cleanup_base) as tmp:
        check(base / Path(tmp).name, *sys.argv[1:])
