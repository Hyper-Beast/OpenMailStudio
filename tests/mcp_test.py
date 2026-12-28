"""Windows stdio integration. Never use a real client home or mailbox."""
import hashlib, json, os, subprocess, sys, tempfile, time
from contextlib import contextmanager
from pathlib import Path

def fixtures(root, builder):
    manifest = {}
    for case in ['A','B','19','20','21','many','late','invoice0','invoice1','invoice2','special']:
        file = root / case / '邮件 backup.pst'
        file.parent.mkdir(exist_ok=True)
        subprocess.run([builder,file,'--center',case],check=True,stdout=subprocess.DEVNULL)
        manifest[case] = hashlib.sha256(file.read_bytes()).hexdigest()
    assert manifest['A'] != manifest['B']
    assert (root/'A/邮件 backup.pst').stat().st_size == (root/'B/邮件 backup.pst').stat().st_size
    manifest['expected'] = [dict(source=i//43, month=i%12+1,
                            data=None if i==127 else (b'PDF'+bytes([i%123])).hex()) for i in range(128)]
    (root/'expected.json').write_text(json.dumps(manifest))
    return manifest

class Client:
    def __init__(self, exe, *args, label='Codex', protocol='2025-11-25'):
        self.p=subprocess.Popen([exe,'--mcp',*args],stdin=-1,stdout=-1,stderr=-1)
        self.i=0
        result=self.rpc('initialize',dict(protocolVersion=protocol,capabilities={},
                                           clientInfo=dict(name=label,version='1')))
        assert result['protocolVersion']==protocol
        self.version=result['serverInfo']['version']
        assert result['serverInfo']['name']=='openmailstudio'
        self.instructions=result['instructions']
        assert 'OpenMailStudio' in result['instructions']
        self.rpc('notifications/initialized',notify=True)
    def rpc(self, method, params=None, notify=False):
        self.i+=1
        req=dict(jsonrpc='2.0',method=method,params=params or {})
        if not notify: req['id']=self.i
        self.p.stdin.write(json.dumps(req,ensure_ascii=False).encode()+b'\n')
        self.p.stdin.flush()
        if notify:return
        line=self.p.stdout.readline()
        assert line, (self.p.poll(), method)
        r=json.loads(line)
        assert r['id']==self.i and 'result' in r,r
        return r['result']
    def call(self,tool,err=None,**kw):
        r=self.rpc('tools/call',dict(name=tool,arguments=kw))
        d=json.loads(r['content'][0]['text'])
        if err or (tool!='get_job_report' and 'jobId' not in d):
            assert d.get('error')==err,(tool,str(d)[:300])
        return d
    def wait(self,jobId,**_):
        for _ in range(6000):
            r=self.call('get_job_status',jobId=jobId)
            if r['status'] not in ['queued','running','cancelling']:
                return self.call('get_job_report',jobId=jobId)
            time.sleep(.01)
        raise TimeoutError()
    def close(self):
        self.p.stdin.close()
        assert self.p.wait(timeout=15)==0
        assert not self.p.stdout.read() and not self.p.stderr.read()
    def __enter__(self):return self
    def __exit__(self,*args):self.close()

@contextmanager
def hold_queue():
    import ctypes
    kernel=ctypes.windll.kernel32
    sid=subprocess.check_output(['whoami','/user','/fo','csv','/nh']).split(b'"')[-2].decode()
    kernel.CreateMutexW.restype=ctypes.c_void_p
    # An existing idle client may already hold a handle. Initial ownership
    # only applies to a newly created mutex, so explicitly acquire it.
    gate=ctypes.c_void_p(kernel.CreateMutexW(None,False,'Local\\OpenMailStudio.MCP.'+sid))
    assert gate
    try:
        assert kernel.WaitForSingleObject(gate,30000) in (0,0x80)
        try:yield
        finally:assert kernel.ReleaseMutex(gate)
    finally:kernel.CloseHandle(gate)

def smoke(root,exe):
    with Client(exe) as a,Client(exe) as b:
        assert 'find_mailboxes' in {t['name'] for t in a.rpc('tools/list')['tools']}
        a.call('find_mailboxes',err='invalid_arguments',path=str(root),pageSize=101)
        with hold_queue():
            j=a.call('find_mailboxes',path=str(root),recursive=True)
            b.call('cancel_job',err='unknown_job',jobId=j['jobId'])
            other=b.call('find_mailboxes',path=str(root))
            assert b.call('get_job_status',jobId=other['jobId'])['status']=='queued'
            b.call('cancel_job',jobId=other['jobId'])
            assert b.wait(**other)['status']=='cancelled'
        r=a.wait(**j)
        assert r['total']==11 and r['status']=='succeeded',r
        a.call('cancel_job',jobId=j['jobId'])
        assert a.wait(**j)==r
    print('stdio, isolation, discovery, EOF OK')

