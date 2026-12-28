"""Summarize stage-six JSONL by root PID, rather than mistaking a same-EXE worker for the GUI."""
import json
from pathlib import Path
import sys


def summarize(folder):
    actions = json.loads((folder / 'actions.json').read_text())
    root = None
    ticks, errors, rejected, peak, roles = [], 0, 0, 0, set()
    last = []
    with (folder / 'samples.jsonl').open() as stream:
        for line in stream:
            at, rows, err, bad = json.loads(line)
            if not rows:
                continue
            if root is None:
                root = min(rows, key=lambda r: r[6])
            last = rows
            live = [r for r in rows if r[5]]
            host = next(r for r in rows if r[0] == root[0])
            peak = max(peak, sum(r[3] for r in live))
            errors += len(err)
            rejected += len(bad)
            roles.update(r[1] for r in rows if r[7] == root[0])
            ticks.append((at, host[3], host[8], host[9], sum(r[3] for r in live), sum(r[2] for r in rows)))
    last_at = lambda t: min(ticks, key=lambda row: abs(row[0] - t))
    out = dict(host=actions['host'], peak_tree_MiB=round(peak / 2**20, 2), direct_children=sorted(roles),
               sample_errors=errors, rejected_pid_edges=rejected, alive_at_exit=sum(r[5] for r in last), events={})
    for a in actions['events']:
        x, y = last_at(a['s']), last_at(a['e'])
        out['events'].setdefault(a['name'], []).append(dict(ms=a['e']-a['s'],tree_MiB=round(y[4]/2**20,2),
            host_MiB=round(y[1]/2**20,2), host_handles=y[2],host_threads=y[3],tree_cpu_ms=round(y[5]-x[5])))
    return out


if __name__=='__main__':
    print(json.dumps({Path(p).name:summarize(Path(p)) for p in sys.argv[1:]},indent=2))
