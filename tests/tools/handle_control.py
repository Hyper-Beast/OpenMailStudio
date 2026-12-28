"""Sample Process handles between cycles in the standalone Windows picker and WebView controls.

Run via qa_desktop.py: python handle_control.py CONTROL_EXE NEW_DIR MODE
MODE: webview, window-only, classic or modern. Never uses product code or a web debugger.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
from handle_snapshot import snapshot
from qa_desktop import name

if __name__ == "__main__":
    if not name().startswith("OpenMailStudio-QA-"):
        sys.exit("Run via qa_desktop.py")
    exe, out_arg, mode = sys.argv[1:]
    if mode not in ("webview", "window-only", "classic", "modern"):
        sys.exit("Specify webview, window-only, classic or modern")
    out = Path(out_arg).resolve()
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("WEBVIEW2_")}
    picker = mode in ("classic", "modern")
    args = [mode, "--observe"] if picker else [str(out / "profile")]
    if mode == "window-only":
        args.append("--window-only")
    with subprocess.Popen([exe, *args], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True, env=env) as proc:
        try:
            with (out / "cycles.jsonl").open("x") as log:
                for i in range(12 if picker else 20):
                    cycle, reference = map(int, proc.stdout.readline().split())
                    assert cycle == i
                    targets = snapshot(proc.pid, targets=True)["processes"]
                    print(json.dumps(dict(cycle=i, pid=proc.pid, reference=reference, targets=targets)),
                          file=log, flush=True)
                    proc.stdin.write("\n")
                    proc.stdin.flush()
            if proc.wait(timeout=15):
                raise RuntimeError("Control failed")
        finally:
            if proc.poll() is None:
                proc.kill()
