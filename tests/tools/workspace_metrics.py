"""Sample the GUI launched by multi-native.mjs and its own descendants."""
import sys
import json
import time
import psutil

root = psutil.Process(int(sys.argv[1]))
peak = {k:dict(commit=0, threads=0, handles=0) for k in ('host','webview','worker')}
while root.is_running():
    snapshot = {k:dict.fromkeys(v, 0) for k,v in peak.items()}
    try:
        for p in [root, *root.children(recursive=True)]:
            key = 'host' if p == root else 'webview' if 'webview' in p.name().lower() else 'worker'
            snapshot[key]['commit'] += p.memory_info().private
            snapshot[key]['threads'] += p.num_threads()
            snapshot[key]['handles'] += p.num_handles()
    except psutil.Error:
        pass
    for k, values in snapshot.items():
        for metric, number in values.items():
            peak[k][metric] = max(peak[k][metric], number)
    time.sleep(.04)
print(json.dumps(peak))
