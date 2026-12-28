"""Operate only the standard Open/Save dialog owned by the test's newly launched workspace."""
import ctypes as ct
import os
import sys
import time
from ctypes import wintypes as w

u = ct.WinDLL("user32", use_last_error=True)
callback = ct.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
u.EnumWindows.argtypes = [callback, w.LPARAM]
u.EnumChildWindows.argtypes = [w.HWND, callback, w.LPARAM]
u.GetWindowThreadProcessId.argtypes = [w.HWND,ct.POINTER(w.DWORD)]
u.GetClassNameW.argtypes = [w.HWND,w.LPWSTR,ct.c_int]
u.GetParent.argtypes = [w.HWND]
u.GetParent.restype = w.HWND
u.GetWindow.argtypes = [w.HWND,w.UINT]
u.GetWindow.restype = w.HWND
u.GetDlgCtrlID.argtypes = [w.HWND]
u.GetDlgItem.argtypes = [w.HWND,ct.c_int]
u.GetDlgItem.restype = w.HWND
u.SendMessageTimeoutW.argtypes = [w.HWND,w.UINT,w.WPARAM,w.LPARAM,w.UINT,w.UINT,ct.POINTER(ct.c_size_t)]
u.PostMessageW.argtypes = [w.HWND,w.UINT,w.WPARAM,w.LPARAM]

def cls(h):
    name = ct.create_unicode_buffer(256)
    u.GetClassNameW(h,name,256)
    return name.value

def enumerate_windows(parent=None):
    handles = []
    collect = callback(lambda handle, _: handles.append(handle) or True)
    if parent is None:
        u.EnumWindows(collect, 0)
    else:
        u.EnumChildWindows(parent, collect, 0)
    return handles

def window_text(handle, timeout=500, failure=''):
    buf = ct.create_unicode_buffer(32768)
    result = ct.c_size_t()
    if u.SendMessageTimeoutW(handle, 13, len(buf), ct.addressof(buf), 2, timeout, ct.byref(result)):
        return buf.value
    return failure

