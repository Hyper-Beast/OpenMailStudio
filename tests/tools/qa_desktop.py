"""Run local Windows GUI regressions on a new, never-activated desktop (pywin32).

Usage: python tests/tools/qa_desktop.py new-log.txt program arg...
All QA windows stay on the test desktop; never call SwitchDesktop.
"""
import os
from pathlib import Path
import subprocess
import sys
import uuid

import win32api
import win32event
import win32process
import win32service


def name():
    desktop = win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    return win32service.GetUserObjectInformation(desktop, 2)


if __name__ == "__main__":
    if sys.argv[1] == "--name":
        print(name())
    elif sys.argv[1] == "--run":
        expected, log, *command = sys.argv[2:]
        with open(log, "xb", buffering=0) as receipt:
            descendant = subprocess.check_output([sys.executable, __file__, "--name"]).decode().strip()
            if expected != name() or descendant != expected:
                receipt.write(b"Desktop isolation check failed; no GUI launched.\n")
                sys.exit(2)
            receipt.write(("Isolated desktop: " + expected + "\n").encode())
            sys.exit(subprocess.call(command, stdout=receipt, stderr=subprocess.STDOUT))
    else:
        log, *command = sys.argv[1:]
        if not command or Path(log).exists():
            sys.exit("Specify an unused receipt path and a command")
        label = "OpenMailStudio-QA-" + uuid.uuid4().hex
        desk = win32service.CreateDesktop(label, 0, 0x01ff, None)
        startup = win32process.STARTUPINFO()
        startup.lpDesktop = label
        params = [sys.executable, str(Path(__file__).resolve()), "--run", label, log, *command]
        proc, thread, _, _ = win32process.CreateProcess(sys.executable, subprocess.list2cmdline(params),
            None, None, False, subprocess.CREATE_NO_WINDOW, None, os.getcwd(), startup)
        thread.Close()
        try:
            win32event.WaitForSingleObject(proc, win32event.INFINITE)
            code = win32process.GetExitCodeProcess(proc)
        finally:
            proc.Close()
            desk.CloseDesktop()
        sys.exit(code)
