"""Operate only a QA workspace window on a never-activated QA desktop."""
import ctypes
import json
from pathlib import Path
import sys
import win32api
import win32con as c
import win32gui as g
import win32process
import win32service
import win32ui


def run(pid, action, kind, args):
    desktop = win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    assert win32service.GetUserObjectInformation(desktop, 2).startswith("OpenMailStudio-QA-")
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    owned = []
    def collect(h, _):
        if (win32process.GetWindowThreadProcessId(h)[1] == pid and g.IsWindowVisible(h)
                and g.GetClassName(h) == 'OpenMailStudioWorkspace'):
            owned.append(h)
    g.EnumWindows(collect, None)
    main, = [h for h in owned if not g.GetWindow(h, c.GW_OWNER)]
    selected = main if kind == 'main' else next(h for h in owned if h != main and
        (g.GetWindowText(h).endswith('OST → PST') == (kind == 'convert')))
    def rect(h):
        x, y = g.ClientToScreen(h, (0, 0))
        _, _, w, v = g.GetClientRect(h)
        return [x, y, w, v]
    if action == 'size':
        width, height = map(int, args)
        x, y, r, b = g.GetWindowRect(selected)
        _, _, cw, ch = rect(selected)
        g.SetWindowPos(selected, 0, 20, 20, width + r-x-cw, height + b-y-ch,
                       c.SWP_NOACTIVATE | c.SWP_NOZORDER)
    if action == 'center':
        mx, my, mw, mh = rect(main)
        x, y, r, b = g.GetWindowRect(selected)
        g.SetWindowPos(selected, 0, mx+(mw-r+x)//2, my+(mh-b+y)//2, 0, 0,
                       c.SWP_NOACTIVATE | c.SWP_NOSIZE | c.SWP_NOZORDER)
    frame = list(g.GetWindowRect(selected))
    info = dict(main=rect(main), client=rect(selected), frame=frame)
    if action == 'body':
        panels = []
        def panel(h, _):
            if g.GetClassName(h) == 'OpenMailStudioWorkspaceBody' and g.IsWindowVisible(h):
                panels.append(rect(h))
        g.EnumChildWindows(selected, panel, None)
        info['panel'], = panels
    if action == 'print':
        # Render the real non-client frame including the Windows title bar.
        w, h = frame[2]-frame[0], frame[3]-frame[1]
        raw = g.GetWindowDC(selected)
        dc = win32ui.CreateDCFromHandle(raw)
        mem = dc.CreateCompatibleDC()
        bitmap = win32ui.CreateBitmap()
        try:
            bitmap.CreateCompatibleBitmap(dc, w, h)
            old = mem.SelectObject(bitmap)
            try:
                assert ctypes.windll.user32.PrintWindow(selected, mem.GetSafeHdc(), 2)
                bitmap.SaveBitmapFile(mem, str(Path(args[0])))
            finally:
                mem.SelectObject(old)
        finally:
            mem.DeleteDC()
            dc.DeleteDC()
            g.ReleaseDC(selected, raw)
            g.DeleteObject(bitmap.GetHandle())
    print(json.dumps(info))


if __name__ == '__main__':
    run(int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4:])
