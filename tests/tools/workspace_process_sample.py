"""Sample only a newly launched Windows process and its descendants. JSONL stays local.

Cache final counters and close each observation handle when its process exits. Working sets
are reported per process (shared pages may overlap); PrivateUsage is additive.
"""
import ctypes as c
from ctypes import wintypes as w
import json
import sys
import time

k = c.WinDLL("kernel32", use_last_error=True)
ps = c.WinDLL("psapi", use_last_error=True)
size = c.c_size_t


class Entry(c.Structure):
    _fields_ = [("size", w.DWORD), ("usage", w.DWORD), ("pid", w.DWORD),
                ("heap", size), ("module", w.DWORD), ("threads", w.DWORD),
                ("parent", w.DWORD), ("priority", w.LONG), ("flags", w.DWORD),
                ("exe", w.WCHAR * 260)]


class Memory(c.Structure):
    _fields_ = [("size", w.DWORD), ("faults", w.DWORD)] + [
        (key, size) for key in ("peak_ws", "ws", "pp", "p", "np", "n", "pf", "peak_pf", "private")]


def api(dll, name, ret, *args):
    fn = getattr(dll, name)
    fn.restype, fn.argtypes = ret, list(args)
    return fn


snap = api(k, "CreateToolhelp32Snapshot", w.HANDLE, w.DWORD, w.DWORD)
first = api(k, "Process32FirstW", w.BOOL, w.HANDLE, c.POINTER(Entry))
next_entry = api(k, "Process32NextW", w.BOOL, w.HANDLE, c.POINTER(Entry))
open_proc = api(k, "OpenProcess", w.HANDLE, w.DWORD, w.BOOL, w.DWORD)
close = api(k, "CloseHandle", w.BOOL, w.HANDLE)
times = api(k, "GetProcessTimes", w.BOOL, w.HANDLE, *([c.POINTER(c.c_uint64)] * 4))
memory = api(ps, "GetProcessMemoryInfo", w.BOOL, w.HANDLE, c.POINTER(Memory), w.DWORD)
handle_count = api(k,"GetProcessHandleCount",w.BOOL,w.HANDLE,c.POINTER(w.DWORD))


def run(root, path, timeout_seconds=600):
    if not 1 <= timeout_seconds <= 1800:
        raise ValueError("sampling timeout must be between 1 and 1800 seconds")
    handles = {}
    final = {}
    started = time.monotonic()
    with open(path, "x", encoding="utf-8") as f:
        while time.monotonic() - started < timeout_seconds:
            tick = time.monotonic()
            h = snap(2, 0)
            if h == c.c_void_p(-1).value:
                raise c.WinError(c.get_last_error())
            e = Entry(size=c.sizeof(Entry))
            table = {}
            threads = {}
            ok = first(h, c.byref(e))
            while ok:
                table[e.pid] = e.parent, e.exe
                threads[e.pid] = e.threads
                ok = next_entry(h, c.byref(e))
            close(h)
            errors, rows = [], []
            rejected = []
            seen = set(handles) | set(final)
            while True:
                candidates = [pid for pid, (parent, _) in table.items()
                              if pid not in seen and (pid == root or parent in handles or parent in final)]
                if not candidates:
                    break
                for pid in candidates:
                    seen.add(pid)
                    proc = open_proc(0x0410, False, pid)
                    if not proc:
                        errors.append([pid, "open", c.get_last_error()])
                        continue
                    birth, end, kernel, user = [c.c_uint64() for _ in range(4)]
                    if not times(proc, *(c.byref(x) for x in (birth, end, kernel, user))):
                        errors.append([pid, "birth", c.get_last_error()])
                        close(proc)
                        continue
                    parent, name = table[pid]
                    # Toolhelp parent IDs may refer to a dead, recycled process.
                    # Validate each edge before following any of its descendants.
                    if pid != root:
                        if parent in final:
                            parent_birth, parent_exit = final[parent][0][6], final[parent][1]
                        else:
                            parent_handle, _, parent_birth, _ = handles[parent]
                            pb, pe, pk, pu = [c.c_uint64() for _ in range(4)]
                            if not times(parent_handle, *(c.byref(x) for x in (pb, pe, pk, pu))):
                                errors.append([parent, "parent-times", c.get_last_error()])
                                close(proc)
                                continue
                            parent_exit = pe.value
                        if birth.value < parent_birth or (parent_exit and birth.value > parent_exit):
                            rejected.append([parent, pid])
                            close(proc)
                            continue
                    handles[pid] = proc, name, birth.value, parent
            live = set()
            rows.extend(row for row, _ in final.values())
            for pid, (proc, name, created, parent) in list(handles.items()):
                birth, exit_time, kt, ut = [c.c_uint64() for _ in range(4)]
                if not times(proc, *(c.byref(x) for x in (birth, exit_time, kt, ut))):
                    errors.append([pid, "cpu", c.get_last_error()])
                    continue
                mem = Memory(size=c.sizeof(Memory))
                count = w.DWORD()
                if not exit_time.value:
                    live.add(pid)
                    if not handle_count(proc,c.byref(count)):
                        errors.append([pid,"handles",c.get_last_error()])
                    if not memory(proc, c.byref(mem), mem.size):
                        errors.append([pid, "memory", c.get_last_error()])
                rows.append([pid, name, round((kt.value + ut.value) / 10000, 4), mem.private, mem.ws,
                             not bool(exit_time.value), created, parent,count.value,threads.get(pid,0)])
                if exit_time.value:
                    final[pid] = (rows[-1], exit_time.value)
                    close(proc)
                    del handles[pid]
            f.write(json.dumps([time.time_ns() // 1000000, rows, errors, rejected]) + "\n")
            f.flush()
            if final and not handles:
                break
            time.sleep(max(0, 0.05 - (time.monotonic() - tick)))
        else:
            raise TimeoutError("process tree did not exit within the sampling window")
    for handle, _, _, _ in handles.values():
        close(handle)


if __name__ == "__main__":
    run(int(sys.argv[1]), sys.argv[2], int(sys.argv[3]) if len(sys.argv)>3 else 600)
