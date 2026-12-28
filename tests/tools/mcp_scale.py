"""Concurrent synthetic stdio processes. Run with tests and psutil on PYTHONPATH."""
from mcp_test import Client,source,fixtures,hold_queue,run
from contextlib import ExitStack
import psutil,sys,os,tempfile,time,threading,json,shutil,subprocess
from pathlib import Path

def discovery_limit(client,root,source_path):
    # Discovery only inspects metadata. The placeholders are never opened.
    many=root/'oversized-listing'
    many.mkdir()
    for i in range(10001):
        (many/f'{i}.pst').touch()
    known=run(client,'find_mailboxes',path=source_path)['rows'][0]['source']
    failed=run(client,'find_mailboxes','failed',path=str(many))
    assert failed['error']=='result_limit'
    run(client,'get_mailbox_info',source=known)
    assert run(client,'find_mailboxes',path=source_path)['total']==1
    assert run(client,'search_messages',sources=[source_path],view='count')['total']==150
    return failed['processed']

def cancel_burst(client,root,attachment):
    args=dict(attachments=[attachment],directory=str(root/'burst'),waitMs=0)
    with hold_queue():
        first=client.call('find_mailboxes',path=str(root))
        jobs=[client.call('export_attachments',requestId=f'stop-{n}',**args) for n in range(31)]
        last_rpc=client.i
        for job in reversed(jobs):
            client.call('cancel_job',jobId=job['jobId'])
        retry=client.call('export_attachments',requestId='retry',**args)
        client.rpc('notifications/cancelled',dict(requestId=last_rpc),notify=True)
        for job in jobs:
            report=client.call('get_job_report',jobId=job['jobId'],waitMs=2000)
            assert report['status']=='cancelled' and report['processed']==0,report
        assert client.call('get_job_status',jobId=first['jobId'])['status']=='queued'
        assert client.call('get_job_status',jobId=retry['jobId'])['status']=='queued'
        assert not (root/'burst').exists()
    assert client.wait(**first)['status']=='succeeded'
    result=client.wait(**retry)
    assert result['status']=='succeeded' and result['saved']==1
    assert len(list((root/'burst').iterdir()))==1
    return len(jobs)

def large_groups(client,root,builder):
    # Ten content groups with 1,400 members each exceed the stdio response limit.
    box=root/'first.pst'
    subprocess.run([builder,box,'--center','2000'],check=True,stdout=subprocess.DEVNULL)
    paths=[str(box)]+[str(shutil.copyfile(box,root/f'copy-{n}.pst')) for n in range(6)]
    page=run(client,'search_attachments',sources=paths,pageSize=100)
    query=page['resultId']
    expected=set()
    while True:
        expected.update(row['attachment'] for row in page['rows'])
        if 'nextCursor' not in page:break
        page=run(client,'get_results',resultId=query,cursor=page['nextCursor'],pageSize=100)
    assert len(expected)==14000
    first=page=run(client,'find_duplicate_attachments',resultId=query)
    assert first['examined']==14000 and first['duplicates']==13990 and first['groupCount']==10
    groups=[[] for _ in range(10)]
    offset=pages=0
    while True:
        assert page['status']=='succeeded' and page['groups'] and page['examined']==14000
        for index,part in enumerate(page['groups'],page['firstGroupIndex']):
            groups[index].extend(part)
            offset+=len(part)
        pages+=1
        if 'nextGroupMemberOffset' not in page:break
        assert page['nextGroupMemberOffset']==offset<=14000
        page=client.call('get_job_report',jobId=first['jobId'],groupMemberOffset=offset)
    assert pages>1 and offset==14000 and all(len(group)==1400 for group in groups)
    assert {ref for group in groups for ref in group}==expected
    assert client.call('get_job_report',jobId=first['jobId'])==first
    return pages

build=Path(sys.argv[1]).resolve()
exe=build/'Release/openmailstudio-workspace.exe'
with tempfile.TemporaryDirectory() as tmp,ExitStack() as stack:
    root=Path(tmp)
    os.environ['OPENMAILSTUDIO_MCP_TEST_HOME']=str(root/'state')
    fixtures(root,build/'tests/Release/cli_fixture_builder.exe')
    clients=[stack.enter_context(Client(exe,label=label)) for label in ['Codex','Claude','DeepSeek','Codex']]
    procs=[psutil.Process(c.p.pid) for c in clients]
    peak=dict(host=0,readers=0,worker=0,handles=0,threads=0,conversion=0)
    stop=threading.Event()
    def sample():
        while not stop.wait(.01):
            children=[]
            for p in procs:
                try:children.extend(p.children())
                except psutil.Error:pass
            living=0
            for p in children:
                try:
                    role='conversion' if '--events-json' in p.cmdline() else 'worker'
                    peak[role]=max(peak[role],p.memory_info().private)
                    living+=p.is_running()
                except psutil.Error:pass
            peak['readers']=max(peak['readers'],living)
            for field,fn in [('host',lambda p:p.memory_info().private),('threads',lambda p:p.num_threads()),('handles',lambda p:p.num_handles())]:
                peak[field]=max(peak[field],sum(fn(p) for p in procs))
    t=threading.Thread(target=sample);t.start()
    try:
        paths=[source(root,c) for c in ['A','B']]
        start=time.perf_counter()
        jobs=[c.call('search_attachments',sources=paths) for c in clients]
        for i,c in enumerate(clients):
            d=c.wait(**jobs[i])
            assert d.get('total')==300,str(d)[:250]
            if not i:
                peak['first_s']=round(time.perf_counter()-start,3)
                attachment=d['rows'][0]['attachment']
        peak['wall_s']=round(time.perf_counter()-start,3)
        j=clients[0].call('export_messages',resultId=clients[0].wait(**clients[0].call('search_messages',sources=paths))['resultId'],directory=str(root/'out'),requestId='cancel',format='eml',waitMs=0)
        while True:
            s=clients[0].call('get_job_status',jobId=j['jobId'])
            if s['processed']>=2:break
            assert s['status'] in ('queued','running')
        start=time.perf_counter()
        clients[0].call('cancel_job',jobId=j['jobId'])
        done=clients[0].wait(**j)
        peak['cancel_ms']=round(1000*(time.perf_counter()-start),3)
        assert done['status']=='cancelled' and done['saved']+done['remaining']==300,done
        assert len(list((root/'out').glob('*.eml')))==done['saved'] and not list((root/'out').glob('*.tmp'))
        peak['kept']=done['saved']
        subprocess.run([build/'tests/Release/cli_fixture_builder.exe',root/'test.ost','--archive','3'],stdout=-3,check=True)
        result=clients[1].wait(**clients[1].call('convert_ost_to_pst',source=str(root/'test.ost'),output=str(root/'copy.pst'),requestId='whole'))
        assert result['status']=='succeeded',result
        peak['queued_cancelled']=cancel_burst(clients[0],root,attachment)
        peak['duplicate_pages']=large_groups(clients[2],root,build/'tests/Release/cli_fixture_builder.exe')
        peak['discovery_rollback']=discovery_limit(clients[3],root,paths[0])
        assert all(not p.children() for p in procs)
        print(json.dumps(peak))
        assert peak['readers']==1
    finally:stop.set();t.join()