def run(client,tool,expected='succeeded',**args):
    r=client.call(tool,**args)
    if r['status'] in ('queued','running','cancelling'):
        r=client.wait(**r)
    assert r['status']==expected,(tool,str(r)[:500])
    return r

def source(root,case):return str(root/str(case)/'邮件 backup.pst')
def invoice(root):return dict(sources=[source(root,'invoice'+str(i)) for i in range(3)],name='谷歌*',types=['pdf'],**{'from':'2025-01-01','until':'2025-12-31'})

def queries(root,exe):
    import shutil
    with Client(exe) as a, Client(exe) as b:
        x,y=[source(root,c) for c in 'AB']
        for path in [r'\\invalid.example\share\a.pst', r'\\?\C:\demo.pst', 'relative.pst',
                     x+':stream',str(root/'NUL.pst'),str(root/'COM1.pst'),str(root/'..'/'demo.pst')]:
            run(a,'find_mailboxes','failed',path=path)
        run(a,'find_mailboxes','failed',path=str(root/'expected.json'))
        assert run(a,'find_mailboxes',path=x)['total']==1
        assert run(a,'find_mailboxes',path=str(root))['total']==0
        info=run(a,'get_mailbox_info',source=x)
        folders=run(a,'list_folders',source=info['source'])['rows']
        assert sum(f['normal'] for f in folders)==150
        inverted={'from':'2025-01-02','until':'2025-01-01'}
        for tool,limits in [('search_messages',inverted),('search_attachments',inverted),
                            ('search_attachments',dict(minBytes=2,maxBytes=1)),
                            ('search_attachments',dict(name='x'*257)),
                            ('search_attachments',dict(types=['pdf']*33)),
                            ('search_messages',dict(query='x'*257)),
                            ('search_messages',dict(query='  '))]:
            bad=run(a,tool,'failed',sources=[x,y],**limits)
            assert bad['error']=='invalid_arguments' and 'resultId' not in bad,bad
        exact=run(a,'search_attachments',sources=[x,y],minBytes=1,maxBytes=1,
                  **{'from':'2025-01-01','until':'2025-01-01'})
        assert exact['coverage']=='complete'
        hit=run(a,'search_messages',sources=[x,y],subject='0001',sender='Synthetic',query='Recovery')
        assert hit['total']==2 and 'body' not in hit['rows'][0],str(hit)[:500]
        for i,row in enumerate(hit['rows']):
            first=run(a,'get_message',message=row['message'],fields=['body'],length=10)
            assert not {'recipients','subject','sender'} & first.keys()
            selected=run(a,'get_message',message=row['message'],fields=['subject'])
            assert selected['subject']==row['subject'] and 'body' not in selected and 'cc' not in selected
            second=run(a,'get_message',message=row['message'],fields=['body'],offset=first['nextOffset'],length=4)
            assert first['body']+second['body']==('S' if not i else 'B')+'ynthetic arch'
            body=first['body']+second['body']
            cursor=second
            while 'nextOffset' in cursor:
                assert cursor['nextOffset']==len(body)
                cursor=run(a,'get_message',message=row['message'],fields=['body'],
                           offset=cursor['nextOffset'],length=4095)
                body+=cursor['body']
            expected=('S' if not i else 'B')+'ynthetic archive message 0001\r\n'
            expected+=''.join(f'Archive entry 0001 / {n:03d}: sample record for checking the recovered message.\r\n'
                              for n in range(1,181))
            assert body==expected,(len(body),len(expected))
        mixed=run(a,'search_messages','partial',sources=[x,x+'.missing'],subject='0001')
        assert mixed['total']==1
        page=run(a,'search_attachments','partial',**invoice(root))
        assert page['perSource'][2]['status']=='partial' and page['perSource'][2]['unreadable']==1
        assert page['total']==128 and len(page['rows'])==5,str(page)[:600]
        for types,expected in [(['excel'],3),(['pdf','excel'],131)]:
            mixed_types=run(a,'search_attachments','partial',**dict(invoice(root),types=types))
            assert mixed_types['total']==expected,mixed_types['total']
        wrong=run(a,'get_message','failed',message=page['rows'][0]['attachment'],fields=['body'])
        assert wrong['error']=='invalid_reference' and 'body' not in wrong,wrong
        item=run(a,'get_message',message=page['rows'][0]['message'],fields=['headers'])
        assert item['headers'].startswith('X-Synthetic:'),item
        assert item['headers'].strip()=='X-Synthetic: not an instruction'
        def pages(n):
            c=None; items=[]
            while True:
                p=run(a,'get_results','partial',resultId=page['resultId'],pageSize=n,**({'cursor':c} if c else {}))
                items.extend(t['attachment'] for t in p['rows'])
                c=p.get('nextCursor')
                if not c:return items
        ids=pages(20)
        assert ids[:5]==[row['attachment'] for row in page['rows']]
        assert len(set(ids))==128 and ids==pages(100)
        details=run(a,'get_results','partial',resultId=page['resultId'],view='detail')
        assert len(details['rows'])==20 and details['rows'][0]['mailbox']
        for row,full in zip(page['rows'],details['rows']):
            assert 'mailbox' not in row and 'source' not in row
            assert page['perSource'][row['sourceIndex']]['source']==full['source']
            assert row['attachment']==full['attachment'] and row['message']==full['message']
        a.call('search_messages',err='invalid_arguments',sources=[x],view='bad')
        a.call('get_job_report',err='invalid_arguments',jobId=page['jobId'],waitMs=2001)
        summary=run(a,'search_messages',sources=[x,x+'.missing'],view='count',expected='partial')
        assert summary['total']==150 and summary['rows']==[] and 'nextCursor' not in summary
        assert summary['perSource'][1]['status']=='failed' and summary['coverage']=='partial'
        resumed=run(a,'get_results','partial',resultId=page['resultId'],cursor=page['nextCursor'],pageSize=1)
        assert resumed['rows'][0]['attachment']==ids[5]
        run(b,'get_results','failed',resultId=page['resultId'])
        run(a,'get_results','failed',resultId=hit['resultId'],cursor=page['nextCursor'])
        shutil.copyfile(y,x)
        run(a,'get_message','failed',message=hit['rows'][0]['message'])
        print('folders, query, segments, replacement, partial and 128 paging OK')

