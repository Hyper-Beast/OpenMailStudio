"""Real duplex worker, deterministic synthetic input and bounded protocol failure cases."""
import argparse
import hashlib
import json
from pathlib import Path
import queue
import subprocess
import tempfile
import threading


class Worker:
    def __init__(self, exe, *, receive_timeout=15):
        self.receive_timeout = receive_timeout
        self.process = subprocess.Popen([exe, '--browse-worker'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.lines = queue.Queue()
        def reader():
            for line in self.process.stdout:
                self.lines.put(line)
            self.lines.put(None)
        self.thread = threading.Thread(target=reader, daemon=True)
        self.thread.start()
        self.id = 0
        self.generation = 0
        self.snapshot = ''

    def send(self, op, **values):
        self.id += 1
        request = dict(browse=1, id=self.id, op=op, **values)
        if op not in ('hello', 'open', 'close', 'cancel', 'configure'):
            request.update(generation=self.generation, snapshot=self.snapshot)
        self.process.stdin.write((json.dumps(request, ensure_ascii=False)+'\n').encode())
        self.process.stdin.flush()
        return self.id

    def receive(self, allow_progress=False):
        line = self.lines.get(timeout=self.receive_timeout)
        assert line is not None, 'unexpected worker EOF'
        assert len(line) <= 1024*1024+2
        result = json.loads(line)
        assert result['browse'] == 1 and (result['done'] is True or
            (allow_progress and result['done'] is False and result['status'] == 'progress'))
        return result

    def call(self, op, **values):
        request_id = self.send(op, **values)
        result = self.receive()
        assert result['id'] == request_id and result['op'] == op
        if op == 'open' and result['status'] == 'ok':
            self.generation, self.snapshot = result['generation'], result['snapshot']
        return result

    def close(self):
        if self.process.poll() is None:
            self.call('close')
        self.process.stdin.close()
        assert self.process.wait(timeout=5) == 0
        assert not self.process.stderr.read(), 'mail worker must not log mail content'
        self.thread.join(5)


def run(args):
    with tempfile.TemporaryDirectory(prefix='openmailstudio-browse-') as tmp:
        source = Path(tmp)/'合成 mail.ost'
        subprocess.run([args.fixture_builder, str(source)], check=True)
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        files = set(Path(tmp).iterdir())
        worker = Worker(args.worker)
        try:
            assert worker.call('open', path=str(source))['data']['code'] == 'browse.handshake_required'
            assert worker.call('hello')['data']['readonly']
            assert worker.call('open', path=str(source))['status'] == 'ok'
            assert worker.snapshot == digest and worker.generation == 1
            folders = worker.call('folders', offset=0, count=64)['data']['folders']
            inbox = next(f for f in folders if f['normal'] == 70)
            empty = next(f for f in folders if f['name'] == 'Empty folder')
            assert inbox['mail_visible'] and empty['mail_visible']  # empty user folders remain visible
            assert not next(f for f in folders if f['nid']==0x8022)['mail_visible']  # IPM root is structural
            assert len([f for f in folders if f['name'] == 'Synthetic folder']) == 2
            first = worker.call('page', nid=inbox['nid'], offset=0, count=64, associated=False)['data']
            second = worker.call('page', nid=inbox['nid'], offset=64, count=64, associated=False)['data']
            rows = first['items'] + second['items']
            assert len(rows) == len({r['nid'] for r in rows}) == 70
            assert rows == sorted(rows, key=lambda r: (-r['date'], r['nid']))
            assert all('body' not in r for r in rows)
            def listing(by, descending, scope='all', offset=0):
                return worker.call('page', nid=inbox['nid'], offset=offset, count=64, associated=False,
                                   view=dict(by=by, descending=descending, filter=scope))['data']
            nid = lambda i: ((65537+i)<<5)|4
            unread = listing('date', True, 'unread')
            second_unread = listing('date', True, 'unread', 64)
            assert unread['total'] == 66 and len(second_unread['items']) == 2
            assert {r['nid'] for r in unread['items']+second_unread['items']} == {
                nid(i) for i in range(70) if i not in (0,6,7,68)}
            # The writer regenerates sizes from emitted data. These fixture size
            # rankings (including date/NID ties) were independently read with libpff.
            assert [r['nid'] for r in listing('size', False, 'flagged')['items']] == [
                nid(i) for i in (63, 0, 14, 21, 28, 35, 42, 49, 56)]
            assert listing('attachment', False)['items'][0]['nid'] == nid(63)
            assert listing('attachment', True)['items'][0]['attachment'] is True
            assert listing('from', False)['items'][0]['nid'] == nid(63)
            # The GBK subject has a visible value; reversing subject order must move it
            # across the Unicode subject, irrespective of the current Windows sort locale.
            def before_other(descending):
                result = listing('subject', descending)['items'] + listing('subject', descending, offset=64)['items']
                positions = {r['nid']: i for i, r in enumerate(result)}
                assert result[positions[nid(43)]]['subject'] == '采购'
                return positions[nid(43)] < positions[nid(0)]
            assert before_other(False) != before_other(True), 'String8 subject treated as missing'
            assert listing('size', True)['items'][0]['nid'] == nid(8)
            metrics = worker.call('stats')['data']
            assert metrics['index_builds'] == 1 and metrics['body_reads'] == metrics['attachment_payload_reads'] == 0
            bodies = {}
            for i in range(13):
                item = worker.call('item', nid=((65537+i)<<5)|4)['data']
                bodies[i] = item
            assert bodies[8].get('sender_address') == 'actual@example.invalid', 'selected sender SMTP missing'
            assert bodies[9].get('sender_address') == 'fallback@example.invalid'
            assert not bodies[10].get('sender_address') and not bodies[0].get('sender_address')
            assert all('sender_address' not in row for row in rows), 'detail read during listing'
            assert bodies[0]['body'] == 'Synthetic body 0'
            assert bodies[0]['cc'] == 'Synthetic copy'
            assert bodies[0]['attachments_state'] == 'ok'
            assert bodies[0]['attachments'][0]['name'] == 'synthetic.bin'
            assert bodies[0]['attachments'][0]['size'] == 12038
            assert bodies[0]['attachments'][0]['size_known']
            assert bodies[1]['body_state'] == 'html-text' and 'HTML' in bodies[1]['body']
            assert bodies[2]['body_state'] == 'rtf-only'
            assert bodies[3]['body_state'] == 'empty'
            # Only a text color and an explicitly hidden div; no unresolved CSS.
            assert bodies[10]['body_state'] == 'html-text' and bodies[10]['body'] == '采购合同\n'
            assert bodies[11]['body_state'] == 'rtf-text' and bodies[11]['body'] == '采购 contract'
            assert bodies[12]['body_state'] == 'html-text' and bodies[12]['body'] == '采购\n'
            assert bodies[4]['body_state'] == 'truncated' and bodies[4]['state'] == 'ok'
            assert bodies[6]['state'] == 'missing' and bodies[7]['state'] == 'corrupt'
            message=nid(37)
            assert not worker.call('item',nid=message)['data']['truncated']  # long To is not a body warning
            def recipients(offset,count):
                reply=worker.call('recipients',nid=message,offset=offset,count=count)
                assert reply['status']=='ok', reply
                return reply['data']
            preview=recipients(0,20)
            assert not preview['partial'] and preview['total']==1100, (preview['partial'],preview['total'])
            people=preview['rows']
            assert len(people)==20 and people[-1]==dict(role='to',name='林明',address='lin@first.invalid')
            while len(people)<preview['total']:
                more=recipients(len(people),64)
                assert more['offset']==len(people) and more['rows']
                people.extend(more['rows'])
            assert people[20]==dict(role='to',name='林明',address='lin@second.invalid')
            assert people[-3]['address']=='/o=Example/cn=1099'
            assert people[-2]==dict(role='cc',name='Synthetic Person 1097',address='c@x')
            assert people[-1]['role']=='bcc'
            message=nid(38)
            assert not worker.call('item',nid=message)['data']['truncated']
            fallback=recipients(64,64)
            assert not fallback['partial'] and fallback['total']==81, fallback
            assert fallback['rows'][-2]==dict(role='to',name='Synthetic Person 79',address='')
            assert fallback['rows'][-1]['role']=='cc'
            internal = worker.call('page', nid=inbox['nid'], offset=0, count=64, associated=True)['data']
            assert len(internal['items']) == 1 and internal['items'][0]['associated']
            assert worker.call('page', nid=empty['nid'], offset=0, count=64, associated=False)['data']['total'] == 0
            assert worker.call('resource', nid=rows[0]['nid'], property=0x3701, offset=0, count=4)['status'] == 'error'
            raw = worker.call('resource', nid=bodies[0]['nid'], property=0x1000, offset=2, count=6)['data']
            assert bytes.fromhex(raw['hex']).decode('utf-16le') == 'ynt' and raw['more']
            # Stale snapshot and reopened generation cannot be confused with current mail.
            worker.snapshot = '0'*64
            assert worker.call('item', nid=rows[0]['nid'])['data']['code'] == 'browse.stale_session'
            worker.snapshot = digest
            opening = worker.send('open', path=str(source), progress=True)
            ticks = []
            while True:
                reply = worker.receive(allow_progress=True)
                assert reply['id'] == opening and reply['op'] == 'open' and reply['generation'] == 2
                if reply['done']:
                    assert reply['status'] == 'ok' and reply['snapshot'] == digest
                    worker.generation, worker.snapshot = reply['generation'], reply['snapshot']
                    break
                assert reply['snapshot'] == ''
                ticks.append(reply['data'])
            assert ticks.pop() == {'phase': 'index'}
            size = source.stat().st_size
            assert ticks and all(t['phase'] == 'read' and t['total'] == size for t in ticks)
            offsets = [t['bytes'] for t in ticks]
            assert offsets == sorted(set(offsets)) and offsets[0] == 0 and offsets[-1] == size
            # Cancel opening is cooperative even while hashing; the next request remains usable.
            opening = worker.send('open', path=str(source))
            canceling = worker.send('cancel', target=opening)
            replies = [worker.receive(), worker.receive()]
            assert {r['id'] for r in replies} == {opening, canceling}
            # A request that completes before cancel is received legitimately keeps its result.
            assert next(r for r in replies if r['id']==opening)['status'] in ('ok', 'canceled')
            worker.call('open', path=str(source))
            assert worker.call('stats')['data']['index_builds'] == 1
            previous = worker.generation
            assert worker.call('unload')['status'] == 'ok'
            assert worker.call('item', nid=rows[0]['nid'])['data']['code'] == 'browse.stale_session'
            # Windows denies this write handle while the mailbox is still open_stable.
            with source.open('r+b'):
                pass
            assert worker.call('open', path=str(source))['status'] == 'ok' and worker.generation > previous
            current = worker.generation
            worker.generation = previous
            assert worker.call('unload')['data']['code'] == 'browse.stale_session'
            worker.generation = current
            assert worker.call('item', nid=rows[0]['nid'])['status'] == 'ok'
            assert set(Path(tmp).iterdir()) == files
        finally:
            worker.close()
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest
        # A same-size revision after releasing the stable handle gets a different snapshot.
        changed = bytearray(source.read_bytes())
        position = changed.find(b'Z' * 100)
        assert position >= 0
        changed[position + 50] ^= 1  # synthetic attachment payload; header/index remain valid
        source.write_bytes(changed)
        revised = Worker(args.worker)
        try:
            revised.call('hello')
            assert revised.call('open', path=str(source))['status'] == 'ok'
            assert revised.snapshot != digest
            revised.snapshot = digest
            assert revised.call('item', nid=((65537 << 5) | 4))['data']['code'] == 'browse.stale_session'
            revised.snapshot = hashlib.sha256(changed).hexdigest()
        finally:
            revised.close()
        # Framing failures terminate instead of waiting forever or accepting partial success.
        for payload in (b'{"browse":1', b'x'*(192*1024+1), b'{"browse":1,"browse":1,"id":1,"op":"hello"}\n'):
            result = subprocess.run([args.worker, '--browse-worker'], input=payload, capture_output=True, timeout=10)
            assert result.returncode != 0 and not result.stderr
        assert subprocess.run([args.worker, '--browse-worker', '--events-json'], capture_output=True).returncode == 1
        print(json.dumps(dict(source_sha256=digest, folders=len(folders), normal=70, fai=1,
            index_builds=1, attachment_payload_reads=0, source_unchanged=True)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--worker', required=True)
    parser.add_argument('--fixture-builder', required=True)
    run(parser.parse_args())
