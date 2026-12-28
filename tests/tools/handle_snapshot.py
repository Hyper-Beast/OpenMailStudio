"""Type counts for the specified test-owned PID. Never query object names or mail data."""
import collections
import ctypes as c
from ctypes import wintypes as w
import json
import sys
from workspace_process_sample import k,api,open_proc,close
n=c.WinDLL("ntdll")
query=api(n,"NtQueryInformationProcess",c.c_long,w.HANDLE,c.c_uint32,c.c_void_p,c.c_uint32,c.POINTER(c.c_uint32))
obj=api(n,"NtQueryObject",c.c_long,w.HANDLE,c.c_uint32,c.c_void_p,c.c_uint32,c.POINTER(c.c_uint32))
duplicate=api(k,"DuplicateHandle",w.BOOL,w.HANDLE,w.HANDLE,w.HANDLE,c.POINTER(w.HANDLE),w.DWORD,w.BOOL,w.DWORD)
self_handle=api(k,"GetCurrentProcess",w.HANDLE)
process_id=api(k,"GetProcessId",w.DWORD,w.HANDLE)
class Entry(c.Structure):
    _fields_=[("value",c.c_size_t),("references",c.c_size_t),("pointers",c.c_size_t),
              ("access",w.DWORD),("kind",w.DWORD),("flags",w.DWORD),("reserved",w.DWORD)]
class Unicode(c.Structure):
    _fields_=[("size",w.USHORT),("max",w.USHORT),("data",c.c_void_p)]


def snapshot(pid, targets=False):
    handle=open_proc(0x0440,False,pid)
    if not handle:raise c.WinError(c.get_last_error())
    try:
        size=65536
        while True:
            buf=c.create_string_buffer(size);need=w.DWORD()
            status=query(handle,51,buf,size,c.byref(need))
            if not status:break
            if status&0xffffffff not in (0xc0000004,0xc0000023) or size>=32*2**20:
                raise RuntimeError(hex(status&0xffffffff))
            size=max(size*2,need.value)
        count=c.c_size_t.from_buffer(buf).value
        assert count*c.sizeof(Entry)+2*c.sizeof(c.c_size_t)<=size
        entries=(Entry*count).from_buffer(buf,2*c.sizeof(c.c_size_t))
        names={};kinds=collections.defaultdict(list);processes={}
        for e in entries:
            if e.kind not in names:
                dup=w.HANDLE()
                if duplicate(handle,e.value,self_handle(),c.byref(dup),0,False,2):
                    try:
                        t=c.create_string_buffer(4096)
                        if obj(dup,2,t,len(t),c.byref(need))==0:
                            u=Unicode.from_buffer(t);names[e.kind]=c.wstring_at(u.data,u.size//2)
                    finally:close(dup)
            kinds[names.get(e.kind,str(e.kind))].append(e.value)
            if targets and names.get(e.kind)=="Process":
                dup=w.HANDLE()
                if duplicate(handle,e.value,self_handle(),c.byref(dup),0,False,2):
                    try: processes[e.value]=[process_id(dup),e.access]
                    finally: close(dup)
        return {"kinds":kinds,"processes":processes} if targets else kinds
    finally:close(handle)


if __name__=="__main__":print(json.dumps(snapshot(int(sys.argv[1]),"--targets" in sys.argv)))