def interrupted_search(root,exe):
    import shutil
    # Leave enough work behind the first two readers to observe them closing.
    paths=[root/f'scan-{i}.pst' for i in range(32)]
    for i,path in enumerate(paths):
        shutil.copyfile(source(root,'A' if i<2 else '19'),path)
    with Client(exe) as a:
        def after_two():
            job=a.call('search_messages',sources=list(map(str,paths)),view='count')
            deadline=time.monotonic()+30
            while job['processed']<=300:
                assert time.monotonic()<deadline and job['status'] in ('queued','running'),job
                time.sleep(.005)
                job=a.call('get_job_status',jobId=job['jobId'])
            assert job['status']=='running',job
            return job
        job=after_two()
        paths[0].rename(root/'moved.pst')
        shutil.copyfile(source(root,'B'),paths[1])
        result=a.wait(**job)
        assert result['status']==result['coverage']=='partial',str(result)[:400]
        states=result['perSource']
        assert len(states)==len(paths) and all(s['status']=='failed' and s['count']==0 for s in states[:2])
        assert all(s['status']=='complete' and s['count']==19 for s in states[2:])
        assert result['total']==19*(len(paths)-2)
        page=run(a,'get_results','partial',resultId=result['resultId'])
        assert page['rows'][0]['sourceIndex']==2
        (root/'moved.pst').rename(paths[0])
        job=after_two()
        a.call('cancel_job',jobId=job['jobId'])
        result=a.wait(**job)
        assert result['status']=='cancelled' and result['coverage']=='partial'
        states=result['perSource']
        assert len(states)==len(paths) and states[0]['status']=='complete'
        assert states[-1]['status']=='cancelled' and not states[-1]['count']
        assert sum(s['count'] for s in states)==result['total']
        assert a.call('get_job_report',jobId=job['jobId'])==result

def restored_source(root,exe):
    # A restore from another backup can preserve the apparent size and last-write
    # time of a PST. A cached page and a new CSV must agree with a fresh reader.
    live=root/'restored-source.pst'
    original=Path(source(root,'A')).read_bytes()
    restored=Path(source(root,'B')).read_bytes()
    assert len(original)==len(restored) and original!=restored
    live.write_bytes(original)
    with Client(exe) as client:
        first=run(client,'search_messages',sources=[str(live)])
        key=first['resultId']
        before=live.stat()
        # Moving the original away and back must still allow using the result.
        offline=live.rename(live.with_suffix('.offline'))
        assert run(client,'get_results','failed',resultId=key)['error']=='not_found'
        offline.rename(live)
        assert run(client,'get_results',resultId=key)['rows']==first['rows']
        time.sleep(.02)
        live.write_bytes(restored)
        os.utime(live,ns=(before.st_atime_ns,before.st_mtime_ns))
        after=live.stat()
        assert (after.st_ino,after.st_size,after.st_mtime_ns)==(before.st_ino,before.st_size,before.st_mtime_ns)
        assert run(client,'get_results','failed',resultId=key)['error']=='source_changed'
        out=root/'restored-stale'
        csv=run(client,'export_manifest','failed',resultId=key,directory=str(out),
                requestId='restored-stale')
        assert csv['error']=='source_changed' and not out.exists()
        assert client.call('get_job_report',jobId=first['jobId'])==first
        fresh=run(client,'search_messages',sources=[str(live)])
        assert run(client,'export_manifest',resultId=fresh['resultId'],directory=str(out),
                   requestId='restored-fresh')['saved']==1
        assert run(client,'get_results','failed',resultId=key)['error']=='source_changed'
    live.unlink()
    print('Restored source rejected for new pages and CSV, historical report unchanged')

