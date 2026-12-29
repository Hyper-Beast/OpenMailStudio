"""Generate a disposable synthetic PST-profile store and verify every expected NID."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from browse_worker_test import Worker


def check(count, build):
    with tempfile.TemporaryDirectory(prefix="mail-scale-", dir=build) as folder:
        path = Path(folder) / "synthetic.pst"
        subprocess.run([build / "tests/Release/browse_fixture_builder.exe", path, "--scale", str(count)], check=True)
        w = Worker(str(build / "Release/openmailstudio-cli.exe"), receive_timeout=120)
        try:
            w.call("hello")
            start = time.perf_counter()
            opened = w.call("open", path=str(path))
            assert opened["status"] == "ok", opened["data"]
            print(json.dumps(dict(count=count, file_bytes=path.stat().st_size, open_s=round(time.perf_counter()-start, 3))), flush=True)
            for field, word, step in [("subject","SubjectProbe",211), ("from","SenderProbe",223),
                                      ("to","RecipientProbe",307), ("bcc","RecipientProbe",0),
                                      ("body","BodyProbe",239)]:
                start = time.perf_counter()
                p = w.call("search", query="", criteria={field:word}, include_body=False, nid=0)["data"]
                while not p["finished"]:
                    p = w.call("search_step", token=p["token"])["data"]
                elapsed = round(time.perf_counter()-start,3)
                ids = [r["nid"] for off in range(0,p["matches"],64)
                       for r in w.call("search_page",token=p["token"],offset=off,count=64)["data"]["items"]]
                wanted = [((65537+i)<<5)|4 for i in range(0,count,step)] if step else []
                assert ids==wanted and p["scanned"]==count and not p["incomplete"], (field,len(ids),len(wanted),p)
                print(json.dumps(dict(count=count,field=field,matches=len(ids),elapsed_s=elapsed)),flush=True)
            assert w.call("stats")["data"]["attachment_payload_reads"]==0
        finally:
            w.close()


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("counts",nargs="*",type=int,default=[50000,100000])
    parser.add_argument("--build",type=Path,default=ROOT/"build/OpenMailStudio")
    args=parser.parse_args()
    for count in args.counts:
        check(count,args.build.resolve())
