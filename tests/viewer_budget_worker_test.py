"""Viewer content admission/release with synthetic data; no desktop is launched."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
from browse_worker_test import Worker

def run(args):
    with tempfile.TemporaryDirectory(prefix='viewer-budgets-') as folder:
        source=Path(folder)/'synthetic.ost'
        subprocess.run([args.fixture_builder,str(source),'--budgets'],check=True)
        worker=Worker(args.worker,receive_timeout=60)
        message=lambda i:((65537+i)<<5)|4
        try:
            worker.call('hello')
            assert worker.call('configure',decode_threads=4)['data']['decode_threads']==4
            assert worker.call('open',path=str(source))['status']=='ok'
            def begin(index):
                r=worker.call('render',nid=message(index));assert r['status']=='ok',r
                return r['data']
            def image(context,index):
                return worker.call('render_resource',token=context['token'],
                    url=f"https://mail.invalid/{context['token']}/image/{index}",offset=0,count=64)
            ctx=begin(64)
            assert image(ctx,0)['data']['code']=='preview.image_limit'
            worker.call('render_close',token=ctx['token'])
            ctx=begin(65)
            for n in range(4):
                r=image(ctx,n);assert r['status']=='ok' and r['data']['total']==13*1024*1024,r
                assert worker.call('stats')['data']['image_cache_bytes']<=32*1024*1024
            assert image(ctx,4)['data']['code']=='preview.image_budget'
            # Cache eviction/retry cannot double-charge a previously admitted URL.
            assert image(ctx,0)['status']=='ok'
            worker.call('render_close',token=ctx['token'])
            assert worker.call('stats')['data']['image_cache_bytes']==0
            assert image(ctx,0)['data']['code']=='preview.stale'
            ctx=begin(65);assert image(ctx,0)['status']=='ok'
            worker.call('render_close',token=ctx['token'])
            ctx=begin(66)
            assert ctx['bytes']>4*1024*1024
            r=worker.call('render_resource',token=ctx['token'],url=ctx['url'],offset=0,count=64)
            assert r['status']=='ok' and r['data']['total']==ctx['bytes']
            worker.call('render_close',token=ctx['token'])
            for n in (67,68):
                item=worker.call('item',nid=message(n))['data']
                assert item['attachments_state']=='ok' and len(item['attachments'])==(250 if n==67 else 1)
                attachment=item['attachments'][-1]
                def chunk(offset,n=n,attachment=attachment):
                    return worker.call('attachment_chunk',nid=message(n),attachment=attachment['nid'],offset=offset)
                r=chunk(0)
                if n==68:
                    assert r['data']['code']=='browse.attachment_limit',r
                    continue
                digest=hashlib.sha256()
                pos=0
                while True:
                    assert r['status']=='ok' and r['data']['total']==150*1024**2 and r['data']['offset']==pos, (
                        pos,r['status'],{k:v for k,v in r['data'].items() if k!='hex'})
                    b=bytes.fromhex(r['data']['hex'])
                    digest.update(b);pos+=len(b)
                    if not r['data']['more']: break
                    assert b
                    r=chunk(pos)
                assert pos==150*1024**2
                assert digest.hexdigest()=='97103d27597211fbe5bb0c98ae1c258590a17e8e94184039b44e917d7fe496da'
            # Reconfigure an open session at a command boundary without losing it.
            assert worker.call('configure',decode_threads=2)['data']['decode_threads']==2
            results=[]
            for threads in (2,4):
                assert worker.call('configure',decode_threads=threads)['status']=='ok'
                p=worker.call('search',nid=0,query='',criteria={'body':'budget-absent-token'},include_body=False)['data']
                while not p['finished']: p=worker.call('search_step',token=p['token'])['data']
                results.append((p['scanned'],p['matches'],p['incomplete']))
                assert 24*1024*1024<=worker.call('stats')['data']['parallel_peak_bytes']<=32*1024*1024
            assert results[0]==results[1]
        finally: worker.close()

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--worker',required=True)
    parser.add_argument('--fixture-builder',required=True);run(parser.parse_args())