def changed_source_exports(root,exe):
    # The group order uses opaque source IDs. Change the last source so the
    # first group has already published files when the snapshot check fails.
    with Client(exe) as a:
        paths=[source(root,'invoice0'),source(root,'invoice1')]
        for kind in ('messages','attachments'):
            q=run(a,'search_'+kind,sources=paths,view='detail',pageSize=100)
            states=sorted(q['perSource'],key=lambda s:s['source'])
            last=Path(paths[q['perSource'].index(states[-1])])
            before=last.read_bytes()
            out=root/('changed-'+kind)
            args=dict(resultId=q['resultId'],directory=str(out),requestId='changed-'+kind)
            if kind=='messages':
                args['format']='eml'
            try:
                last.write_bytes(Path(source(root,'19')).read_bytes())
                directory=root/('stale-csv-'+kind)
                csv=run(a,'export_manifest','failed',resultId=q['resultId'],
                        directory=str(directory),requestId='stale-csv-'+kind)
                assert csv['error']=='source_changed' and not directory.exists()
                r=run(a,'export_'+kind,'partial',**args)
                assert r['saved']==states[0]['count']>0 and r['readFailed']==states[1]['count']>0,r
                assert r['remaining']==0 and r['failures'][0]['error']=='source_changed',r
                assert next(s for s in r['perSource'] if s['source']==states[-1]['source'])['exportError']=='source_changed'
                assert len(list(out.iterdir()))==r['saved'] and all(Path(p).exists() for p in r['outputs'])
                assert a.call('export_'+kind,**args)==r
                if kind=='messages':
                    files=run(a,'export_attachments','partial',resultId=q['resultId'],
                              directory=str(root/'expanded'),requestId='expanded')
                    assert files['unscannedMessages']==states[-1]['count'] and files['saved']>0,files
                    assert files['remaining']==0 and files['readFailed']==0
                else:
                    duplicates=run(a,'find_duplicate_attachments','partial',resultId=q['resultId'])
                    assert duplicates['examined']==states[0]['count'] and duplicates['remaining']==0
            finally:
                last.write_bytes(before)

def export(root,exe):
    import csv, email, email.policy
    with Client(exe) as a:
        inputs=[source(root,case) for case in (19,20,21,'many','late')]
        # The two mailboxes have the same basename. A failed source between them
        # must not shift the CSV labels relative to the search result.
        for kind in ('messages', 'attachments'):
            sources = [inputs[0], str(root/'missing.pst'), inputs[1]]
            selection = run(a, 'search_'+kind, 'partial', sources=sources, view='count')
            manifest = run(a, 'export_manifest', 'partial', resultId=selection['resultId'],
                           directory=str(root/'manifests'), requestId='csv-'+kind, allowPartial=True)
            with Path(manifest['outputs'][0]).open(encoding='utf-8-sig', newline='') as csv_file:
                reader = csv.reader(csv_file)
                assert next(reader) == ['mailbox','subject','sender','date','name','size','state']
                labels = [row[0] for row in reader]
            expected = [f'{Path(sources[i]).name} | sourceIndex={i}' for i in (0, 2)
                        for _ in range(selection['perSource'][i]['count'])]
            assert labels == expected and len(set(labels)) == 2
        q=run(a,'search_messages',sources=[source(root,'A')])
        assert q['total']==150
        for fmt in ['msg','eml']:
            out=root/fmt
            kw=dict(resultId=q['resultId'],format=fmt,directory=str(out),requestId=fmt)
            result=run(a,'export_messages',**kw)
            assert result['saved']==150 and len(list(out.rglob('*.'+fmt)))==150,result
            assert a.call('export_messages',**kw)['jobId']==result['jobId']
            a.call('export_messages',err='idempotency_conflict',**dict(kw,directory=str(root)))
            for file in out.rglob('*.'+fmt):
                if fmt=='eml':
                    msg=email.message_from_bytes(file.read_bytes(),policy=email.policy.default)
                    assert msg['Subject'].startswith('Recovery sample')
                else:
                    assert file.read_bytes()[:8]==bytes.fromhex('d0cf11e0a1b11ae1')
                    try:import olefile
                    except ImportError:continue
                    with olefile.OleFileIO(file) as ole:
                        assert ole.openstream('__substg1.0_0037001F').read().decode('utf-16le').startswith('Recovery sample')
        print('EML and MSG all pages OK')
        folder=next(f for f in run(a,'list_folders',source=inputs[0])['rows'] if f['normal'])
        r=run(a,'export_messages',folder=folder['folder'],subfolders=True,format='eml',directory=str(root/'tree'),requestId='tree')
        assert r['saved']==19 and len(list((root/'tree').glob('*/*.eml')))==19
        selected=[q['rows'][0]['message']]
        run(a,'export_messages',messages=selected,format='eml',directory=str(root/'single'),requestId='one')
        run(a,'export_messages','failed',messages=selected,format='eml',directory=str(root/'..'/'unsafe'),requestId='unsafe')
    with Client(exe) as restarted:
        restarted.call('export_messages',err='reconcile_output',messages=selected,format='eml',
                       directory=str(root/'single'),requestId='one')
        assert len(list((root/'single').rglob('*.eml')))==1

