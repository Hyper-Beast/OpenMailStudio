"""Summarize successful action windows without adding shared working sets. Time in ms, memory in MiB."""
import argparse
from bisect import bisect_right, bisect_left
from collections import defaultdict
import json
from pathlib import Path
from statistics import median


def classify(exe):
    return {"msedgewebview2.exe": "webview", "openmailstudio-cli.exe": "worker",
            "openmailstudio-workspace.exe": "host", "openmailstudio-gui.exe": "host"}.get(exe.lower(), "other")


def summarize(folder, partial=False):
    log = json.loads((folder / "actions.json").read_bytes())
    if not partial and (log.get("samplerExit") != 0 or not log.get("unchanged") or log.get("failure")):
        raise ValueError(f"{folder.name}: unfinished or failed measurement; use --partial only to diagnose it")
    rows = [json.loads(x) for x in (folder / "samples.jsonl").read_bytes().splitlines()]
    ts = [r[0] for r in rows]
    result = []
    for act in log["events"]:
        if act.get("failed"):
            continue
        s, e = act["s"], act["e"]
        a, b = bisect_right(ts, s) - 1, min(len(ts)-1, bisect_left(ts, e))
        if b < 0 or s > ts[-1] or e < ts[0]:
            continue
        samples = rows[max(a, 0):b+1]
        groups = {}
        for role in ("host", "worker", "webview", "other", "all"):
            def members(row,role=role):
                return [x for x in row[1] if role == "all" or classify(x[1]) == role]
            mb = lambda v: round(v / 1048576, 2)
            cpu = sum(x[2] for x in members(rows[b])) - (sum(x[2] for x in members(rows[a])) if a >= 0 else 0)
            commits = [mb(sum(p[3] for p in members(row))) for row in samples]
            groups[role] = {"cpu_ms": round(cpu, 2), "peak_MiB": max(commits),
                            "max_member_ws_MiB": mb(max((p[4] for row in samples for p in members(row)), default=0)),
                            "end_MiB": commits[-1], "end_processes": sum(p[5] for p in members(rows[b]))}
        result.append({"name": act["name"], "wall_ms": e-s, "n": len(samples),
                       "errors": sum(len(x[2]) for x in samples), "groups": groups})
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", action="store_true", help="emit per-run measurements, including roles and working sets")
    parser.add_argument("--partial", action="store_true", help="inspect completed actions from a failed run; not acceptance evidence")
    parser.add_argument("runs", nargs="+", type=Path)
    opt = parser.parse_args()
    groups = defaultdict(list)
    detailed = {}
    for run in opt.runs:
        detailed[run.name] = summarize(run, opt.partial)
        for row in detailed[run.name]:
            groups[row["name"]].append(row)
    if opt.json:
        print(json.dumps(detailed))
        raise SystemExit
    for key, rows in groups.items():
        def span(vals):
            return [round(median(vals), 2), min(vals), max(vals)]
        print(key, len(rows), "wall/cpu-ms/peak-MiB",
              span([r["wall_ms"] for r in rows]),
              span([r["groups"]["all"]["cpu_ms"] for r in rows]),
              span([r["groups"]["all"]["peak_MiB"] for r in rows]), "sample errors", sum(r["errors"] for r in rows))
