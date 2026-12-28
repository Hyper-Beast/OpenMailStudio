"""Opt-in. Use only generated --dense-mailbox 200000, --scale-mailbox 12320 and --center fixtures."""
from scale_worker_gate import limit_worker, Worker, Path, sys, ctypes, wintypes, json
from center_worker import center, ok
from time import perf_counter as now
import win32api, win32process, win32con

def run(exe,path,count,files,limit):
    w=Worker(exe,receive_timeout=240)
    job=limit_worker(w,limit)
    proc=win32api.OpenProcess(win32con.PROCESS_QUERY_INFORMATION|win32con.PROCESS_VM_READ,False,w.process.pid)
    try:
        ok(w,'hello')
        ok(w,'configure',decode_threads=4)
        start=now()
        ok(w,'open',path=str(path.resolve()))
        folder=next(f for f in ok(w,'folders',offset=0,count=64)['folders'] if f['normal'])
        row=ok(w,'page',nid=folder['nid'],associated=False,offset=0,count=1)['items'][0]
        ok(w,'item',nid=row['nid'])
        opened=now()-start
        stats=ok(w,'stats')
        assert not stats['center_scanned']
        r=center(w,'start')
        assert r['state']=='running'
        t=now()
        assert center(w,'cancel',job=r['job'])['state']=='canceled'
        canceled=now()-t
        start=now()
        r=center(w,'start')
        first=now()-start if r['found'] else None
        while r['state']=='running':
            r=center(w,'step',job=r['job'])
            if first is None and r['found']:first=now()-start
        duration=now()-start
        assert (r['scanned'],r['found'],r['state'])==(count,files,'complete'),(r['scanned'],r['found'],r['state'],r['bad'])
        assert ok(w,'stats')['attachment_payload_reads']==stats['attachment_payload_reads']
        start=now()
        q=center(w,'query',job=r['job'],filter={'name':'*'})
        query=now()-start
        assert q['matches']==files
        sort_ms=select_ms=page_ms=subject_ms=None
        if files:
            last=center(w,'page',job=r['job'],revision=q['revision'],offset=files-1)
            assert last['rows'][0]['key']==files
            start=now()
            sorted_page=center(w,'sort',job=r['job'],sort='name',descending=True)
            sort_ms=1000*(now()-start)
            start=now()
            chosen=center(w,'select',job=r['job'],revision=sorted_page['revision'],mode='all')
            select_ms=1000*(now()-start)
            assert chosen['selected']==chosen['allowed']==files
            start=now()
            end=center(w,'page',job=r['job'],revision=sorted_page['revision'],offset=files-1)
            page_ms=1000*(now()-start)
            assert end['rows'][0]['selected'] and end['selected']==files
            assert sorted_page['rows'][0]['name'].lower()>=end['rows'][0]['name'].lower()
            sample=q['rows'][0]
            assert sample['subject'] and sample['type']
            start=now()
            titled=center(w,'query',job=r['job'],filter={
                'subject':sample['subject'][:80],'custom':{'@example':[sample['type']]}})
            subject_ms=1000*(now()-start)
            assert titled['matches']>=titled['counts']['@example']>=1
            assert ok(w,'stats')['attachment_payload_reads']==stats['attachment_payload_reads']
        center(w,'release',job=r['job'])
        assert ok(w,'stats')['center_scanned']==0
        info=win32process.GetProcessMemoryInfo(proc)
        print(json.dumps(dict(count=count,files=files,limit=limit,open_s=opened,first_s=first,scan_s=duration,
            query_ms=query*1000,cancel_ms=canceled*1000,peak=info['PeakPagefileUsage'],scratch=r['scratch'],index=r['resident'],
            sort_ms=sort_ms,select_ms=select_ms,page_ms=page_ms,subject_ms=subject_ms)),flush=True)
    finally:
        proc.Close()
        w.close()
        ctypes.windll.kernel32.CloseHandle(job)

if __name__=='__main__':
    exe,root=sys.argv[1],Path(sys.argv[2])
    for name,n,a in [('small',2000,2000),('dense',200000,0),('large',12320,12320)]:
        for cap in (512,1536):run(exe,root/(name+'.pst'),n,a,cap)