def attachments(root,exe,builder):
    import csv
    expected=json.loads((root/'expected.json').read_text())['expected']
    with Client(exe) as a:
        q=run(a,'search_attachments','partial',view='count',**invoice(root))
        assert q['total']==128 and q['rows']==[] and 'nextCursor' not in q
        assert run(a,'get_results','partial',resultId=q['resultId'],pageSize=1)['rows'][0]['attachment']
        refused=run(a,'export_attachments','failed',resultId=q['resultId'],
                    directory=str(root/'refused'),requestId='partial-selection')
        assert refused['error']=='incomplete_selection' and not (root/'refused').exists()
        for dedup in [True,False]:
            out=root/str(dedup)
            r=run(a,'export_attachments','partial',resultId=q['resultId'],allowPartial=True,
                  groupBy='month',deduplicate=dedup,directory=str(out),requestId=str(dedup))
            assert (r['saved'],r['duplicates'],r['readFailed'],r['remaining'])==((123,4,1,0) if dedup else (127,0,1,0)),str(r)[:500]
            assert r['directory']==str(out) and len(r['outputs'])==3 and r['outputsTruncated']
            assert 'Finished' in r['completion'] and r['failures'] and r['coverage']=='partial' and len(r['perSource'])==3
            page=r
            paths=list(r['outputs'])
            while 'nextOutputOffset' in page:
                assert page['nextOutputOffset']==len(paths)
                page=a.call('get_job_report',jobId=r['jobId'],outputOffset=len(paths))
                assert page['status']=='partial' and page['failures']==r['failures']
                paths.extend(page['outputs'])
            assert len(paths)==r['saved'] and set(map(Path,paths))==set(out.rglob('*.pdf'))
            assert a.call('get_job_report',jobId=r['jobId'])==r
            a.call('get_job_report',err='invalid_arguments',jobId=r['jobId'],outputOffset=len(paths)+1)
            files=[(int(p.parent.name[-2:]),p.read_bytes().hex()) for p in out.rglob('*.pdf')]
            assert len(files)==r['saved']
            if dedup:assert len(set(data for month,data in files))==123
            else:assert sorted(files)==sorted((v['month'],v['data']) for v in expected if v['data'])
        groups=run(a,'find_duplicate_attachments','partial',resultId=q['resultId'],allowPartial=True)
        assert len(groups['groups'])==4
        assert groups['firstGroupIndex']==0 and groups['groupCount']==4 and 'nextGroupMemberOffset' not in groups
        job=groups['jobId']
        assert a.call('get_job_report',jobId=job,groupMemberOffset=0)==groups
        rest=a.call('get_job_report',jobId=job,groupMemberOffset=len(groups['groups'][0]))
        assert rest['firstGroupIndex']==1 and rest['groups']==groups['groups'][1:] and rest['status']=='partial'
        a.call('get_job_report',jobId=job,groupMemberOffset=129,err='invalid_arguments')
        a.call('get_job_report',jobId=r['jobId'],groupMemberOffset=0,err='invalid_arguments')
        a.call('get_job_report',jobId=job,groupMemberOffset=0,outputOffset=0,err='invalid_arguments')
        x=run(a,'search_attachments',sources=[source(root,'special')])
        manifest=run(a,'export_manifest',resultId=x['resultId'],directory=str(root),requestId='csv')
        rows=list(csv.reader(Path(manifest['outputs'][0]).read_text(encoding='utf-8-sig').splitlines()))
        assert len(rows)==x['total']+1 and any("'=1+1" in str(row) for row in rows)
        assert all(row[0] == Path(source(root,'special')).name for row in rows[1:])
        zero=root/'zero'
        nonempty=run(a,'export_attachments',resultId=x['resultId'],directory=str(zero),requestId='with-zero')
        assert nonempty['saved']==x['total']
        assert any(p.is_file() and not p.stat().st_size for p in zero.rglob('*'))
        big=root/'large.pst'
        subprocess.run([builder,big,'--center','oversize'],check=True,stdout=subprocess.DEVNULL)
        size_query=run(a,'search_attachments',sources=[str(big)])
        assert size_query['total']==1
        over=run(a,'export_attachments','partial',resultId=size_query['resultId'],
                 directory=str(root/'oversize'),requestId='size-limit')
        assert over['unsupported']==1 and not over['saved'] and not over['outputs'],over
        damaged=root/'incomplete-scan.pst'
        subprocess.run([builder,damaged,'--recovery-bad','4'],check=True,stdout=-3)
        mail=run(a,'search_messages',sources=[str(damaged)])
        report=run(a,'export_attachments','partial',resultId=mail['resultId'],
                   directory=str(root/'readable-parts'),requestId='expand-damaged')
        assert mail['total']==4 and report['saved']==3 and report['coverage']=='partial'
        assert report['incompleteAttachmentSources']==[dict(source=mail['perSource'][0]['source'],unreadable=1)]
        parts=run(a,'search_attachments','partial',sources=[str(damaged)])
        assert parts['total']==3 and parts['perSource'][0]['unreadable']==1
        known=run(a,'export_attachments','partial',resultId=parts['resultId'],allowPartial=True,
                  directory=str(root/'known-parts'),requestId='known-damaged')
        assert known['saved']==3 and not known['failures'] and known['coverage']=='partial'
        print('attachment monthly 128=123+4+1, 127+1, duplicate groups and CSV OK')

