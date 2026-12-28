"""Windows x64 diagnostic: capture handle creation stacks for one QA-owned process."""
import ctypes as c
from ctypes import wintypes as w
import json
from pathlib import Path
import sys
from handle_snapshot import api, close, n, open_proc, query, snapshot


class Entry(c.Structure):
    _fields_ = [("handle", w.HANDLE), ("client", w.HANDLE * 2), ("kind", w.DWORD),
                ("stack", c.c_size_t * 16)]


class Query(c.Structure):
    _fields_ = [("handle", w.HANDLE), ("total", w.DWORD), ("entries", Entry * 64)]


def trace(pid, enable):
    proc = open_proc(0x0650, False, pid)
    if not proc:
        raise c.WinError()
    try:
        if enable:
            setting = api(n, "NtSetInformationProcess", c.c_long, w.HANDLE, w.DWORD, c.c_void_p, w.DWORD)
            options = (w.DWORD * 2)(0, 65536)
            status = setting(proc, 32, options, c.sizeof(options))
            if status:
                raise RuntimeError(hex(status & 0xffffffff))
            return "enabled"
        import win32process
        modules = sorted((int(h), Path(win32process.GetModuleFileNameEx(int(proc), h)).name)
                         for h in win32process.EnumProcessModules(int(proc)))
        def symbol(address):
            if address >= 2**63:
                return "kernel"
            for base, name in reversed(modules):
                if address >= base:
                    return name + "+" + hex(address - base)
            return "unknown"
        result = {}
        for h in snapshot(pid).get("Process", []):
            buf = Query(handle=h)
            size = w.DWORD()
            status = query(proc, 32, c.byref(buf), c.sizeof(buf), c.byref(size))
            if status == 0:
                event = next((e for e in buf.entries[:buf.total] if e.kind == 1), None)
                if event:
                    result[h] = [symbol(a) for a in event.stack if a]
        return result
    finally:
        close(proc)


if __name__ == "__main__":
    print(json.dumps(trace(int(sys.argv[1]), sys.argv[2] == "enable")))
