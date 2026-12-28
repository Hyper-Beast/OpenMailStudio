"""Windows QA: discard partial input safely and open the next file in the same worker."""
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory

import pythoncom
from win32com.storagecon import STGM_CREATE, STGM_READWRITE, STGM_SHARE_EXCLUSIVE

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker

RW = STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE


def storage_fixture(path, depth):
    def stream(folder, name, data):
        s = folder.CreateStream(name, RW)
        s.Write(data)

    def entry(tag, value):
        return struct.pack("<4I", tag, 6, value, 0)

    cls = "IPM.Note".encode("utf-16-le")
    root = pythoncom.StgCreateDocfile(str(path), RW)
    header = bytearray(32)
    struct.pack_into("<I", header, 20, 1)
    clazz = entry(0x001A001F, len(cls) + 2)
    stream(root, "__properties_version1.0", header + clazz)
    stream(root, "__substg1.0_001A001F", cls)
    att = root.CreateStorage("__attach_version1.0_#00000000", RW, 0, 0)
    stream(att, "__properties_version1.0", bytes(8) + entry(0x37050003, 5) + entry(0x3701000D, 0))
    child = att.CreateStorage("__substg1.0_3701000D", RW, 0, 0)
    stream(child, "__properties_version1.0", bytes(24) + clazz)
    stream(child, "__substg1.0_001A001F", cls)
    stack = [child]
    for n in range(depth):
        stack.append(stack[-1].CreateStorage(f"node{n}", RW, 0, 0))
    stream(stack[-1], "data", b"x")
    while stack:
        stack.pop()
    child = att = None
    root.Commit(0)


def check(w, tmp):
    good = tmp / "control.eml"
    good.write_bytes(b"Subject: Control\r\n\r\nreadable")
    def open_file(path):
        return w.call("open", path=str(path))["status"]
    def item():
        return w.call("item", nid=1)["data"]
    def recovered():
        return open_file(good) == "ok" and item()["subject"] == "Control"
    results = {}
    for depth in (1, 17):
        msg = tmp / f"child{depth}.msg"
        storage_fixture(msg, depth)
        assert open_file(msg) == "ok"
        att, = item()["attachments"]
        available = w.call("attachment_chunk", nid=1, attachment=att["nid"], offset=0)["status"] == "ok"
        results[f"msg_depth_{depth}"] = att["method"] == 5 and available == att["by_value"] == (depth == 1) and recovered()
    short = tmp / "incomplete.msg"
    raw = msg.read_bytes()
    short.write_bytes(raw[:len(raw)//2])
    status = open_file(short)
    if status == "ok":
        partial = item()
        observed = partial["state"] == "corrupt" and partial["attachments_state"] == "unavailable"
    else:
        observed = w.call("item", nid=1)["status"] == "error"
    results["incomplete_storage"] = observed and recovered()
    short.write_bytes(raw[:512])
    results["missing_storage_directory"] = open_file(short) == "error" and w.call("item", nid=1)["status"] == "error" and recovered()
    mime = b"Content-Type: text/plain\r\n\r\ndeep"
    for n in range(20):
        b = f"boundary{n}".encode()
        mime = b"Content-Type: multipart/mixed; boundary="+b+b"\r\n\r\n--"+b+b"\r\n"+mime+b"\r\n--"+b+b"--\r\n"
    deep = tmp / "deep.eml"
    deep.write_bytes(b"Subject: Deep\r\n"+mime)
    results["deep_mime"] = open_file(deep) == "ok" and item()["state"] == "corrupt" and recovered()
    for suffix in ("msg", "eml"):
        big = tmp / ("large." + suffix)
        with big.open("wb") as f:
            if suffix == "eml":
                # Multipart epilogue is outside the body, so a maximum-size
                # valid envelope needs neither a huge preview nor a large attachment.
                f.write(b"Subject: envelope\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n"
                        b"--b\r\nContent-Type: text/plain\r\n\r\nok\r\n--b--\r\n")
                padding=(b" "*76 + b"\r\n")*4096
                remaining=224*1024**2-f.tell()
                while remaining:
                    n=min(remaining,len(padding))
                    f.write(padding[:n]);remaining-=n
            else:
                f.truncate(224 * 1024**2)
        r=w.call("open",path=str(big))
        results["exact_envelope_"+suffix] = (
            (r["status"]=="ok" and item()["body"]=="ok") if suffix=="eml"
            else (r["status"]=="error" and r["data"]["code"]=="msg.storage"))
        assert recovered()  # release the pinned input before appending
        with big.open("ab") as f:
            f.write(b" ")
        results["input_limit_" + suffix] = w.call("open", path=str(big))["data"]["code"] == "file.input_limit" and recovered()
    return results


if __name__ == "__main__":
    exe, out = map(lambda p: Path(p).resolve(), sys.argv[1:])
    with TemporaryDirectory() as tmp:
        w = Worker(str(exe))
        try:
            w.call("hello")
            results = check(w, Path(tmp))
        finally:
            w.close()
    with out.open("x", encoding="utf-8") as f:
        json.dump(results, f, indent=2)
    print(results)
    assert all(results.values())