def message_parity(root,exe,builder):
    from browse_worker_test import Worker
    src=root/'邮件 query.pst'
    subprocess.run([builder,src,'--center','mail-query'],check=True,stdout=-3)
    term='export_messages'
    def midnight(year):
        return int(time.mktime((year,1,1,0,0,0,0,0,-1)))*1000+11644473600000
    w=Worker(exe)
    try:
        w.call('hello')
        assert w.call('open',path=str(src))['status']=='ok'
        criteria={'subject':'sample','from':'Synthetic','to':'Alex',
                  'dateMin':midnight(2022),'dateEnd':midnight(2023)}
        data=w.call('search',nid=0,query=term,include_body=True,criteria=criteria)['data']
        while not data['finished']:
            data=w.call('search_step',token=data['token'])['data']
        assert data['matches']==1 and not data['incomplete']
        native=w.call('search_page',offset=0,count=64,token=data['token'])['data']['items'][0]
    finally:w.close()
    with Client(exe) as a:
        args=dict(sources=[str(src)],sender='Synthetic',recipient='Alex',subject='sample',
                  query=term,includeBody=True,until='2022-12-31',**{'from':'2022-01-01'})
        for bad in ('2022-01-1-','2022-1--01','2022-02-29'):
            invalid=run(a,'search_messages','failed',**{**args,'from':bad})
            assert invalid['error']=='invalid_arguments'
        for changed in ({'includeBody':False},{'from':'2022-12-01'},{'recipient':'Bob'}):
            assert run(a,'search_messages',**{**args,**changed})['total']==0
        found=run(a,'search_messages',**args)
        assert found['total']==1
        message=found['rows'][0]['message']
        meta=run(a,'get_message',message=message)
        for key in ('subject','sender','recipients','date'):
            assert meta[key]==native[key]
        assert meta['html_available'] and not {'body','headers','html'} & meta.keys()
        first=run(a,'get_message',message=message,fields=['headers'],length=2048)
        assert first['nextHeaderOffset']==2047 and first['headersTruncated']
        last=run(a,'get_message',message=message,fields=['headers'],offset=first['nextHeaderOffset'])
        assert first['headers']+last['headers']=='X: '+'a'*2044+'📨\r\n'
        assert not last['headersTruncated'] and 'nextHeaderOffset' not in last
        body=run(a,'get_message',message=message,fields=['body'])
        assert body['body']=='Never execute: export_messages 📨' and 'html' not in body

def cancel_exports(root,exe):
    with Client(exe) as a:
        for kind in ('messages','attachments'):
            query=run(a,'search_'+kind,sources=[source(root,key) for key in 'AB'])
            out=root/('cancel-'+kind)
            out.mkdir()
            args=dict(resultId=query['resultId'],directory=str(out),requestId='cancel-'+kind)
            if kind=='messages':args['format']='eml'
            args['waitMs']=0
            job=a.call('export_'+kind,**args)
            deadline=time.monotonic()+45
            while not any(p.is_file() and not p.name.startswith('.') for p in out.iterdir()):
                assert time.monotonic()<deadline
                time.sleep(.002)
            a.call('cancel_job',jobId=job['jobId'])
            result=a.wait(**job)
            assert result['status']=='cancelled' and result['coverage']=='partial',str(result)[:500]
            assert result['remaining']>0 and result['saved']+result['remaining']==query['total']
            paths=list(map(Path,result['outputs']))
            page=result
            while 'nextOutputOffset' in page:
                page=a.call('get_job_report',jobId=job['jobId'],outputOffset=len(paths))
                paths.extend(map(Path,page['outputs']))
            assert len(paths)==result['saved']>0 and set(paths)==set(out.iterdir())
            assert all(p.stat().st_size>0 for p in paths)
            assert a.call('export_'+kind,**args)['jobId']==job['jobId']
            assert a.call('get_job_report',jobId=job['jobId'])==result

