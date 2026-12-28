"""Read native titles and icons, optionally resize only this test's owned main window."""
import ctypes as c
from ctypes import wintypes as w
import json
import sys

pid = int(sys.argv[1])
u = c.WinDLL("user32", use_last_error=True)
u.SetProcessDpiAwarenessContext(c.c_void_p(-4))
cb = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
u.GetClassLongPtrW.argtypes = [w.HWND, c.c_int]
u.GetClassLongPtrW.restype = c.c_size_t
data = []
class MonitorInfo(c.Structure):
    _fields_=[("size",w.DWORD),("bounds",w.RECT),("work",w.RECT),("flags",w.DWORD)]
u.MonitorFromWindow.argtypes=[w.HWND,w.DWORD]
u.MonitorFromWindow.restype=w.HANDLE
u.GetMonitorInfoW.argtypes=[w.HANDLE,c.POINTER(MonitorInfo)]


@cb
def visit(hwnd, _):
    owner = w.DWORD()
    u.GetWindowThreadProcessId(hwnd, c.byref(owner))
    if owner.value == pid and u.IsWindowVisible(hwnd):
        name = c.create_unicode_buffer(128)
        u.GetClassNameW(hwnd, name, len(name))
        if name.value == "OpenMailStudioWorkspace":
            child = bool(u.GetWindow(hwnd, 4))
            if len(sys.argv) == 4 and not child:
                u.ShowWindow(hwnd, 9)
                assert u.SetWindowPos(hwnd, 0, 40, 40, int(sys.argv[2]), int(sys.argv[3]), 0x14)
            buf = c.create_unicode_buffer(2048)
            u.GetWindowTextW(hwnd, buf, len(buf))
            data.append(dict(reader=child, title=buf.value, dpi=u.GetDpiForWindow(hwnd),
                             large=bool(u.GetClassLongPtrW(hwnd, -14)), small=bool(u.GetClassLongPtrW(hwnd, -34))))
            if buf.value=="OpenMailStudio · OST → PST":
                r=w.RECT()
                mi=MonitorInfo(size=c.sizeof(MonitorInfo))
                assert u.GetWindowRect(hwnd,c.byref(r)) and u.GetMonitorInfoW(u.MonitorFromWindow(hwnd,2),c.byref(mi))
                data[-1]["centerDelta"]=[(r.left+r.right-mi.work.left-mi.work.right)/2,
                                         (r.top+r.bottom-mi.work.top-mi.work.bottom)/2]
    return True


u.EnumWindows(visit, 0)
print(json.dumps(data))