pid, action = int(sys.argv[1]), sys.argv[2]
until = time.monotonic() + min(180, max(1, int(os.environ.get("QA_DIALOG_WAIT_SECONDS", "12"))))
while time.monotonic() < until:
    for h in enumerate_windows():
        owner = w.DWORD()
        u.GetWindowThreadProcessId(h,ct.byref(owner))
        if owner.value != pid:
            continue
        if action == "--reader-size" and cls(h)=="OpenMailStudioWorkspace" and u.GetWindow(h,4):
            u.GetWindowRect.argtypes=[w.HWND,ct.POINTER(w.RECT)]
            parent,child=w.RECT(),w.RECT()
            assert u.GetWindowRect(u.GetWindow(h,4),ct.byref(parent))
            assert u.GetWindowRect(h,ct.byref(child))
            for lo,hi in [('left','right'),('top','bottom')]:
                a,b=getattr(parent,lo),getattr(parent,hi)
                x,y=getattr(child,lo),getattr(child,hi)
                print(b-a,y-x,(x+y-a-b)/2,flush=True)
                assert abs(y-x-.8*(b-a))<=2 and abs(x+y-a-b)<=4
            sys.exit(0)
        if action in ("--minimize-converter","--close-converter") and cls(h)=="OpenMailStudioWorkspace":
            title=ct.create_unicode_buffer(256)
            u.GetWindowTextW(h,title,len(title))
            if title.value=="OpenMailStudio · OST → PST":
                assert u.PostMessageW(h,0x112,0xf020 if action=="--minimize-converter" else 0xf060,0)
                sys.exit(0)
        if action == "--close-titled" and cls(h) == "OpenMailStudioWorkspace" and u.GetWindow(h,4):
            title=ct.create_unicode_buffer(256)
            u.GetWindowTextW(h,title,len(title))
            if title.value==sys.argv[3]:
                assert u.PostMessageW(h,0x10,0,0)
                sys.exit(0)
        if action == "--exit" and cls(h) == "OpenMailStudioWorkspace" and not u.GetWindow(h,4):
            assert u.PostMessageW(h,0x10,0,0)
            sys.exit(0)
        if cls(h) != "#32770" or not u.GetParent(h) or cls(u.GetParent(h)) != "OpenMailStudioWorkspace":
            continue
        if action == "--cancel":
            assert u.PostMessageW(h,0x111,2,0)
            sys.exit(0)
        kids = enumerate_windows(h)
        if action.startswith("--compat-"):
            off, on = u.GetDlgItem(h,2), u.GetDlgItem(h,6)
            if not (off and on):
                continue
            assert {u.GetDlgCtrlID(el) for el in kids if cls(el)=="Static"} >= {101,102}
            if action=="--compat-close":
                assert u.PostMessageW(h,0x10,0,0)
            elif action=="--compat-enable":
                assert u.PostMessageW(on,0xF5,0,0)  # BM_CLICK
            else:
                key={"--compat-enter":13,"--compat-escape":27}[action]
                assert u.PostMessageW(off,0x100,key,1)
            sys.exit(0)
        for edit in kids:
            if cls(edit) != "Edit":
                continue
            parent = edit
            while parent and parent != h and u.GetDlgCtrlID(parent) not in (1148,1152):
                parent = u.GetParent(parent)
            modern = u.GetDlgCtrlID(edit)==1001 and cls(u.GetParent(edit))=="ComboBox"
            if not modern and (not parent or parent == h):
                continue
            value=ct.create_unicode_buffer(action)
            result=ct.c_size_t()
            time.sleep(.45)  # The shell initializes filename/autocomplete asynchronously.
            if len(sys.argv)>3 and window_text(edit, 2000, None)!=sys.argv[3]: continue
            if not u.SendMessageTimeoutW(edit,0x0C,0,ct.addressof(value),2,2000,ct.byref(result)):
                # The shell can replace its filename ComboBox during initialization.
                if not u.IsWindow(edit):break
                raise ct.WinError(ct.get_last_error())
            assert window_text(edit, 2000, None)==action
            button=u.GetDlgItem(h,1)
            assert button and u.PostMessageW(h,0x111,1,button)
            if os.path.isdir(action):
                # The folder picker first navigates when given an absolute path.
                # Accept its current folder only if the address bar names our target.
                u.IsWindow.argtypes=[w.HWND]
                u.GetWindowTextW.argtypes=[w.HWND,w.LPWSTR,ct.c_int]
                target=os.path.normcase(os.path.normpath(action))
                confirmed=False
                for _ in range(40):
                    time.sleep(.12)
                    if not u.IsWindow(h):break
                    if confirmed:continue
                    controls = enumerate_windows(h)
                    # WM_GETTEXT is marshalled for other processes; GetWindowText is not
                    # a cross-process control-text API. Check the actual address breadcrumb.
                    for el in controls:
                        if cls(el)!='ToolbarWindow32':continue
                        title=window_text(el)
                        address=title.split(': ',1)[-1].split('：',1)[-1].strip()
                        if os.path.normcase(os.path.normpath(address))==target:
                            empty=ct.create_unicode_buffer('')
                            if u.IsWindow(edit):
                                u.SendMessageTimeoutW(edit,0x0C,0,ct.addressof(empty),2,1000,ct.byref(result))
                            assert u.PostMessageW(h,0x111,1,u.GetDlgItem(h,1))
                            confirmed=True
                            break
                if u.IsWindow(h):
                    state=[(cls(el),u.GetDlgCtrlID(el),window_text(el)) for el in controls
                           if cls(el) in ('ToolbarWindow32','Edit','Button','ComboBox')]
                    raise RuntimeError(f"Folder picker did not confirm the requested QA directory: {state!r}")
            sys.exit(0)
    time.sleep(.08)
raise RuntimeError("The test's native window or filename control did not appear")