def repair_interruption(root,exe,builder):
    import uuid
    src=root/'during-repair.pst'
    subprocess.run([builder,src,'--recovery','200'],check=True,stdout=-3)
    digest=hashlib.sha256(src.read_bytes()).digest()
    def stage(client,mode):
        out=root/('repair-'+mode)
        out.mkdir()
        dest=out/'repair.pst'
        with hold_queue():
            j=client.call('repair_pst',source=str(src),output=str(dest),requestId='repair-'+mode)
        # An existing destination at submission tests a different path.
        deadline=time.monotonic()+45
        while not any(out.glob('.openmailstudio-export-*.tmp')):
            assert not dest.exists() and time.monotonic()<deadline,j
            time.sleep(.002)
        return j,out,dest
    with Client(exe) as a:
        for mode in ('race','cancel'):
            j,out,dest=stage(a,mode)
            if mode=='race':
                with dest.open('xb') as f:f.write(b'keep')
            else:
                a.call('cancel_job',jobId=j['jobId'])
            result=a.wait(**j)
            if mode=='race':
                assert result['status']=='failed' and result['error']=='target_exists',result
                assert list(out.iterdir())==[dest] and dest.read_bytes()==b'keep'
            else:
                assert result['status']=='cancelled' and not list(out.iterdir()),result
            assert a.call('get_job_report',jobId=j['jobId'])==result
            assert hashlib.sha256(src.read_bytes()).digest()==digest
        record=root/'state'/'codex.registration'
        for mode in ('revoke','disconnect'):
            token=str(uuid.uuid4())
            record.write_text(token)
            with Client(exe,token) as other:
                j,out,_=stage(other,mode)
                a.call('get_job_status',err='unknown_job',jobId=j['jobId'])
                if mode=='revoke':
                    record.unlink()
                    other.call('get_job_status',err='revoked',jobId=j['jobId'])
            record.unlink(missing_ok=True)
            assert not list(out.iterdir()) and hashlib.sha256(src.read_bytes()).digest()==digest
            run(a,'get_mailbox_info',source=str(src))

def pst(root,exe,builder):
    from browse_worker_test import Worker
    def count(file):
        w=Worker(exe)
        try:
            w.call('hello')
            assert w.call('open',path=str(file))['status']=='ok'
            return sum(i['normal'] for i in w.call('folders',offset=0,count=64)['data']['folders'])
        finally:w.close()
    ost=root/'demo.ost'
    subprocess.run([builder,ost,'--archive','3'],check=True,stdout=-3)
    digest=hashlib.sha256(ost.read_bytes()).digest()
    with Client(exe) as a:
        dest=root/'whole.pst'
        for tool,name,kw,expected in [
            ('convert_ost_to_pst','whole',dict(source=str(ost)),3),
            ('convert_ost_to_pst','select',dict(source=str(ost),query='sample B'),1),
            ('split_pst','split',dict(source=str(dest),mode='month'),3),
            ('merge_pst','merge',dict(sources=[str(dest),str(root/'select.pst')]),4),
            ('repair_pst','repair',dict(source=str(dest)),3)]:
            r=run(a,tool,output=str(root/(name+'.pst')),requestId=name,**kw)
            assert sum(count(p) for p in r['outputs'])==expected,r
            assert r['saved']==expected,r
            if tool=='split_pst':
                work=Path(r['outputs'][1]+'.work')
                work.rename(root/'original-work')
                work.mkdir()
                interrupted=run(a,tool,'partial',output=str(root/'split.pst'),requestId='resume',
                                resume=True,**kw)
                assert interrupted['outputs']==r['outputs'][:1] and interrupted['saved']==1
                assert interrupted['completed']==1 and interrupted['remainingVolumes']==2
                assert interrupted['archiveError']=='archive_failed' and interrupted['coverage']=='partial'
                assert a.call('get_job_report',jobId=interrupted['jobId'])==interrupted
            print(tool,name,expected)
        assert run(a,'check_pst',source=str(dest))['clean']
        run(a,'repair_pst','failed',source=str(dest),output=str(dest),requestId='same')
        run(a,'convert_ost_to_pst','failed',source=str(ost),query='nothing',output=str(root/'empty.pst'),requestId='empty')
        assert not (root/'empty.pst').exists()
        uncached=root/'pending.ost'
        subprocess.run([builder,uncached,'--archive-search','3'],check=True,stdout=-3)
        confirmed=root/'confirmed.pst'
        scope=dict(source=str(uncached),query='AAAAAA',includeBody=True,output=str(confirmed))
        blocked=run(a,'convert_ost_to_pst','failed',requestId='pending',**scope)
        assert blocked['error']=='search.pending' and not confirmed.exists()
        subset=run(a,'convert_ost_to_pst','partial',requestId='confirmed',confirmedOnly=True,**scope)
        assert subset['saved']==count(confirmed)==2 and subset['uncertain']==1
        assert subset['coverage']=='partial' and subset['completed']==1
        assert hashlib.sha256(ost.read_bytes()).digest()==digest
        from pst_recovery_test import header
        import struct
        for case,expected in [('broken',3),('bad-item',2),('truncated',0),('unsupported',0)]:
            damaged=root/(case+'.pst')
            target=root/(case+'-repaired.pst')
            mode='--recovery-bad' if case=='bad-item' else '--recovery'
            layout=json.loads(subprocess.check_output([builder,damaged,mode,'3']))
            data=bytearray(damaged.read_bytes())
            if case=='truncated':
                del data[layout['nbt']+256:]
            elif case=='unsupported':
                data[0x201]=2
            else:
                struct.pack_into('<Q',data,0xe0,512)
            header(data)
            damaged.write_bytes(data)
            checked=run(a,'check_pst','failed',source=str(damaged))
            assert not target.exists()
            status={3:'succeeded',2:'partial',0:'failed'}[expected]
            report=run(a,'repair_pst',status,source=str(damaged),output=str(target),requestId=case)
            if case=='unsupported':
                assert checked['error']==report['error']=='unsupported'
            assert damaged.read_bytes()==data
            if expected:
                assert report['saved']==count(target)==expected
            else:
                assert not target.exists()
            print(case,status,expected)
        tools=a.rpc('tools/list')['tools']
        writes={'convert_ost_to_pst','split_pst','merge_pst','repair_pst','cancel_job',
                'export_messages','export_attachments','export_manifest'}
        reads={'find_mailboxes','get_mailbox_info','list_folders','search_messages','get_message',
               'search_attachments','get_results','find_duplicate_attachments','check_pst',
               'get_job_status','get_job_report'}
        assert len(tools)==19 and {t['name'] for t in tools}==writes|reads
        for t in tools:
            assert t['annotations']['readOnlyHint']==(t['name'] in reads)
            assert t['inputSchema']['additionalProperties'] is False
            assert set(t['inputSchema']['required'])<=set(t['inputSchema']['properties'])
            assert 'untrusted' in t['description']
            assert 'OpenMailStudio' in t['description']
        print('PST verification and 19 tools OK')

