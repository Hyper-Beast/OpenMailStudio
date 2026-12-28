"""Optional real Codex Windows app-server test. Explicit absolute trusted CLI only."""
import json, os, subprocess, sys, tempfile, shutil, time, threading
from pathlib import Path

def exercise(root,cli,server,builder=None):
    os.environ.update(CODEX_HOME=str(root),OPENMAILSTUDIO_MCP_TEST_HOME=str(root/'state'))
    app=root/'本地 程序.exe'
    shutil.copyfile(server,app)
    if builder:
        subprocess.run([builder,root/'probe.pst','--center','A'],check=True,stdout=-3)
    subprocess.run([cli,'mcp','add','openmailstudio','--',app,'--mcp'],check=True,cwd=root)
    p=subprocess.Popen([cli,'app-server','--stdio'],stdin=-1,stdout=-1,stderr=-3,cwd=root)
    timer=threading.Timer(90,p.kill)
    timer.start()
    seq=0
    def rpc(method,params,notify=False):
        nonlocal seq
        seq+=1
        r=dict(method=method,params=params)
        if not notify:r['id']=seq
        p.stdin.write(json.dumps(r).encode()+b'\n')
        p.stdin.flush()
        if notify:return
        while True:
            line=p.stdout.readline()
            assert line,method
            res=json.loads(line)
            if res.get('id')==seq and 'method' not in res:
                assert 'result' in res,(method,str(res.get('error'))[:350])
                return res['result']
    try:
        rpc('initialize',dict(clientInfo=dict(name='mcp_local_qa',version='1'),capabilities=dict(experimentalApi=True)))
        rpc('initialized',{},True)
        tid=rpc('thread/start',dict(cwd=str(root),ephemeral=True))['thread']['id']
        state=rpc('mcpServerStatus/list',dict(threadId=tid,serverName='openmailstudio'))
        print('server tools',[(x['name'],len(x['tools'])) for x in state['data']])
        tools=next(x['tools'] for x in state['data'] if x['name']=='openmailstudio')
        assert len(tools)==19 and all('OpenMailStudio' in t['description'] for t in tools.values())
        print('OpenMailStudio visible in 19 Codex tool descriptions')
        def call(tool,**args):
            r=rpc('mcpServer/tool/call',dict(threadId=tid,server='openmailstudio',tool=tool,arguments=args))
            assert not r.get('isError'),r
            return json.loads(r['content'][0]['text'])
        def job(tool,**args):
            j=call(tool,**args)
            if j['status']=='succeeded':return j
            for i in range(500):
                r=call('get_job_report',jobId=j['jobId'])
                if r['status']=='succeeded':return r
                time.sleep(.02)
            raise ValueError(r['status'])
        data=job('find_mailboxes',path=str(root))
        print('discovery',data['total'])
        if builder:
            source=data['rows'][0]['source']
            mail=job('search_messages',sources=[source])
            row=mail['rows'][0]
            assert mail['total']==150
            assert job('get_message',message=row['message'],fields=['body'])['body']
            saved=job('export_messages',messages=[row['message']],directory=str(root/'out'),
                      format='eml',requestId='1')
            assert saved['saved']==1 and Path(saved['outputs'][0]).is_file()
            assert call('cancel_job',jobId=saved['jobId'])['status']=='succeeded'
            # Start without waiting. A short search can finish before the cancel request.
            dest=root/'interrupted'
            j=call('export_messages',resultId=mail['resultId'],directory=str(dest),
                   format='eml',requestId='2',waitMs=0)
            call('cancel_job',jobId=j['jobId'])
            for _ in range(20):
                result=call('get_job_report',jobId=j['jobId'],waitMs=500)
                if result['status']=='cancelled':break
                assert result['status'] in ('queued','running','cancelling'),result
            assert result['status']=='cancelled',result
            assert result.get('saved',0)==len(list(dest.glob('*.eml')))
            print('cancel',result['status'],'late cancel preserved success')
    finally:
        p.stdin.close()
        try:p.wait(timeout=10)
        except subprocess.TimeoutExpired:p.kill();p.wait()
        timer.cancel()
        subprocess.run([cli,'mcp','remove','openmailstudio'],check=True,cwd=root)

if __name__=='__main__':
    with tempfile.TemporaryDirectory(prefix='MCP Codex 测试 ',dir=Path('build').resolve(),ignore_cleanup_errors=True) as d:
        exercise(Path(d),*map(lambda v:Path(v).resolve(),sys.argv[1:]))
