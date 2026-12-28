"""Mixed inputs must keep independent identities, even when NIDs overlap."""
from browse_worker_test import Worker
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile


def mixed(exe, builder, root, workspace=True):
    files = [root / 'same.ost', root / 'same.pst']
    for n, path in zip([3, 2], files):
        subprocess.run([builder, path, '--archive', str(n)], check=True, stdout=subprocess.DEVNULL)
    def hashes():
        return [hashlib.sha256(path.read_bytes()).digest() for path in files]
    before = hashes()
    w = Worker(exe)
    try:
        def ok(op, **args):
            response = w.call(op, **args)
            assert response['status'] == 'ok', response
            return response['data']
        features = ok('hello')
        if workspace:
            assert features.get('workspace'), 'requires native workspace authorization'
        keys = []
        for i in [0, 1, 0]:
            path = files[i]
            info = ok('open', path=str(path), **({'workspace': True} if workspace else {}))
            assert info['source_kind'] == path.suffix[1:]
            folders = ok('folders', offset=0, count=64)['folders']
            folder = next(f for f in folders if f['normal'])
            items = ok('page', nid=folder['nid'], associated=False, offset=0, count=64)['items']
            assert sorted(x['subject'][-1] for x in items) == list('ABC'[:3-i])
            keys.append({(i, x['nid']) for x in items})
            if len(keys) == 1:
                generation, snapshot = w.generation, w.snapshot
            else:
                current = w.generation, w.snapshot
                assert (snapshot == w.snapshot) == (i == 0)
                w.generation, w.snapshot = generation, snapshot
                assert w.call('item', nid=items[0]['nid'])['data']['code'] == 'browse.stale_session'
                w.generation, w.snapshot = current
            ok('item', nid=items[0]['nid'])
            ok('unload')
        assert keys[0] == keys[2] and len(keys[0] | keys[1]) == 5
        assert len({nid for _, nid in keys[0] | keys[1]}) == 3
        assert before == hashes()
    finally:
        w.close()


def exact_part(exe, builder, root):
    from center_worker import center, make, request, scan
    path = make(root, builder, 'preview')
    w = Worker(exe)
    try:
        assert w.call('hello')['status'] == 'ok'
        assert w.call('open', path=str(path), workspace=True)['status'] == 'ok'
        row = next(item for item in scan(w)['rows'] if item['name'] == 'one.pdf')
        hit = {k:row[k+'Id'] for k in ('folder', 'message', 'part')}
        for key in hit:
            invalid = dict(hit, **{key:4294967295})
            assert request(w, 'start', workspaceHit=invalid)['status'] == 'error'
        page = center(w, 'start', workspaceHit=hit)
        assert len(page['rows']) == 1 and page['rows'][0]['name'] == row['name']
        assert center(w, 'open', job=page['job'], key=1)['name'] == row['name']
        chunk = center(w, 'open_chunk', job=page['job'], key=1)
        assert bytes.fromhex(chunk['hex']).startswith(b'%PDF-')
        assert w.call('open', path=str(path))['status'] == 'ok'
        assert request(w, 'start', workspaceHit=hit)['status'] == 'error'
    finally:
        w.close()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        mixed(*sys.argv[1:3], Path(tmp), '--legacy' not in sys.argv)
        if '--legacy' not in sys.argv:
            exact_part(*sys.argv[1:3], Path(tmp))
