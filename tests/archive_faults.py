"""Archive-specific failures with real child processes and no product fault flags."""
from pathlib import Path
from datetime import datetime
import tempfile, subprocess, sys, json, time, os
from mcp_test import Client, run

exe,driver,builder=sys.argv[1:]
def call(q,rc=0,binary=exe,inject=None,volume=1):
    args=[binary,'--archive-worker']
    with subprocess.Popen(args,stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL) as proc:
        proc.stdin.write((json.dumps(q)+'\n').encode())
        proc.stdin.flush()
        receipts=[]
        for line in proc.stdout:
            event=json.loads(line)
            if 'receipt' in event:
                assert event['event']=='progress' and event['digest']==q['digest']
                receipts.append(event['receipt'])
                assert event['completed']==len(receipts)
                assert sum(s['written'] for s in event['outcomes'])==sum(v['written'] for v in receipts)
            if inject and 'receipt' not in event and event.get('phase')=='volume' and event['value']==str(volume):
                inject(proc)
        assert proc.wait(30)==event['exit']==rc,(event,rc)
        assert receipts==event.get('results',[]),(len(receipts),event.get('completed'))
        return event

with tempfile.TemporaryDirectory() as tmp:
    base=Path(tmp)
    src=base/'input.pst'
    subprocess.run([builder,src,'--archive','3'],check=True,stdout=subprocess.DEVNULL)
    original=src.read_bytes()
    # Months always give three volumes, even east of UTC where A and B share a year.
    month=datetime.fromisoformat('2023-12-31T23:59:59+00:00').astimezone().strftime('%Y-%m')
    def plan(name):
        q=dict(options={'mode':'month'},paths=[str(src)],output=str(base/(name+'.pst')),action='preview')
        preview=call(q)
        q.update(action='execute',digest=preview['digest'],destinationId=preview['destinationId'])
        return q
    def stop(proc):
        proc.stdin.write(b'!')
        proc.stdin.flush()
    baseline=plan('normal')
    assert call(baseline)['completed']==3
    for name in ('occupied','canceled','last'):
        q=plan(name)
        first=base/(name+'-'+month+'.pst')
        second=base/(name+'-2024-02.pst')
        if name=='last':
            last=base/(name+'-undated.pst')
            r=call(q,1,inject=lambda _, path=last:path.write_bytes(b'foreign'),volume=2)
            assert r['completed']==2 and last.read_bytes()==b'foreign',r
            last.unlink()
            second_stamp=second.stat().st_mtime_ns
        elif name=='occupied':
            r=call(q,1,inject=lambda _, path=second:path.write_bytes(b'foreign'))
            assert r['completed']==1 and second.read_bytes()==b'foreign',r
            second.unlink()
        else:
            r=call(q,4,inject=stop)
            assert not second.exists()
        if Path(str(first)+'.work').exists():
            q.update(resume=True)
        assert r['outcomes'][0]['remaining']==3-r['completed']
        assert r['activeNow']==0
        stamp=first.stat().st_mtime_ns if first.exists() else None
        assert call(q)['completed']==3
        if stamp:
            assert first.stat().st_mtime_ns==stamp
        if name=='last':
            assert second.stat().st_mtime_ns==second_stamp
        for i in (month,'2024-02','undated'):
            def output(prefix, suffix=i):
                return base/(prefix+'-'+str(suffix)+'.pst')
            assert output('normal').read_bytes()==output(name).read_bytes()
            assert Path(str(output('normal'))+'.items.jsonl').read_bytes()==Path(str(output(name))+'.items.jsonl').read_bytes()
        assert src.read_bytes()==original
        print(name,'resumed all volumes, mappings and PST bytes identical')
    q=plan('changed')
    restored=bytearray(original)
    restored[-1]^=1
    src.write_bytes(restored)
    call(q,1)
    assert not (base/('changed-'+month+'.pst')).exists()
    src.write_bytes(original)
    large=base/'many.pst'
    subprocess.run([builder,large,'--recovery','500'],check=True,stdout=subprocess.DEVNULL)
    measure=dict(options={'mode':'size','bytes':100000000},paths=[str(large)],
                 output=str(base/'measure.pst'),action='preview')
    with subprocess.Popen([exe,'--archive-worker'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                          stderr=subprocess.DEVNULL) as proc:
        proc.stdin.write((json.dumps(measure)+'\n').encode())
        proc.stdin.flush()
        deadline=time.monotonic()+30
        while not list(base.glob('.size-*/measure.pst.work/journal.bin')):
            assert time.monotonic()<deadline and proc.poll() is None
            time.sleep(.003)
        try:
            assert call(dict(baseline,action='preview'),1)['error']=='volume.busy'
        finally:
            stop(proc)
        output=proc.communicate(timeout=30)[0]
        assert proc.returncode==4 and json.loads(output.splitlines()[-1])['activeNow']==0
    assert not list(base.glob('.size-*')) and not (base/'measure.pst').exists()
    assert call(dict(baseline,action='preview'),1)['error']=='collision'

    # The driver exits without a terminal result, after one verified volume.
    # Resume with the identical executable so staging identity checks still apply.
    os.environ['OPENMAILSTUDIO_MCP_TEST_HOME']=str(base/'state')
    args=dict(source=str(src),mode='month',output=str(base/'lost.pst'))
    os.environ['OPENMAILSTUDIO_TEST_INTERRUPT_WORKER']='preview'
    with Client(driver) as client:
        preview=run(client,'split_pst','failed',requestId='preview',**args)
        assert preview['error']=='worker_failed' and not list(base.glob('lost-*')),preview
    # Exiting during execution before the first receipt cannot prove that
    # the destination was untouched. Do not diagnose a corrupt report.
    os.environ['OPENMAILSTUDIO_TEST_INTERRUPT_WORKER']='first'
    with Client(driver) as client:
        early=run(client,'split_pst','failed',requestId='early',**args)
        assert early['error']=='reconcile_output' and not early['retryable'],early
        assert not early.get('outputs') and src.read_bytes()==original
        assert client.call('split_pst',requestId='early',**args)==early
    os.environ['OPENMAILSTUDIO_TEST_INTERRUPT_WORKER']='second'
    with Client(driver) as client:
        partial=run(client,'split_pst','partial',requestId='lost',**args)
        assert partial['archiveError']=='worker_failed' and partial['coverage']=='partial'
        assert partial['completed']==partial['saved']==1 and partial['remainingVolumes']==2
        assert partial['outcomes'][0]['remaining']==2
        assert client.call('get_job_report',jobId=partial['jobId'])==partial
        assert client.call('split_pst',requestId='lost',**args)==partial
        assert list(map(Path,partial['outputs']))==list(base.glob('lost-*.pst'))
        saved=Path(partial['outputs'][0])
        stamp=saved.stat().st_mtime_ns
    del os.environ['OPENMAILSTUDIO_TEST_INTERRUPT_WORKER']
    with Client(driver) as client:
        recovered=run(client,'split_pst',resume=True,requestId='resume',**args)
        assert recovered['saved']==recovered['completed']==3 and recovered['coverage']=='complete'
        assert saved.stat().st_mtime_ns==stamp and src.read_bytes()==original
        for path in map(Path,recovered['outputs']):
            assert path.read_bytes()==path.with_name(path.name.replace('lost-', 'normal-')).read_bytes()
