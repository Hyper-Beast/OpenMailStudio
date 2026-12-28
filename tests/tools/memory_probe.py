"""Private commit at operation boundaries, not peak working set or decoded GPU memory."""
import base64
import ctypes as c
from ctypes import wintypes as w
import json
from pathlib import Path
import random
import struct
import sys
import zlib
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker
from workspace_process_sample import memory, Memory, open_proc, close, handle_count


def png():
    width,height=1024,768
    def chunk(kind,data):
        return struct.pack(">I",len(data))+kind+data+struct.pack(">I",zlib.crc32(kind+data))
    rng=random.Random(123)
    raster=b"".join(b"\0"+rng.randbytes(3*width) for _ in range(height))
    return (b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",width,height,8,2,0,0,0))+
            chunk(b"IDAT",zlib.compress(raster))+chunk(b"IEND",b""))


def measure(exe,out):
    out.mkdir()
    image=png()
    rows=[]
    for run in range(3):
        for attached in (False,True):
            text=b"<p>"+b"A"*8192+b"</p>"+(b'<img src="cid:one">' if attached else b'')
            raw=b"Subject: control\r\nContent-Type: multipart/related; boundary=M\r\n\r\n--M\r\nContent-Type: text/html; charset=utf-8\r\n\r\n"+text
            if attached:raw+=b"\r\n--M\r\nContent-Type: image/png\r\nContent-ID: <one>\r\nContent-Transfer-Encoding: base64\r\n\r\n"+base64.encodebytes(image).replace(b"\n",b"\r\n")
            path=out/("image.eml" if attached else "text.eml");path.write_bytes(raw+b"\r\n--M--\r\n")
            worker=Worker(exe)
            h=open_proc(0x410,False,worker.process.pid)
            def call(op,worker=worker,**kw):
                r=worker.call(op,**kw)
                assert r["status"]=="ok",r
                return r["data"]
            def sample(h=h):
                m=Memory(size=c.sizeof(Memory));n=w.DWORD()
                assert memory(h,c.byref(m),m.size) and handle_count(h,c.byref(n))
                return m.private,n.value
            try:
                call("hello");entry=sample()
                call("open",path=str(path));item=call("item",nid=1)
                assert item["subject"]=="control"
                ctx=call("render",nid=1)
                render=sample()
                if attached:
                    pos=0
                    while pos<len(image):
                        b=call("render_resource",token=ctx["token"],url=f"https://mail.invalid/{ctx['token']}/image/0",offset=pos,count=65536)
                        data=bytes.fromhex(b["hex"])
                        assert b["total"]==len(image) and data==image[pos:pos+len(data)] and data
                        pos+=len(data)
                loaded=sample();call("render_close",token=ctx["token"])
                rows.append(dict(run=run,eml=path.stat().st_size,image=len(image) if attached else 0,
                                 hello=entry,render=render,loaded=loaded,closed=sample()))
            finally:
                close(h);worker.close()
    (out/"measurements.json").write_text(json.dumps(rows,indent=2))
    print(json.dumps(rows))


if __name__=="__main__":measure(sys.argv[1],Path(sys.argv[2]))
