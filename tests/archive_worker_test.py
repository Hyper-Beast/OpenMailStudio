"""Exercise the real archive worker, with independently specified fixture outcomes."""
import argparse
from datetime import datetime
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(exe, builder, root):
    def make(sub, ext, n):
        folder = root / sub
        folder.mkdir()
        path = folder / ('same.'+ext)
        subprocess.run([builder,path,'--archive',str(n)],check=True,stdout=subprocess.DEVNULL)
        return path
    a,b,ost = make('a','pst',3),make('b','pst',2),make('o','ost',3)
    before = list(map(digest,(a,b,ost)))
    def run(q, code=0):
        p=subprocess.run([exe,'--archive-worker'],input=(json.dumps(q)+'\n').encode(),capture_output=True,timeout=90)
        lines = [json.loads(line) for line in p.stdout.splitlines()]
        assert lines and all(e['schema']==1 and e['event']=='progress' for e in lines[:-1]),p.stderr
        r=lines[-1]
        assert r['event']=='result' and r['exit']==p.returncode==code,(q,r,p.stderr[-512:])
        return r
    def job(name,paths,mode,**options):
        return dict(paths=list(map(str,paths)),output=str(root/(name+'.pst')),action='preview',options=dict(mode=mode,**options))
    def confirm(q, preview):
        return dict(q,action='execute',digest=preview['digest'],destinationId=preview['destinationId'])
    def execute(q,counts,suffixes=None):
        preview=run(q)
        assert [v['count'] for v in preview['volumes']]==counts,preview
        base=Path(q['output'])
        if suffixes is None:
            assert q['options']['mode'] in ('size','merge','select')
            suffixes=[''] if len(counts)==1 else list(map(str,range(1,len(counts)+1)))
        files=[base.with_name(base.stem+'-'+s+'.pst') if s else base for s in suffixes]
        assert [v.get('name') for v in preview['volumes']]==[f.name for f in files],preview
        q.update(confirm(q,preview))
        done=run(q)
        assert done['activePeak']==1 and done['activeNow']==0
        for row in done['outcomes']:
            assert row['remaining']==0 and row['enumerated']==sum(row[k] for k in ('excluded','duplicates','written','failed'))
        assert [v['written'] for v in done['results']]==counts,done
        assert preview['volumes']==done['volumes']
        assert all(Path(str(f)+'.report.json').is_file() for f in files)
        stats=[(digest(f),f.stat().st_mtime_ns) for f in files]
        resumed=run(dict(q,resume=True))
        assert resumed['volumes']==done['volumes']
        assert resumed['results']==done['results']
        assert stats==[(digest(f),f.stat().st_mtime_ns) for f in files]
        print(Path(q['output']).name,counts,stats,flush=True)
        return done
    first,second=[datetime.fromisoformat(t+'+00:00').astimezone().date().isoformat()
                  for t in ('2023-12-31T23:59:59','2024-02-29T00:00:00')]
    sel=job('selected',[ost],'select',children=True,complete=True,sender='anonymous@',query='Recovery',
            **{'from':second,'until':second})
    info=run(dict(sel,action='folders'))
    assert [(f['name'],f['normal']) for f in info['folders'] if f['mail_visible'] and f['normal']]==[('M7 synthetic corpus',3)]
    assert any(f['name']=='Empty' and not f['normal'] for f in info['folders'])
    assert run(dict(sel,action='folders',paths=[str(a)]),1)['error']=='profile'
    sel['options'].update(folders=[f['nid'] for f in info['folders']],snapshot=info['sources'][0]['hash'])
    reversed_ids=list(reversed(sel['options']['folders']))+sel['options']['folders']
    assert run(dict(sel,options=dict(sel['options'],folders=reversed_ids)))['digest']==run(sel)['digest']
    assert run(dict(sel,options=dict(sel['options'],snapshot='changed')),1)['error']=='catalog.changed'
    hits=dict(sel,options=dict(sel['options'],query='AAAAAA',sender='',**{'from':'','until':''}))
    assert run(hits,1)['error']=='empty'
    assert run(dict(hits,options=dict(hits['options'],query='AAAAAA',body=True)))['selected']==3
    for word in ('Synthetic sender','anonymous@','to@example.invalid','synthetic.bin','ZZZZZZ','Recovery AAAAAA'):
        for body in (False, True):
            assert run(dict(hits,options=dict(hits['options'],query=word,body=body)),1)['error']=='empty'
    for body in (False, True):
        assert run(dict(hits,options=dict(hits['options'],query='Recovery',sender='Synthetic sender',body=body)))['selected']==3
    local=run(dict(sel,options=dict(sel['options'],query='sample A',**{'from':first,'until':first})))
    assert local['selected']==1 and local['timeZone']
    for key in ('from','until'):
        day=first if key=='until' else second
        only=run(dict(hits,options=dict(hits['options'],query='',**{key:day})))
        assert only['selected']==1 and only['reasons']['undated']==1
    # Even if the same messages match, changing the scope invalidates the preview.
    stale=dict(confirm(sel,run(sel)),options=dict(sel['options'],body=True))
    assert run(stale,1)['error']=='plan.changed'
    assert run(dict(sel,options=dict(sel['options'],**{'from':'2023-02-29'})),1)['error']=='dates'
    assert run(dict(hits,options=dict(hits['options'],body=True,sender='absent')),1)['error']=='empty'
    assert run(dict(hits,options=dict(hits['options'],query='',folders=[])),1)['error']=='empty'
    empty=dict(sel,options=dict(sel['options'],query='absent'))
    assert run(empty,1)['error']=='empty'
    assert run(dict(sel,options=dict(sel['options'],complete=False)),1)['error']=='search.pending'
    assert not Path(sel['output']).exists()
    assert execute(sel,[1])['excluded']==2
    # An uncached body is neither a match nor an ordinary negative. No output
    # without a completed scan, an unchanged plan and explicit acknowledgement.
    pending=root/'uncached.ost'
    subprocess.run([builder,pending,'--archive-search','3'],check=True,stdout=subprocess.DEVNULL)
    scoped=job('confirmed',[pending],'select',all=True,folders=[],complete=True,query='AAAAAA',body=True)
    scoped['options']['snapshot']=run(dict(scoped,action='folders'))['sources'][0]['hash']
    limited=dict(scoped,options=dict(scoped['options'],**{'from':first,'until':first}))
    one=run(limited)
    assert one['selected']==1 and not one.get('uncertain')
    verified=run(scoped)
    assert verified['selected']==2 and verified['uncertain']==verified['reasons']['uncertain']==1
    write=confirm(scoped,verified)
    assert run(write,1)['error']=='search.pending'
    assert not Path(write['output']).exists()
    assert run(dict(write,confirmedOnly=True))['results'][0]['written']==2
    assert run(dict(write,resume=True),1)['error']=='search.pending'
    assert run(dict(write,resume=True,confirmedOnly=True))['results'][0]['written']==2
    yearly=job('year',[a],'year')
    assert run(dict(yearly,options={'mode':'year','from':'2025-03-02','until':'2024-01-01'}))['digest']==run(yearly)['digest']
    same=first[:4]==second[:4]
    years=['2024','undated'] if same else ['2023','2024','undated']
    annual=[2,1] if same else [1,1,1]
    assert execute(yearly,annual,years)['undated']==1
    execute(job('mail.box',[a],'year'),annual,years)
    execute(job('month',[a],'month'),[1,1,1],[first[:7],second[:7],'undated'])
    # A drive letter or directory spelling can survive a device change.
    # The preview still belongs only to the directory the user confirmed.
    selected=root/'selected-destination'
    selected.mkdir()
    move=job('selected-destination/split',[a],'month')
    original=run(move)
    transfer=confirm(move,original)
    assert run(dict(transfer,destinationId=''),1)['error']=='plan.changed'
    offline=selected.rename(root/'disconnected')
    selected.mkdir()
    assert run(transfer,1)['error']=='plan.changed' and not list(selected.iterdir())
    selected.rename(root/'replacement')
    offline.rename(selected)
    assert run(transfer)['completed']==3
    execute(job('range',[a],'range',**{'from':'2024-01-01','until':'2024-02-29'}),annual,
            ([] if same else ['before-2024-01-01'])+['2024-01-01_to_2024-02-29','undated'])
    execute(job('outside',[a],'range',**{'from':'2024-01-01','until':'2024-01-31'}),[1,1,1],
            ['2024-01-01_to_2024-01-31' if same else 'before-2024-01-01','after-2024-01-31','undated'])
    execute(job('folder',[a],'folder'),[3],['M7 synthetic corpus'])
    assert run(job('x'*220,[a],'year'),1)['error']=='output.filename'
    small=job('small',[a],'size',bytes=10000)
    assert run(small,1)['error']=='archive.limit'
    assert not Path(small['output']).exists()
    size=max((root/f'year-{n}.pst').stat().st_size for n in years)
    sized=job('size',[a],'size',bytes=size)
    split=run(sized)
    counts=[v['count'] for v in split['volumes']]
    assert sum(counts)==3 and all(int(v['size'])<=size for v in split['volumes'])
    execute(sized,counts)
    normal=job('merged',[a,b],'merge')
    execute(normal,[5])
    wrong=dict(normal,resume=True,paths=normal['paths'][::-1])
    assert run(wrong,1)['error']=='plan.changed'
    assert run(dict(normal,resume=True,options={'mode':'merge','combine':True}),1)['error']=='plan.changed'
    merged=job('combined',[a,b],'merge',combine=True,dedup=True)
    assert execute(merged,[4])['duplicates']==1
    records=[json.loads(line) for line in (root/'combined.pst.items.jsonl').read_text().splitlines()]
    assert sum(row['kind']=='duplicate' for row in records)==1
    assert len({row['output'] for row in records if row['kind']=='item_map'})==4
    conflict=job('conflict',[a],'year')
    conflict=confirm(conflict,run(conflict))
    taken=root/'conflict-2024.pst'
    taken.write_bytes(b'occupied')
    assert run(conflict,1)['error']=='collision' and taken.read_bytes()==b'occupied'
    bad=root/'broken.pst'
    bad.write_bytes(b'broken')
    assert run(job('bad',[a,bad],'merge'),1)['source']==2
    assert not (root/'bad.pst').exists()
    assert before==list(map(digest,(a,b,ost)))
    print('source SHA-256',before)
    def extra(name,mode,n):
        p=root/(name+'.pst')
        subprocess.run([builder,p,'--'+mode,str(n)],check=True,stdout=subprocess.DEVNULL)
        return p
    tree=extra('tree','recovery-tree',3)
    broken_item=extra('damaged','incomplete',3)
    execute(job('by-folder',[tree],'folder'),[3,1],['Team A-Contracts','Team B-Contracts'])
    execute(job('single',[extra('one','archive',1)],'year'),[1],[first[:4]])
    names=extra('names','archive-names',3)
    execute(job('safe',[names],'folder'),[1]*6,
            ['客户_资料_______','_CON','Folder','Team A-In_box','Team A-in_box (2)','长'*179])
    partial=job('partial',[tree,broken_item],'merge')
    partial=confirm(partial,run(partial))
    result=run(partial,3)
    assert [o['written'] for o in result['outcomes']]==[4,2]
    assert [o['failed'] for o in result['outcomes']]==[0,1]
    assert run(dict(partial,resume=True),3)['outcomes']==result['outcomes']
    cap=300000
    limited=job('limit',[extra('payloads','recovery',30)],'size',bytes=cap)
    counts=[v['count'] for v in run(limited)['volumes']]
    assert len(counts)>1 and sum(counts)==30
    assert all(int(v['size'])<=cap for v in execute(limited,counts)['results'])
    typed=[extra('type'+str(i),'archive-type',i) for i in (1,2)]
    execute(job('typed',typed,'merge',combine=True,dedup=True),[3])
    entries=[json.loads(line) for line in (root/'typed.pst.items.jsonl').read_text().splitlines()]
    assert len({row['folder'] for row in entries if row['kind']=='item_map'})==1
    assert len({row['output'] for row in entries if row['kind']=='folder_map' and row['nid']==32898})==2
    associated=extra('associated','archive-fai',2)
    assert execute(job('hidden',[associated],'folder'),[3],['Scale archive 1'])['fai']==1
    assert execute(job('with-hidden',[associated,a],'merge',dedup=True),[6])['fai']==1
    for name,normal in (('hidden-Scale archive 1',2),('with-hidden',5)):
        report=json.loads((root/(name+'.pst.report.json')).read_text())
        assert report['converted_fai']==1 and report['converted_normal']==normal
    embedded=extra('embedded','center','embedded')
    execute(job('embedded-copy',[embedded],'folder'),[21],['M7 synthetic corpus'])
    from center_worker import Worker,ok,scan,center
    worker=Worker(exe)
    try:
        ok(worker,'hello')
        def nested(path):
            ok(worker,'open',path=str(path))
            result=scan(worker)
            assert result['eligible']==result['matches']==21
            assert [n+1 for n,r in enumerate(result['rows']) if r['type']=='msg']==[1,2,21]
            data=bytearray()
            while True:
                piece=center(worker,'open_chunk',job=result['job'],key=1,offset=len(data))
                assert piece['hex']
                data.extend(bytes.fromhex(piece['hex']))
                if len(data)==piece['total']:
                    break
            assert data[:8]==bytes.fromhex('d0cf11e0a1b11ae1')
            return data
        assert nested(embedded)==nested(root/'embedded-copy-M7 synthetic corpus.pst')
    finally:
        worker.close()


if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('exe')
    p.add_argument('builder')
    p.add_argument('--keep',type=Path)
    args=p.parse_args()
    if args.keep:
        args.keep.mkdir()
        verify(args.exe,args.builder,args.keep.resolve())
    else:
        with tempfile.TemporaryDirectory() as tmp:
            verify(args.exe,args.builder,Path(tmp))
