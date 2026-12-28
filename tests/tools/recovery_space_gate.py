"""Exercise a real insufficient target volume without filling it. Synthetic fixture only."""
import argparse
import shutil
import sys
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker

def run(worker,source,output,reference):
    dest=output.resolve()
    dest.parent.mkdir(parents=True,exist_ok=False)
    size=reference.stat().st_size
    free=shutil.disk_usage(dest.parent).free
    assert size < free < 2*size,(size,free)
    w=Worker(str(worker.resolve()),receive_timeout=480)
    try:
        assert w.call('hello')['status']=='ok'
        r=w.call('open',path=str(source.resolve()),recover=True)
        assert r['status']=='ok' and r['data']['recovery']['confirmed']>0,r
        low=w.call('export_prepare',format='pst',nid=0,path=str(dest))
        assert low['status']=='error' and low['data']['code']=='recovery.low_space',low
        data=low['data']
        assert size<data['available']<data['estimated'] and not list(dest.parent.iterdir()),data
        print('verified: actual prior output bytes',size,'available',data['available'],'recommended',data['estimated'],'no temporary or output files')
    finally:w.close()

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('worker','synthetic_source','new_destination','known_rebuilt_file'):p.add_argument(k,type=Path)
    a=p.parse_args();run(a.worker,a.synthetic_source,a.new_destination,a.known_rebuilt_file)
