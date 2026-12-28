"""Windows, synthetic mail only. Exercise the actual worker under a 512 MiB Job."""
import base64
import ctypes as c
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import time
import pythoncom
import win32api
import win32job
from ctypes import wintypes
from win32com.storagecon import STGM_CREATE, STGM_READWRITE, STGM_SHARE_EXCLUSIVE
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker
from workspace_process_sample import Memory, memory, handle_count

RW = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE
LIMIT = 150 * 1024**2
# Multiple of 57 (one SMTP line) and 256 (one pattern).
BLOCK = bytes(range(256)) * (57 * 64)
BODY = "body survives"


def chunks(n):
    while n:
        piece = BLOCK[:min(n, len(BLOCK))]
        yield piece
        n -= len(piece)


def eml(path, count, size):
    with path.open("wb") as f:
        f.write(b'Subject: Budget\r\nContent-Type: multipart/mixed; boundary=sep\r\n\r\n'
                b'--sep\r\nContent-Type: text/plain\r\n\r\n' + BODY.encode())
        for i in range(count):
            f.write(f'\r\n--sep\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename="part{i}.bin"\r\nContent-Transfer-Encoding: base64\r\n\r\n'.encode())
            n = size[i] if isinstance(size, list) else size if i == count-1 else 0
            if n:
                encoded = base64.encodebytes(BLOCK).replace(b'\n', b'\r\n')
                for chunk in chunks(n):
                    f.write(encoded if len(chunk) == len(BLOCK) else
                            base64.encodebytes(chunk).replace(b'\n', b'\r\n'))
        f.write(b'\r\n--sep--\r\n')


def msg(path, count, size):
    def prop(tag, val):
        return struct.pack("<4I", tag, 6, val, 0)
    def stream(obj, name, data):
        obj.CreateStream(name, RW).Write(data)
    def text(obj, id_, val):
        tag = (id_ << 16) | 0x1f
        b = val.encode("utf-16-le")
        stream(obj, f"__substg1.0_{tag:08X}", b)
        return prop(tag, len(b) + 2)
    root = pythoncom.StgCreateDocfile(str(path), RW)
    header = bytearray(32)
    struct.pack_into("<I", header, 20, count)
    stream(root, "__properties_version1.0", header + text(root, 0x1a, "IPM.Note") +
           text(root, 0x1000, BODY) + text(root, 0x37, "Budget"))
    for i in range(count):
        obj = root.CreateStorage(f"__attach_version1.0_#{i:08X}", RW, 0, 0)
        n = size[i] if isinstance(size, list) else size if i == count-1 else 0
        stream(obj, "__properties_version1.0", bytes(8) + prop(0x37050003, 1) +
               prop(0x37010102, n) + text(obj, 0x3707, f"part{i}.bin"))
        s = obj.CreateStream("__substg1.0_37010102", RW)
        for chunk in chunks(n):
            s.Write(chunk)
        s = obj = None
    root.Commit(0)