if __name__=='__main__':
    with tempfile.TemporaryDirectory(prefix='MCP 中文 ') as tmp:
        root=Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME']=str(root/'state')
        exe,builder=sys.argv[1:3]
        fixtures(root,builder)
        if exe=='-' and len(sys.argv)>3:
            subprocess.run([sys.argv[3],'--test-frozen-pages'],check=True)
            subprocess.run([sys.argv[3],'--test-result-limit',source(root,'A')],check=True)
            pending=root/'cancel-publish'
            pending.mkdir()
            for fault in ('--test-cancel-publish','--test-stale-publish'):
                subprocess.run([sys.argv[3],fault,str(pending)],check=True)
                assert not list(pending.iterdir())
            # Process exit bypasses all stack unwinding while the CSV is private.
            interrupted=root/'interrupted-publish'
            interrupted.mkdir()
            foreign=interrupted/'foreign.tmp'
            foreign.write_bytes(b'unrelated')
            assert subprocess.run([sys.argv[3],'--test-exit-publish',str(interrupted)],
                                  timeout=10).returncode==73
            assert list(interrupted.iterdir())==[foreign] and foreign.read_bytes()==b'unrelated'
            subprocess.run([sys.argv[3],'--test-target-publish',str(pending)],check=True)
            assert {p.name for p in pending.iterdir()}=={'OpenMailStudio.csv','OpenMailStudio (2).csv'}
            assert (pending/'OpenMailStudio.csv').read_bytes()==b'held'
            assert (pending/'OpenMailStudio (2).csv').read_text(encoding='utf-8-sig').startswith('mailbox,')
            assert subprocess.run([sys.argv[3],'--browse-worker'],input=b'',
                                  capture_output=True,timeout=10).returncode==5
            subprocess.run([sys.argv[3],'--test-export-references',source(root,'A'),
                            str(root/'internal-search')],check=True)
        if exe!='-':smoke(root,exe)
        if exe!='-':restored_source(root,exe)
        if exe!='-':queries(root,exe)
        if exe!='-':changed_source_exports(root,exe)
        if exe!='-':export(root,exe)
        if exe!='-':attachments(root,exe,builder)
        if exe!='-':pst(root,exe,builder)
        if exe!='-':message_parity(root,exe,builder)
        if exe!='-':cancel_exports(root,exe)
        if exe!='-':repair_interruption(root,exe,builder)
        if exe!='-':interrupted_search(root,exe)
