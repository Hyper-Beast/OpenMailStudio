"""Opt-in real mailbox gate; invoke on generated fixtures, never on private data."""
import argparse
import ctypes
import hashlib
from ctypes import wintypes
import json
from email import policy
from email.parser import BytesParser
from pathlib import Path
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker


def limit_worker(w, mib):
    # Apply the same Windows per-process commit limit as the GUI. The worker is
    # waiting for hello at this point. Keep the job handle alive until it exits.
    from ctypes import c_size_t as size, c_longlong as i64, c_ulonglong as u64
    class Basic(ctypes.Structure):
        _fields_ = [('process_time',i64),('job_time',i64),('flags',wintypes.DWORD),
                    ('minimum',size),('maximum',size),('active',wintypes.DWORD),
                    ('affinity',size),('priority',wintypes.DWORD),('scheduling',wintypes.DWORD)]
    class Extended(ctypes.Structure):
        _fields_ = [('basic',Basic),('io',u64*6),('process_limit',size),('job_limit',size),
                    ('peak_process',size),('peak_job',size)]
    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.CreateJobObjectW.restype = wintypes.HANDLE
    job = wintypes.HANDLE(k.CreateJobObjectW(None,None))
    if not job: raise ctypes.WinError(ctypes.get_last_error())
    limits = Extended()
    limits.basic.flags = 0x100 | 0x2000  # PROCESS_MEMORY | KILL_ON_JOB_CLOSE
    limits.process_limit = mib << 20
    if not k.SetInformationJobObject(job,9,ctypes.byref(limits),ctypes.sizeof(limits)) or not k.AssignProcessToJobObject(job,wintypes.HANDLE(int(w.process._handle))):
        error = ctypes.get_last_error()
        k.CloseHandle(job)
        raise ctypes.WinError(error)
    return job


def run(args):
    w = Worker(str(args.worker), receive_timeout=120)
    process_job = None
    def call(op, **kwargs):
        reply = w.call(op, **kwargs)
        assert reply['status'] == 'ok', reply
        return reply['data']
    def long(op, **kwargs):
        start = last = time.monotonic()
        longest = 0
        phase = None
        quarter = -1
        request = w.send(op, progress=True, **kwargs)
        while True:
            r = w.receive(allow_progress=True)
            now = time.monotonic()
            longest = max(longest, now - last)
            last = now
            assert r['id'] == request, r
            if r['done']:
                assert r['status'] == 'ok', r
                print(op, 'seconds', round(now-start, 1), 'longest gap', round(longest, 1), r['data'], flush=True)
                if op == 'open':
                    w.generation, w.snapshot = r['generation'], r['snapshot']
                return r['data']
            status = r['data']['phase']
            if status != phase:
                print(op, status, flush=True)
                phase = status
            if status == 'messages' and r['data'].get('total'):
                done, count = r['data']['completed'], r['data']['total']
                if 4 * done // count > quarter:
                    quarter = 4 * done // count
                    print(op, f'{done}/{count}', flush=True)
    try:
        if args.job_mib: process_job = limit_worker(w,args.job_mib)
        call('hello')
        opened = long('open', path=str(args.source.resolve()), **({'recover':True} if args.output else {}))
        if args.source_sha256:
            assert w.snapshot == args.source_sha256.lower(), 'wrong source fixture'
        if args.output:
            assert opened['recovery'] == dict(confirmed=args.count, ambiguous=0, unreadable=0,
                    ambiguous_pages=0, missing_pages=0, bad_blocks=0), opened
        def browse():
            folders = []
            while True:
                r = call('folders', offset=len(folders), count=64)
                folders += r['folders']
                if len(folders) == r['total']: break
            assert sum(f['normal'] for f in folders) == args.count
            f = next(f for f in folders if f['name'] == 'Scale archive 1')
            data = call('page', nid=f['nid'], offset=f['normal']-1, count=1, associated=False)
            row = data['items'][0]
            assert call('item', nid=row['nid'])['subject'] == row['subject']
            return row['nid'], f
        item, folder = browse()
        if args.output:
            prepared = long('export_prepare', nid=0, format='pst', path=str(args.output.resolve()))
            assert not args.output.exists()
            call('export_commit', token=prepared['token'])
            assert prepared['bytes'] == args.output.stat().st_size
            long('open', path=str(args.output.resolve()))
            browse()
        else:
            r = call('search', nid=0, query='Scale message', include_body=False)
            while not r['finished']: r = call('search_step', token=r['token'])
            assert r['matches'] == r['scanned'] == args.count and not r['incomplete'], r
            if args.eml:
                p = call('export_prepare', nid=item, format='eml', path=str(args.eml.resolve()))
                call('export_commit', token=p['token'])
                assert p['bytes'] == args.eml.stat().st_size and p['bytes'] > 4 << 20
            if args.folder_emls:
                # Exercise the native part of the folder workflow: same 64-row pages
                # and one prepare/commit transaction per mail as FolderExport.
                args.folder_emls.mkdir()
                saved = volume = 0
                for offset in range(0, folder['normal'], 64):
                    rows = call('page', nid=folder['nid'], offset=offset, count=64, associated=False)['items']
                    for row in rows:
                        path = args.folder_emls.resolve() / (str(row['nid']) + '.eml')
                        job = call('export_prepare', nid=row['nid'], path=str(path), format='eml')
                        call('export_commit', token=job['token'])
                        assert path.stat().st_size == job['bytes']
                        volume += job['bytes']
                        saved += 1
                        if saved in {1, folder['normal']}:
                            mail = BytesParser(policy=policy.default).parsebytes(path.read_bytes())
                            assert str(mail['Subject']) == row['subject']
                            att, = mail.iter_attachments()
                            assert len(att.get_payload(decode=True)) == 4 << 20
                assert saved == folder['normal']
                print('folder export',saved,'messages',volume,'bytes',flush=True)
        if args.source_sha256:
            with args.source.open('rb') as source:
                actual = hashlib.file_digest(source, 'sha256').hexdigest()
            assert actual == args.source_sha256.lower(), 'source changed'
            print('unchanged source SHA-256', actual, flush=True)
        # PROCESS_MEMORY_COUNTERS, including peak working set and peak commit.
        class Counters(ctypes.Structure):
            _fields_ = [('cb', wintypes.DWORD), ('faults', wintypes.DWORD)] + [
                (key, ctypes.c_size_t) for key in ('peak_ws','ws','a','b','c','d','commit','peak_commit')]
        counters = Counters()
        counters.cb = ctypes.sizeof(counters)
        assert ctypes.windll.psapi.GetProcessMemoryInfo(wintypes.HANDLE(int(w.process._handle)),
                    ctypes.byref(counters), counters.cb)
        print(json.dumps(dict(passed=True, messages=args.count, job_mib=args.job_mib, peak_commit=counters.peak_commit,
                              peak_working_set=counters.peak_ws)), flush=True)
    finally:
        if sys.exc_info()[0]:
            w.process.kill()
            w.process.wait()
        else: w.close()
        if process_job: ctypes.windll.kernel32.CloseHandle(process_job)

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('worker', type=Path)
    p.add_argument('source', type=Path)
    p.add_argument('count', type=int)
    p.add_argument('--output', type=Path)
    p.add_argument('--eml', type=Path)
    p.add_argument('--folder-emls', type=Path)
    p.add_argument('--job-mib', type=int, choices=(512,768,1024,1536))
    p.add_argument('--source-sha256', help='verify the snapshot and rehash the source after the gate')
    run(p.parse_args())
