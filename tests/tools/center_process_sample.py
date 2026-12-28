"""Snapshot process counters for the isolated synthetic desktop only."""
import ctypes as c
from ctypes import wintypes as w
import json
import sys

import win32api
import win32con
import win32process


class ProcessEntry(c.Structure):
    _fields_ = [
        ('size', w.DWORD), ('usage', w.DWORD), ('pid', w.DWORD),
        ('heap', c.c_size_t), ('module', w.DWORD), ('threads', w.DWORD),
        ('parent', w.DWORD), ('priority', w.LONG), ('flags', w.DWORD),
        ('image', w.WCHAR * 260),
    ]


def sample(root):
    k = c.WinDLL('kernel32', use_last_error=True)
    k.CreateToolhelp32Snapshot.restype = w.HANDLE
    handle = w.HANDLE(k.CreateToolhelp32Snapshot(2, 0))
    if handle.value == w.HANDLE(-1).value:
        raise c.WinError(c.get_last_error())
    entry = ProcessEntry()
    entry.size = c.sizeof(entry)
    processes = {}
    try:
        more = k.Process32FirstW(handle, c.byref(entry))
        while more:
            processes[entry.pid] = entry.parent, entry.image.lower(), entry.threads
            more = k.Process32NextW(handle, c.byref(entry))
    finally:
        k.CloseHandle(handle)
    result = {}
    pending = [root]
    visited = set()
    while pending:
        pid = pending.pop()
        if pid in visited or pid not in processes:
            continue
        visited.add(pid)
        pending.extend(i for i, e in processes.items() if e[0] == pid)
        _, image, threads = processes[pid]
        if pid == root:
            role = 'host'
        elif image == processes[root][1]:
            role = 'worker'
        elif image == 'msedgewebview2.exe':
            role = 'webview'
        else:
            continue
        try:
            p = win32api.OpenProcess(win32con.PROCESS_QUERY_INFORMATION | win32con.PROCESS_VM_READ,
                                     False, pid)
        except win32api.error:
            continue  # A helper may already have exited.
        try:
            info = win32process.GetProcessMemoryInfo(p)
            count = w.DWORD()
            if not k.GetProcessHandleCount(w.HANDLE(int(p)), c.byref(count)):
                raise c.WinError(c.get_last_error())
            row = result.setdefault(role, dict(processes=0, threads=0, handles=0, commit=0))
            row['processes'] += 1
            row['threads'] += threads
            row['handles'] += count.value
            row['commit'] += info['PagefileUsage']
        finally:
            p.Close()
    assert {'host', 'worker', 'webview'} <= set(result), result
    return result


if __name__ == '__main__':
    print(json.dumps(sample(int(sys.argv[1]))))
