"""Same-binary resume and cross-engine refusal on a frozen synthetic OST (no Store transaction)."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import threading
from workspace_process_sample import run as sample


def main(out,source,cli,*engines):
    out.mkdir()
    digest=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    original=digest(source)
    def inventory(path):
        return {p.relative_to(path).as_posix():digest(p) for p in path.rglob("*") if p.is_file()}
    for i,engine in enumerate(engines):
        for attempt in range(3):
            stem=f"{i}-{attempt}"
            dest=out/(stem+".pst")
            work=Path(str(dest)+".work")
            def launch(exe,resume,stop,label,dest=dest,stem=stem):
                args=[exe,"--events-json",*(["--resume"] if resume else []),source,dest]
                with (out/(stem+label+".err")).open("wb") as err:
                    p=subprocess.Popen(args,stdout=subprocess.PIPE,stderr=err)
                    t=threading.Thread(target=sample,args=(p.pid,out/(stem+label+".samples")),daemon=True)
                    if label!="-mismatch":t.start()
                    events=[]
                    for line in p.stdout:
                        e=json.loads(line);events.append(e)
                        if stop and e.get("phase")=="items" and e.get("terminal",0)>20:
                            p.kill();stop=False
                    code=p.wait(timeout=60)
                    if t.is_alive():t.join(10);assert not t.is_alive()
                    (out/(stem+label+".json")).write_text(json.dumps(events))
                    return code,events
            code,_=launch(engine,False,True,"-stop")
            assert code and work.is_dir() and not dest.exists()
            before=inventory(work)
            code,events=launch(engines[1-i],True,False,"-mismatch")
            assert code and not dest.exists() and before==inventory(work),(code,events[-1:])
            code,events=launch(engine,True,False,"-resume")
            r=json.loads(Path(str(dest)+".report.json").read_bytes())
            assert code==0 and r["status"]=="complete" and r["terminal"]==800 and r["performance"]["resumed"]
            assert r["committed"]==r["output_verified"] and r["internal_verification"]=="passed"
            subprocess.run([cli,"--verify",dest],check=True,stdout=subprocess.DEVNULL)
            print(stem, "resumed", r["terminal"],"items,",r["committed"]["attachments"],"attachments")
    assert original==digest(source)


if __name__=="__main__": main(*(Path(arg).resolve() for arg in sys.argv[1:]))
