"""Run with PYTHONPATH=tests and psutil. No personal mailbox inputs."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from time import perf_counter,sleep
import threading
import psutil
from multi_workspace import Workspace


build,scale=map(lambda p:Path(p).resolve(),sys.argv[1:3])
driver=build/'tests/Release/workspace_driver.exe'
exe=build/'Release/openmailstudio-workspace.exe'
builder=build/'tests/Release/cli_fixture_builder.exe'


def execute(mib,paths,dense=False,rounds=20):
    w=Workspace(driver,exe,mib)
    host=psutil.Process(w.p.pid)
    peak={'host':0,'worker':0,'threads':0,'handles':0,'assigned':0,'scratch':0}
    done=threading.Event()
    def monitor():
        while not done.wait(.04):
            try:
                peak['host']=max(peak['host'],host.memory_info().private)
                for proc in host.children():
                    peak['worker']=max(peak['worker'],proc.memory_info().private)
                    peak['threads']=max(peak['threads'],proc.num_threads())
                    peak['handles']=max(peak['handles'],proc.num_handles())
            except psutil.Error:
                pass
    monitor_thread=threading.Thread(target=monitor)
    monitor_thread.start()
    def check(r):
        for k in ('assigned','scratch'):peak[k]=max(peak[k],r[k])
        assert r['assigned']<=mib<<20 and r['scratch']<=1<<30
        return r
    def opened():
        check(w.call('add',paths=list(map(str,paths))))
        r=w.drain()
        assert all(x['state']=='suspended' for x in r['sources']),r['sources']
        return [x['id'] for x in r['sources']]
    def query(ids):
        return check(w.call('query',kind='attachments' if dense else 'mail',scope=ids,
                            query='Recovery',filter={},sort='date',descending=True))
    def full(ids):
        start=perf_counter()
        r=query(ids)
        first=None
        while r['busy']:
            r=check(w.call('drain',ms=80))
            if first is None and r['rows']:first=perf_counter()-start
        assert not r['partial'] and r['assigned']==0 and not r['queued'],r['sources']
        elapsed=perf_counter()-start
        counts={i:0 for i in ids}
        hashes={i:hashlib.sha256() for i in ids}
        offset=0
        while offset<r['matches']:
            page=w.call('page',offset=offset)['rows']
            assert page
            for x in page:
                source=x.pop('source')
                x.pop('ref')
                counts[source]+=1
                hashes[source].update(json.dumps(x,sort_keys=True).encode())
            offset+=len(page)
        return first,elapsed,[(counts[i],hashes[i].hexdigest()) for i in ids]
    try:
        idle=host.memory_info().private
        start=perf_counter()
        ids=opened()
        open_s=perf_counter()-start
        baseline=[full([i])[2][0] for i in ids]
        first,elapsed,actual=full(ids)
        assert baseline==actual
        if not dense:assert sum(n for n,_ in actual)==sum(3 if p.suffix=='.ost' else 150 for p in paths)
        w.call('reset')
        handles=[];memory=[];cancels=[]
        for _ in range(rounds):
            ids=opened()
            query(ids)
            check(w.call('drain',ms=20))
            start=perf_counter()
            r=w.call('stop')
            cancels.append(round((perf_counter()-start)*1000,3))
            assert not r['busy'] and not r['assigned'] and not r['queued']
            for i in ids:r=w.call('close',source=i)
            assert not r['scratch'] and not r['sources'] and not host.children()
            handles.append(host.num_handles())
            memory.append(host.memory_info().private)
        print(json.dumps(dict(mib=mib,n=len(paths),large=dense,rounds=rounds,open_s=open_s,
                              first_s=first,full_s=elapsed,counts=[n for n,_ in actual],
                              idle=idle,peak=peak,closed_handles=handles,closed_bytes=memory,cancel_ms=cancels)),flush=True)
        if rounds:
            assert max(handles[3:])-min(handles[3:])<=3
            assert memory[-1]<=memory[3]+8*1024*1024
    finally:
        done.set()
        monitor_thread.join()
        w.close()


with tempfile.TemporaryDirectory() as tmp:
    files=[]
    for i in range(10):
        d=Path(tmp)/str(i)
        d.mkdir()
        p=d/('same.pst' if i%2==0 else 'same.ost')
        args=['--center','A' if i%4==0 else 'B'] if i%2==0 else ['--archive','3']
        subprocess.run([builder,p,*args],check=True,stdout=-1)
        files.append(p)
    for mib in (512,1536):
        for n in (1,2,10):execute(mib,files[:n])
    for mib in (512,1536):
        execute(mib,[scale/'large.pst',scale/'dense.pst',*files[:8]],True,0)
