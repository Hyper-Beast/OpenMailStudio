"""Exercise the shipping scheduler and real workers. Only file dialogs are replaced."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from hashlib import sha256


class Workspace:
    def __init__(self, driver, exe, mib=512, cap=512<<20):
        self.p = subprocess.Popen([driver, exe, str(mib), str(cap)], stdin=-1, stdout=-1)
        self.state = {}

    def call(self, action, expect=True, **args):
        current = {k:self.state.get(k,'0') for k in ('job','revision')}
        current.update(args)
        self.p.stdin.write((json.dumps(dict(action=action, **current))+'\n').encode())
        self.p.stdin.flush()
        line=self.p.stdout.readline()
        assert line, (action,self.p.poll())
        self.state = r = json.loads(line)
        assert r['ok'] == expect, (action,r['sources'])
        assert len(r['rows'])<=100 and r['heavy']<=1
        return r

    def drain(self):
        r=self.call('drain')
        assert not r['busy'] and not r['assigned'] and not r['heavy'] and not r['queued'],r['sources']
        return r

    def pages(self):
        rows=[]
        while len(rows)<self.state['matches']:
            page=self.call('page',offset=len(rows))
            assert page['rows']
            rows.extend(page['rows'])
        assert len(rows)==len({x['ref'] for x in rows})==self.state['matches']
        return rows

    def close(self):
        self.p.stdin.close()
        assert self.p.wait(timeout=20)==0


def run(root,driver,exe,builder):
    def sample(sub,name,mode,n):
        d=root/sub
        d.mkdir()
        p=d/name
        subprocess.run([builder,p,mode,n],check=True,stdout=subprocess.DEVNULL)
        return p
    a,b=[sample(k,'same.pst','--center',k) for k in 'AB']
    c=sample('c','same.ost','--archive','3')
    d=sample('d','many.pst','--center','150')
    broken=root/'broken.pst'
    broken.write_bytes(b'broken')
    paths=[a,b,c,d,broken]
    before=[sha256(p.read_bytes()).digest() for p in paths]
    cache=Workspace(driver,exe)
    try:
        cache.call('add',paths=[str(a)])
        first=cache.drain()['sources'][0]['id']
        cache.call('query',kind='attachments',filter={'types':['pdf']},scope=[first],sort='date')
        original=cache.drain()
        assert original['matches']==75
        ref=original['rows'][0]['ref']
        cache.call('select',source=first,ref=ref,checked=True)
        added=cache.call('add',paths=[str(b)],extend=True)
        assert added['matches']==75 and added['selected']==1 and not added['queued']
        merged=cache.drain()
        assert merged['matches']==150 and merged['counts']['pdf']==150
        assert merged['sources'][0]['opens']==2 and merged['sources'][1]['opens']==1
        cache.call('locate',source=first,ref=ref)
        for key in ('title','sender','size','date'):
            reordered=cache.call('sort',sort=key,descending=True)
            assert not reordered['busy'] and reordered['selected']==1
            assert reordered['sources'][0]['opens']==2
        cache.call('sort',sort='bogus',descending=False,expect=False)
        cache.call('page',revision=merged['revision'],expect=False)
        both=[s['id'] for s in merged['sources']]
        cache.call('visibility',scope=[first,first],expect=False)
        cache.call('visibility',scope=['99999'],expect=False)
        visible=cache.call('visibility',scope=both[1:])
        assert visible['matches']==visible['counts']['pdf']==75 and not visible['selected']
        assert all(x['source']==both[1] for x in cache.pages())
        cache.call('locate',source=first,ref=ref,expect=False)
        cache.call('select',source=first,ref=ref,checked=False,expect=False)
        cache.call('save',directory=str(root),expect=False)
        other=visible['rows'][0]
        cache.call('select',source=both[1],ref=other['ref'],checked=True)
        chosenOnly=root/'visible'
        chosenOnly.mkdir()
        cache.call('save',directory=str(chosenOnly))
        cache.call('clear_search',expect=False)
        cache.call('visibility',scope=both,expect=False)
        assert cache.drain()['report']['saved']==1
        assert len(list(chosenOnly.iterdir()))==1
        cache.call('select',all=True,checked=True)
        assert cache.state['selected']==75
        cache.call('select',all=True,checked=False)
        hidden=cache.call('visibility',scope=[])
        assert not hidden['matches'] and not hidden['rows'] and not hidden['counts']
        restored=cache.call('visibility',scope=both)
        assert restored['matches']==150 and restored['selected']==1
        assert [s['opens'] for s in restored['sources']]==[2,2]
        cache.call('locate',source=first,ref=ref)
        def repeat(scope):
            cache.call('query',kind='attachments',filter={'types':['pdf']},scope=scope,
                       reuse=True,sort='date',descending=True)
            return cache.drain()
        same=repeat(both)
        assert same['selected']==1 and [s['opens'] for s in same['sources']]==[2,2]
        assert not same['report'] and all(not s['report'] for s in same['sources']),same['report']
        extra=sample('extra','same.pst','--center','B')
        cache.call('add',paths=[str(extra)])
        ids=[s['id'] for s in cache.drain()['sources']]
        wider=repeat(ids)
        assert wider['matches']==225 and wider['selected']==1
        assert [s['opens'] for s in wider['sources']]==[2,2,2]
        extra.write_bytes(a.read_bytes())
        changed=repeat(ids)
        assert changed['sources'][2]['state']=='invalid' and changed['matches']==150
        assert changed['selected']==1 and changed['sources'][0]['opens']==2
        cache.call('save',directory=str(chosenOnly))
        assert cache.drain()['report']['saved']==1
        cache.call('add',paths=[str(d)],extend=True)
        extended=cache.drain()
        assert not extended['report'] and all(not s['report'] for s in extended['sources'])
        cache.call('query',kind='attachments',filter={'types':['excel']},scope=ids,reuse=True)
        assert cache.drain()['selected']==0
        cache.call('locate',source=first,ref=ref,expect=False)
    finally:
        cache.close()
    w=Workspace(driver,exe)
    try:
        start=w.call('add',paths=list(map(str,paths)))
        ids=[x['id'] for x in start['sources']]
        assert start['queued']==4 and start['assigned']==512<<20
        r=w.drain()
        print('probe',r['sources'],flush=True)
        assert [s['state'] for s in r['sources']]==['suspended']*4+['error']
        assert all('path' not in s for s in r['sources'])
        w.call('query',kind='mail',query='Recovery',scope=['99999'],expect=False)
        w.call('query',kind='mail',query='Recovery',scope=ids[:2],job='981',expect=False)
        w.call('resize',mib=1536)
        w.call('query',kind='mail',query='Recovery',scope=ids[:2])
        assert w.call('resize',mib=512)['assigned']==1536<<20
        assert w.call('park')['assigned']==0
        assert w.call('resume')['assigned']==512<<20
        assert w.drain()['matches']==300 and w.state['sources'][-1]['state']=='error'
        beforeHide=w.pages()
        w.call('visibility',scope=ids[1:2])
        assert w.pages()==[row for row in beforeHide if row['source']==ids[1]]
        w.call('visibility',scope=ids[:2])
        assert w.pages()==beforeHide
        old=w.state
        w.call('clear_search',job='99999',expect=False)
        cleared=w.call('clear_search')
        assert not any(cleared[k] for k in ('scratch','matches','rows','selected','busy','counts'))
        assert [s['id'] for s in cleared['sources']]==ids
        assert not any(s['inScope'] or s['matches'] or s['scanned'] for s in cleared['sources'])
        w.call('visibility',scope=ids[:2],job=old['job'],expect=False)
        w.call('locate',source=beforeHide[0]['source'],ref=beforeHide[0]['ref'],expect=False)
        w.call('query',kind='mail',query='Recovery',scope=ids[:2])
        w.call('clear_search')
        assert not w.drain()['scratch']
        w.call('query',kind='mail',query='Recovery',scope=ids[:3])
        w.call('cancel',source=ids[1])
        assert w.drain()['matches']==153
        baseline=[]
        for i in ids[:4]:
            w.call('query',kind='mail',query='Recovery',scope=[i])
            r=w.drain()
            assert r['sources'][ids.index(i)]['state']=='complete',r['sources']
            baseline.extend(w.pages())
        assert len(baseline)>128
        w.call('query',kind='mail',query='Recovery',scope=ids,sort='date',descending=True)
        r=w.drain()
        assert r['partial'] and r['matches']==len(baseline)
        rows=w.pages()
        def values(rows):
            return sorted((x['source'],x['title'],x['date'],x['folder']) for x in rows)
        assert values(rows)==values(baseline)
        assert [int(x['date']) for x in rows]==sorted([int(x['date']) for x in rows],reverse=True)
        hit=rows[0]
        w.call('locate',source=hit['source'],ref=hit['ref'])
        w.call('locate',source=ids[-1],ref=hit['ref'],expect=False)
        first=next(x for x in rows if x['source']==ids[0])
        scoped={ids[0]:first['ref']}
        w.call('query',kind='mail',query='Recovery',scope=ids[:2],folders={ids[1]:first['ref']},expect=False)
        w.call('query',kind='mail',query='Recovery',scope=ids[:2],folders=scoped)
        assert w.drain()['matches']==150+sum(x['source']==ids[0] and x['folder']==first['folder'] for x in rows)
        count=w.state['matches']
        w.call('query',kind='attachments',filter={},scope=ids[:2],folders=scoped)
        assert w.drain()['matches']==count
        mail=r['revision']
        w.call('query',kind='attachments',filter={'name':'合同*','types':['pdf','excel']},scope=ids[:2]+[ids[3]])
        r=w.drain()
        print('attachments',r['sources'],r['counts'],flush=True)
        assert r['matches']==450 and r['counts']['pdf']==225 and r['counts']['excel']==225
        w.call('select',all=True,checked=True,ref=r['rows'][0]['ref'],expect=False)
        w.call('select',all=True,checked=True)
        canceled=root/'canceled'
        canceled.mkdir()
        w.call('save',directory=str(canceled))
        w.call('until_saved')
        w.call('stop')
        r=w.drain()
        saved=r['report']['saved']
        assert 0<saved<150 and saved==len(list(canceled.iterdir())),r['report']
        assert saved+r['report']['remaining']==450 and r['selected']==450
        w.call('retry',source=ids[1])
        rescanned=w.drain()
        assert rescanned['job']!=r['job'] and rescanned['matches']==450
        assert not rescanned['report'] and all(not s['report'] for s in rescanned['sources'])
        w.call('stop',job=r['job'],expect=False)
        w.call('page',revision=mail,expect=False)
        w.call('query',kind='attachments',filter={'name':'合同*','subject':'sample 0001','types':['pdf']},scope=ids[:2]+[ids[3]])
        assert w.drain()['matches']==3
        w.call('select',all=True,checked=True)
        w.call('close',source=ids[3])
        assert w.state['selected']==2 and w.state['matches']==2
        out=root/'files'
        out.mkdir()
        w.call('save',directory=str(out))
        r=w.drain()
        assert r['report']['saved']==2 and not r['report']['remaining'],r
        assert sorted(p.read_bytes() for p in out.glob('*.PDF'))==[b'A0',b'B0']
        assert before==[sha256(p.read_bytes()).digest() for p in paths]
        assert a.stat().st_size==b.stat().st_size
        a.write_bytes(b.read_bytes())
        changed_out=root/'changed-during-save'
        changed_out.mkdir()
        w.call('save',directory=str(changed_out))
        r=w.drain()
        assert r['sources'][0]['state']=='invalid' and r['selected']==r['matches']==1
        assert r['partial'] and r['report']['saved']==1 and r['report']['remaining']==1,r['report']
        assert r['sources'][0]['report']['remaining']==1
        assert [p.read_bytes() for p in changed_out.iterdir()]==[b'B0']
        w.call('retry',source=ids[0],expect=False)
        w.call('retry',source=ids[1])
        assert w.drain()['matches']==1
        w.call('query',kind='mail',query='Recovery',scope=ids[1:3],body=True)
        w.call('cancel',source=ids[1])
        assert w.drain()['matches']==3
        w.call('query',kind='mail',query='Recovery',scope=ids[1:3])
        w.call('stop')
        assert w.drain()['matches']==0
    finally:
        w.close()
    # SQLITE_FULL on one source must leave the completed source queryable.
    w=Workspace(driver,exe,cap=40960)
    try:
        w.call('add',paths=[str(c),str(b)])
        ids=[s['id'] for s in w.drain()['sources']]
        w.call('query',kind='mail',query='Recovery',scope=ids)
        r=w.drain()
        assert r['partial'] and r['sources'][1]['error']=='workspace.disk',r['sources']
        assert r['matches']==3 and r['sources'][1]['matches']==0
        w.call('close',source=ids[1])
        assert w.state['matches']==3 and len(w.pages())==3
    finally:
        w.close()
    # The overflowing source must not strand unusable rows, format counts
    # or disk pages that the next mailbox needs.
    small=sample('small','small.pst','--center','3')
    last=sample('last','last.pst','--center','19')
    w=Workspace(driver,exe,cap=40960)
    try:
        w.call('add',paths=list(map(str,[small,b,last])))
        ids=[s['id'] for s in w.drain()['sources']]
        w.call('query',kind='attachments',filter={},scope=ids)
        r=w.drain()
        assert [s['matches'] for s in r['sources']]==[3,0,19],r['sources']
        assert r['partial'] and r['sources'][1]['error']=='workspace.disk'
        assert r['matches']==r['counts']['all']==len(w.pages())==22
        assert w.call('select',all=True,checked=True)['selected']==22
        dest=root/'after-full'
        dest.mkdir()
        w.call('save',directory=str(dest))
        receipt=w.drain()['report']
        assert receipt['saved']==len(list(dest.iterdir()))==22 and not receipt['remaining']
        w.call('query',kind='attachments',filter={'name':'合同-采购000.PDF'},scope=ids)
        r=w.drain()
        assert not r['partial'] and r['matches']==4 and r['selected']==0
        assert [s['matches'] for s in r['sources']]==[1,2,1]
    finally:
        w.close()


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as root:
        run(Path(root),*sys.argv[1:])
