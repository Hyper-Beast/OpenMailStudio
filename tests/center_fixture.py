"""Independent expectations for synthetic attachment center cases."""
import sys, tempfile, subprocess, time
from pathlib import Path
from browse_worker_test import Worker


def ok(w, op, **kwargs):
    reply = w.call(op, **kwargs)
    assert reply["status"] == "ok", reply
    return reply["data"]

# message count, attachments by message, ordinary eligible count
def manifest(case):
    if case == 'late':
        return [0] * 20 + [1], 1
    if case == 'many':
        return [21], 21
    if case == 'special':
        return [1]*6, 5
    n = int(case)
    return [1]*n, n

def make(root, builder, case):
    path = root / (case+'.pst')
    subprocess.run([builder,path,'--center',case],check=True,stdout=subprocess.DEVNULL)
    return path

def baseline(root, builder, exe):
    for case in ['19','20','21','many','late','special','150']:
        path = make(root,builder,case)
        expected, _ = manifest(case)
        w = Worker(exe)
        try:
            ok(w,'hello')
            start = time.perf_counter()
            ok(w,'open',path=str(path))
            found = []
            for f in ok(w,'folders',offset=0,count=64)['folders']:
                for off in range(0,f['normal'],64):
                    rows=ok(w,'page',nid=f['nid'],offset=off,count=64,associated=False)['items']
                    for row in rows:
                        parts=ok(w,'item',nid=row['nid'])['attachments']
                        if not found:
                            print(case,'open+first ms',round(1000*(time.perf_counter()-start),2))
                        found.append(len(parts))
            assert found == expected, (case,found)
        finally:
            w.close()

if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        baseline(Path(tmp), *sys.argv[1:])