def run(exe, out):
    result = []
    with tempfile.TemporaryDirectory(prefix="mail-budget-") as tmp:
        for fmt, create in (("eml", eml), ("msg", msg)):
            w = Worker(exe, receive_timeout=90)
            job = win32job.CreateJobObject(None, "")
            proc = win32api.OpenProcess(0x100 | 0x400 | 0x1, False, w.process.pid)
            info = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
            info["BasicLimitInformation"]["LimitFlags"] |= win32job.JOB_OBJECT_LIMIT_PROCESS_MEMORY
            info["ProcessMemoryLimit"] = 512 * 1024**2
            win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, info)
            win32job.AssignProcessToJobObject(job, proc)
            def sample(proc=proc):
                m = Memory(size=c.sizeof(Memory))
                assert memory(int(proc), c.byref(m), m.size)
                return dict(private=m.private, peak_commit=m.peak_pf, peak_ws=m.peak_ws)
            try:
                assert w.call("hello")["status"] == "ok"
                for label, count, size in [("maximum", 250, LIMIT), ("extra_byte", 1, LIMIT+1),
                                           ("extra_file", 251, 1)]:
                    path = Path(tmp) / f"{label}.{fmt}"
                    create(path, count, size)
                    start = time.monotonic()
                    r = w.call("open", path=str(path))
                    assert r["status"] == "ok", (fmt, label, r)
                    item = w.call("item", nid=1)["data"]
                    files = item["attachments"]
                    assert item["body"] == BODY and len(files) == min(count, 250), (fmt, label, len(files))
                    assert item["attachments_state"] == ("truncated" if count > 250 else "ok")
                    last = files[-1]
                    assert last["name"] == f"part{len(files)-1}.bin"
                    assert last["size"] == (0 if count > 250 else size)
                    row = dict(format=fmt, case=label, disk=path.stat().st_size, count=len(files),
                               open_seconds=round(time.monotonic()-start, 3), opened=sample())
                    if size > LIMIT:
                        assert not last["by_value"] and last["state"] == "unavailable"
                        assert w.call("attachment_chunk",nid=1,attachment=last["nid"],offset=0)["status"] == "error"
                    else:
                        assert all(f["by_value"] for f in files)
                        pos, digest = 0, hashlib.sha256()
                        while True:
                            r = w.call("attachment_chunk",nid=1,attachment=last["nid"],offset=pos)
                            assert r["status"] == "ok", (fmt, label, r.get("data",{}).get("code"))
                            d = r["data"]
                            b = bytes.fromhex(d["hex"])
                            assert d["offset"] == pos and d["total"] == last["size"] and len(b) <= 32768
                            pos += len(b)
                            digest.update(b)
                            if not d["more"]: break
                            assert b
                        expected = hashlib.sha256()
                        for b in chunks(last["size"]): expected.update(b)
                        assert pos == last["size"] and digest.digest() == expected.digest()
                        row.update(sha256=digest.hexdigest(), transferred=pos)
                    row.update(end=sample(), seconds=round(time.monotonic()-start, 3))
                    result.append(row)
                    print(json.dumps(row), flush=True)
                    out.write_text(json.dumps(result, indent=2))
                # The first file uses 149 MiB. Refuse a 2 MiB file without losing the
                # third, which fits the remaining budget. No bytes of the refused file leak.
                aggregate = Path(tmp) / f"aggregate.{fmt}"
                create(aggregate, 3, [LIMIT-1024**2, 2*1024**2, 3])
                assert w.call("open",path=str(aggregate))["status"]=="ok"
                item = w.call("item",nid=1)["data"]
                assert item["body"]==BODY and [f["by_value"] for f in item["attachments"]]==[True, False, True]
                assert w.call("attachment_chunk",nid=1,attachment=2,offset=0)["status"]=="error"
                assert w.call("attachment_chunk",nid=1,attachment=3,offset=0)["data"]["hex"]=="000102"
                # Reopen after abandoning the maximum-size file mid-transfer. Compare
                # equivalent quiescent points, past initialization; test neither WebView nor Store.
                control=Path(tmp)/"control.eml"
                control.write_bytes(b"Subject: control\r\n\r\nok")
                samples=[]
                for _ in range(12):
                    assert w.call("open",path=str(Path(tmp)/f"maximum.{fmt}"))["status"]=="ok"
                    assert w.call("attachment_chunk",nid=1,attachment=250,offset=0)["status"]=="ok"
                    assert w.call("open",path=str(control))["status"]=="ok"
                    assert w.call("attachment_chunk",nid=1,attachment=250,offset=32768)["status"]=="error"
                    h=wintypes.DWORD()
                    assert handle_count(int(proc),c.byref(h))
                    samples.append(dict(handles=h.value,private=sample()["private"]))
                assert max(s["handles"] for s in samples[2:])-min(s["handles"] for s in samples[2:]) <= 2
                assert samples[-1]["private"] < samples[2]["private"] + 2*1024**2
                row=dict(format=fmt,case="aggregate_and_reopen",cycles=samples)
                result.append(row);print(json.dumps(row),flush=True)
                out.write_text(json.dumps(result,indent=2))
            finally:
                w.close()
                proc.Close()
                job.Close()


if __name__ == "__main__":
    run(str(Path(sys.argv[1]).resolve()), Path(sys.argv[2]))
