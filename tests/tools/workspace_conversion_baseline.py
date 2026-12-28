"""Drive a real native conversion wizard and record a complete run or stop/resume."""
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

exe, source, out = map(lambda s: Path(s).resolve(), sys.argv[1:4])
recover = sys.argv[4] == "resume"
out.mkdir()
dest = out / "result.pst"
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
log = {"group": "wizard", "inputs": [sha(source)], "host": sha(exe),
       "worker": sha(exe.with_name("openmailstudio-cli.exe")), "events": []}
app = subprocess.Popen([exe])
sampler = subprocess.Popen([sys.executable, Path(__file__).with_name("workspace_process_sample.py"),
                            str(app.pid), out / "samples.jsonl"])
u = c.WinDLL("user32")
callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
u.GetDlgItem.argtypes = [w.HWND, c.c_int]
u.GetDlgItem.restype = w.HWND
u.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.SendMessageW.restype = w.LPARAM
now = lambda: time.time_ns() // 1_000_000


def until(f, timeout=30):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if v := f():
            return v
        time.sleep(.01)
    raise TimeoutError(f.__code__.co_firstlineno)


def window():
    found = []
    @callback
    def visit(h, _):
        pid = w.DWORD()
        u.GetWindowThreadProcessId(h, c.byref(pid))
        if pid.value == app.pid:
            buf = c.create_unicode_buffer(96)
            u.GetClassNameW(h, buf, len(buf))
            if buf.value == "OpenMailStudio.Wizard":
                found.append(h)
        return True
    u.EnumWindows(visit, 0)
    return found and found[0]


def point(name, start):
    log["events"].append({"name": name, "s": start, "e": now()})


try:
    hwnd = until(window)
    ctrl = lambda i: u.GetDlgItem(hwnd, i)
    click = lambda i: u.SendMessageW(ctrl(i), 0x00F5, 0, 0)
    visible = lambda i: u.IsWindowVisible(ctrl(i))
    def path(value):
        buf = c.create_unicode_buffer(str(value))
        assert u.SendMessageW(ctrl(101), 12, 0, c.addressof(buf))
    until(lambda: ctrl(104))
    path(source)
    click(104)
    until(lambda: visible(103))
    path(dest)
    start = now()
    click(104)
    if recover:
        until(lambda: Path(str(dest) + ".work").is_dir())
        time.sleep(.12)
        stopped = now()
        click(104)
        until(lambda: visible(109))
        assert not visible(107) and not dest.exists()
        point("stop", stopped)
        start = now()
        click(109)
    until(lambda: visible(107) and visible(112), 100)
    point("resume" if recover else "convert", start)
    report = json.loads(Path(str(dest) + ".report.json").read_bytes())
    assert report["status"] == "complete" and report["exit_code"] == 0
    assert report["performance"]["resumed"] == recover
    subprocess.run([exe.with_name("openmailstudio-cli.exe"), "--verify", dest], check=True, capture_output=True)
    assert sha(source) == log["inputs"][0]
    log.update(unchanged=True, output=sha(dest), reportStatus=report["status"])
except Exception as e:
    log["failure"] = repr(e)
    raise
finally:
    if h := window():
        u.PostMessageW(h, 0x10, 0, 0)
    try:
        app.wait(3)
    except subprocess.TimeoutExpired:
        app.kill()
    log["samplerExit"] = sampler.wait(12)
    (out / "actions.json").write_text(json.dumps(log, indent=2))
