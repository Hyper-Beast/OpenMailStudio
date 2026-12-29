"""Synthetic-only independent Python email parser + real worker/CLI publication checks."""
import argparse
import email.policy
import email.parser
import email.utils
import hashlib
import base64
import json
import pathlib
import queue
import subprocess
import tempfile
import threading
import shutil
import struct
import zlib
import ctypes
from ctypes import wintypes


class Limits:
    """Real worker job cap + <=8 logical CPUs; no changes to the desktop or parent."""
    class Basic(ctypes.Structure):
        _fields_ = [('process_time', ctypes.c_int64), ('job_time', ctypes.c_int64),
                    ('flags', wintypes.DWORD), ('min_ws', ctypes.c_size_t),
                    ('max_ws', ctypes.c_size_t), ('processes', wintypes.DWORD),
                    ('affinity', ctypes.c_size_t), ('priority', wintypes.DWORD),
                    ('scheduling', wintypes.DWORD)]

    def __init__(self, process):
        self.process = process
        class Extended(ctypes.Structure):
            _fields_ = [('basic', Limits.Basic), ('io', ctypes.c_uint64*6),
                        ('process_memory', ctypes.c_size_t), ('job_memory', ctypes.c_size_t),
                        ('peak_process', ctypes.c_size_t), ('peak_job', ctypes.c_size_t)]
        self.extended = Extended
        self.kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        self.kernel.CreateJobObjectW.restype = wintypes.HANDLE
        self.kernel.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
        self.kernel.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
        self.kernel.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p]
        self.kernel.GetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]
        self.kernel.SetProcessAffinityMask.argtypes = [wintypes.HANDLE, ctypes.c_size_t]
        self.kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        self.job = self.kernel.CreateJobObjectW(None, None)
        assert self.job
        settings = Extended()
        settings.basic.flags = 0x100 | 0x2000  # process memory, kill on job close
        settings.process_memory = 512*1024*1024
        assert self.kernel.SetInformationJobObject(self.job, 9, ctypes.byref(settings), ctypes.sizeof(settings))
        assert self.kernel.AssignProcessToJobObject(self.job, int(process._handle))
        mask, system = ctypes.c_size_t(), ctypes.c_size_t()
        assert self.kernel.GetProcessAffinityMask(int(process._handle), ctypes.byref(mask), ctypes.byref(system))
        bits = [1 << bit for bit in range(ctypes.sizeof(mask)*8) if mask.value & (1 << bit)][:8]
        assert self.kernel.SetProcessAffinityMask(int(process._handle), sum(bits))

    def peak(self):
        data = self.extended()
        assert self.kernel.QueryInformationJobObject(self.job, 9, ctypes.byref(data), ctypes.sizeof(data), None)
        class Counters(ctypes.Structure):
            _fields_ = [('cb', wintypes.DWORD), ('faults', wintypes.DWORD)] + [
                (name, ctypes.c_size_t) for name in ('peak_ws', 'ws', 'peak_paged', 'paged',
                'peak_nonpaged', 'nonpaged', 'pagefile', 'peak_pagefile', 'private')]
        counters = Counters()
        counters.cb = ctypes.sizeof(counters)
        psapi = ctypes.WinDLL('psapi', use_last_error=True)
        psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
        assert psapi.GetProcessMemoryInfo(int(self.process._handle), ctypes.byref(counters), counters.cb)
        return counters.peak_pagefile, counters.peak_ws, data.peak_process

    def close(self):
        assert self.kernel.CloseHandle(self.job)


def nid(i):
    return ((65537 + i) << 5) | 4


class Worker:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe, '--browse-worker'], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.id = 0
        self.generation = 0
        self.snapshot = ''
        self.replies = queue.Queue()
        def read():
            for line in self.p.stdout:
                self.replies.put(json.loads(line))
        self.reader = threading.Thread(target=read, daemon=True)
        self.reader.start()

    def send(self, op, **fields):
        self.id += 1
        request = dict(browse=1, id=self.id, op=op)
        if op not in ('hello', 'open', 'close', 'cancel', 'configure'):
            request.update(generation=self.generation, snapshot=self.snapshot)
        request.update(fields)
        self.p.stdin.write((json.dumps(request)+'\n').encode())
        self.p.stdin.flush()
        return self.id

    def receive(self):
        return self.replies.get(timeout=45)

    def call(self, op, **fields):
        ident = self.send(op, **fields)
        r = self.receive()
        assert r['id'] == ident, r
        if op == 'open' and r['status'] == 'ok':
            self.generation, self.snapshot = r['generation'], r['snapshot']
        return r

    def close(self):
        if self.p.poll() is None:
            self.call('close')
            self.p.stdin.close()
            assert self.p.wait(timeout=10) == 0
        self.reader.join(timeout=5)
        self.p.stdout.close()
        self.p.stderr.close()


def parse(path, source_kind, expected_subject):
    data = path.read_bytes()
    assert data and b'\n' not in data.replace(b'\r\n', b'')
    assert max(map(len, data.split(b'\r\n'))) <= 998
    m = email.parser.BytesParser(policy=email.policy.default).parsebytes(data)
    for part in m.walk():
        assert not part.defects, part.defects
        for header in part.values():
            assert not getattr(header, 'defects', []), (header, header.defects)
    if source_kind=='record':
        assert m['X-OPENMAILSTUDIO-Source-Record']=='IPM.Network'
        assert m['X-OPENMAILSTUDIO-Date-Source']=='record-creation-time'
        record=json.loads(m.get_payload(decode=True))
        assert record['format']=='openmailstudio.source-record.v1'
        props={p['id']:p for p in record['properties']}
        assert base64.b64decode(props[0x39]['data_base64'])==bytes(8)
        assert base64.b64decode(props[0xe07]['data_base64'])==bytes([9,0,0,0])
        assert base64.b64decode(props[0x1a]['data_base64']).decode('utf-16le')=='IPM.Network'
        assert not m['From'].addresses
        return m
    assert m.get_all('Subject') == [expected_subject]
    if source_kind=='smtp':
        assert m['From'].addresses[0].display_name == '合成寄件人'
        assert m['From'].addresses[0].addr_spec == 'sender@example.invalid'
    else:
        assert not m['From'].addresses
        assert m['From'].groups[0].display_name=='合成寄件人'
        original=json.loads(str(m['X-OPENMAILSTUDIO-Source-Address']))
        assert original['role']=='From' and original['name']=='合成寄件人'
        assert original['type']==('EX' if source_kind=='ex' else '')
        assert original['address']==('/o=Synthetic/ou=Offline/cn=Author' if source_kind=='ex' else '')
    assert m['To'].addresses[0].addr_spec == 'to@example.invalid'
    assert m['Cc'].addresses[0].addr_spec == 'cc@example.invalid'
    assert m['Bcc'].addresses[0].addr_spec == 'bcc@example.invalid'
    assert m['Reply-To'].addresses[0].addr_spec == 'reply@example.invalid'
    assert str(m['Message-ID']) == '<synthetic@example.invalid>'
    assert str(m['In-Reply-To']) == '<parent@example.invalid>'
    assert '<root@example.invalid>' in str(m['References'])
    expected = 133000000000000000 / 10000000 - 11644473600
    assert email.utils.parsedate_to_datetime(m['Date']).timestamp() == expected
    assert m['X-Synthetic'] == 'preserved'
    assert m['DKIM-Signature'] is None
    assert data.count(b'MIME-Version:') == sum(p['MIME-Version'] is not None for p in m.walk())
    return m


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--worker', required=True)
    a.add_argument('--fixture-builder', required=True)
    args = a.parse_args()
    with tempfile.TemporaryDirectory(prefix='openmailstudio-eml-') as root:
        root = pathlib.Path(root)
        source = root / 'synthetic.ost'
        subprocess.run([args.fixture_builder, str(source), '--export'], check=True, timeout=45)
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        w = Worker(args.worker)
        limits = Limits(w.p)
        try:
            assert w.call('hello')['data']['export_msg'] is False
            assert w.call('configure', decode_threads=4)['status'] == 'ok'
            opened = w.call('open', path=str(source))
            # The fixture builder writes a PST, independently of the .ost suffix.
            assert opened['status'] == 'ok' and opened['data']['source_kind'] == 'pst'
            assert opened['data']['export_msg'] is True
            assert w.snapshot == digest

            def prepare(i, path, fmt='eml'):
                return w.call('export_prepare', nid=nid(i), path=str(path), format=fmt)

            def save(i, source_kind='smtp', notices=(), subject='同名邮件 — Synthetic mail'):
                path = root / f'{i}.eml'
                r = prepare(i, path)
                assert r['status'] == 'ok', r
                assert set(r['data']['notices'])==set(notices),r
                assert not path.exists()
                r = w.call('export_commit', token=r['data']['token'])
                assert r['status'] == 'ok', r
                assert set(r['data']['notices'])==set(notices),r
                assert path.exists(), 'publication was removed on handle close'
                return path, parse(path,source_kind,subject)

            p, m = save(0)
            terminated=prepare(0,root/'terminated-class.msg','msg')
            assert terminated['status']=='ok',terminated
            assert w.call('export_commit',token=terminated['data']['token'])['status']=='ok'
            assert m.get_content_type() == 'text/plain'
            assert m.get_content() == 'Synthetic body 0'
            trace = 'first' + ('\r\n\t' + 'a'*75)*50
            assert m['X-Synthetic-Trace'] == trace.replace('\r\n', '')
            assert m['X-Synthetic-Token'] == 'b'*950
            assert ('X-Synthetic-Trace: ' + trace + '\r\n').encode() in p.read_bytes()
            p, m = save(1)
            assert m.get_body().get_content_type() == 'text/html'
            assert m.get_body().get_content() == '<p>HTML</p>'
            attachments = list(m.iter_attachments())
            assert len(attachments) == 1
            assert hashlib.sha256(attachments[0].get_payload(decode=True)).digest() == hashlib.sha256(b'Z'*12000).digest()
            p, m = save(4)
            assert m.get_body().get_content() == 'Synthetic body 4' + '文'*100000
            p, m = save(8)
            assert len(list(m.iter_attachments())) == 65
            p, m = save(10)
            assert m.get_content_type() == 'multipart/mixed'
            alternative = m.get_payload(0)
            assert alternative.get_content_type() == 'multipart/alternative'
            assert alternative.get_payload(0).get_content() == '纯文本\r\n第二行'
            related = alternative.get_payload(1)
            assert related.get_content_type() == 'multipart/related'
            assert related.get_payload(1)['Content-ID'] == '<picture@example.invalid>'
            assert related.get_payload(1).get_payload(decode=True) == b'\x89PNG\r\n\x1a\n\x00\x01\x02\x03'
            html = related.get_payload(0)
            assert html.get_content_charset() == 'utf-8'
            assert html.get_content() == (
                "<html><head><meta content='text/html;charset=utf-8' HTTP-EQUIV='Content-Type'>"
                "<!-- <meta charset=comment-only> --><script>const x='<meta charset=script-only>';</script>"
                "<style>p::after{content:'charset=style-only'}</style>"
                "<title>&lt;meta charset=title-only&gt;</title></head>"
                "<body data-note='charset=attribute-only'><p>中文 charset=body-only</p><img "
                'src="cid:picture@example.invalid"></body></html>')
            p, m = save(12)
            assert m.get_body().get_content_charset() == 'utf-8'
            assert m.get_body().get_content() == '<html><head><meta charset=utf-8></head><body><p>采<b>购</b></p></body></html>'
            p, m = save(23)
            assert m.get_body().get_content_charset() == 'utf-8'
            assert m.get_body().get_content() == '<meta charset=utf-8><p>café</p>'
            # No stored CP or BOM. Valid UTF-8 must reach the reader exactly as
            # it reached the accepted exporter, despite the misleading HTML meta.
            _, m = save(47)
            reference = m.get_body().get_content().split('<p>')[1].split('</p>')[0]
            assert reference == 'café'
            render = w.call('render', nid=nid(47))
            assert render['status'] == 'ok', render
            ctx = render['data']
            assert not ctx.get('html_encoding_fallback')
            resource = w.call('render_resource', token=ctx['token'], url=ctx['url'], offset=0, count=65536)
            assert resource['status'] == 'ok' and not resource['data']['more']
            viewed = bytes.fromhex(resource['data']['hex']).decode('utf-8').split('<p>')[1].split('</p>')[0]
            assert viewed == reference, (viewed, reference)
            assert w.call('render_close', token=ctx['token'])['status'] == 'ok'
            # The product MSG writer preserves binary HTML. Reopening the file
            # must agree with the mailbox even when the original meta is stale.
            for index, expected, fallback in [(47, reference, False), (48, reference, True),
                                              (23, reference, False), (12, '采<b>购</b>', False)]:
                output = root / f'html-{index}.msg'
                staged = prepare(index, output, 'msg')
                assert staged['status'] == 'ok', staged
                assert w.call('export_commit', token=staged['data']['token'])['status'] == 'ok'
                assert w.call('open', path=str(output))['status'] == 'ok'
                ctx = w.call('render', nid=1)['data']
                resource = w.call('render_resource', token=ctx['token'], url=ctx['url'],
                                  offset=0, count=65536)
                assert resource['status'] == 'ok' and not resource['data']['more']
                html = bytes.fromhex(resource['data']['hex']).decode('utf-8')
                assert html.split('<p>')[1].split('</p>')[0] == expected, (index, html)
                assert bool(ctx.get('html_encoding_fallback')) == fallback, (index, ctx)
                assert w.call('render_close', token=ctx['token'])['status'] == 'ok'
                assert w.call('open', path=str(source))['status'] == 'ok'
            assert w.call('item', nid=nid(47))['data']['body'].strip() == reference
            # A lone 0xe9 is not valid UTF-8. Keep the strict export failure
            # and the separately labeled, readable HTML fallback.
            rejected = prepare(48, root / 'not-exported.eml')
            assert rejected['status'] == 'error' and rejected['data']['code'] == 'eml_export.charset'
            assert not (root / 'not-exported.eml').exists()
            recovered = w.call('render', nid=nid(48))
            assert recovered['status'] == 'ok' and recovered['data']['html_encoding_fallback'] is True
            ctx = recovered['data']
            resource = w.call('render_resource', token=ctx['token'], url=ctx['url'], offset=0, count=65536)
            assert resource['status'] == 'ok' and not resource['data']['more']
            assert '<p>café</p>' in bytes.fromhex(resource['data']['hex']).decode('utf-8')
            assert w.call('render_close', token=ctx['token'])['status'] == 'ok'
            p, m = save(24)
            assert m.get_body().get_content() == (
                '<html><head><!--' + 'x'*1200 + "--><META data-keep='a>b' CHARSET='utf-8'>"
                '<meta http-equiv=Content-Type content=text/html;charset=utf-8>'
                '</head><body><textarea><meta charset=literal-only></textarea>'
                '<p>中文</p></body></html>')
            p, m = save(25)
            assert m.get_body().get_content() == 'Synthetic body 25'
            assert m['Reply-To'].addresses[0].display_name == 'Synthetic Shipping'
            assert m.get_content_type() == 'multipart/mixed'
            files = list(m.iter_attachments())
            assert len(files) == 1
            assert files[0]['Content-ID'] == '<file@example.invalid>'
            assert files[0].get_content_disposition() == 'attachment'
            assert files[0].get_payload(decode=True) == b'Z'*12000
            p,m=save(26)
            related=next(p for p in m.walk() if p.get_content_type()=='multipart/related')
            image=related.get_payload(1)
            assert image['Content-ID']=='<openmailstudio-1@cid.invalid>'
            assert str(image['X-OPENMAILSTUDIO-Original-Content-ID'])=='opaque-id'
            assert image.get_payload(decode=True)==b'Z'*12000
            assert related.get_payload(0).get_content()==(
                "<img alt='cid:literal' src='cid:openmailstudio-1@cid.invalid'><p>cid:literal</p>"
                "<!-- <img src='cid:comment'> --><script>let x='cid:script';</script>"
                "<img src='cid:openmailstudio-1@cid.invalid'><style>p{background:url(cid:openmailstudio-1@cid.invalid)}"
                "p:after{content:'cid:literal'}</style>")
            ex,m=save(27,'ex',('eml_export.address_non_smtp','eml_export.address_resolution_incomplete'))
            assert m['X-OPENMAILSTUDIO-Resolved-Address'] is None, 'partial lookup cannot establish an unambiguous address'
            missing,_=save(28,'missing',('eml_export.address_missing',))
            for offline in (ex, missing):
                assert w.call('open', path=str(offline))['status'] == 'ok'
                item = w.call('item', nid=1)['data']
                assert item['sender'] == '合成寄件人' and not item.get('sender_address'), item
            assert w.call('open', path=str(source))['status'] == 'ok'
            save(29,'record',('eml_export.source_record','eml_export.address_missing'))
            p,m=save(30,notices=('eml_export.rtf_body',))
            rtf=next(p for p in m.walk() if p.get_content_type()=='application/rtf')
            assert rtf.get_payload(decode=True)==b'{\\rtf1\\ansi Synthetic RTF only}'
            p, m = save(14)
            assert m.get_body().get_content() == '采购'
            p,m=save(19,notices=('eml_export.source_resource_missing',))
            assert m.get_body(preferencelist=('html',)).get_content()=='<img src="cid:missing@example.invalid">'
            p,m=save(11,notices=('eml_export.address_missing','eml_export.rtf_body'))
            nested=next(p for p in m.walk() if p.get_content_type()=='message/rfc822')
            assert nested['Content-Transfer-Encoding']=='7bit'
            assert nested.get_filename() == 'synthetic.bin.eml', nested.get_filename()
            child,=nested.get_payload()
            assert child['Date'] is None and str(child['Subject'])==''
            assert not child['From'].addresses and child.get_content()=='nested'
            # Reopen through the same extension dispatch used by the application.
            assert w.call('open', path=str(p))['status'] == 'ok'
            attached, = (a for a in w.call('item', nid=1)['data']['attachments']
                         if a['name'] == nested.get_filename())
            raw = w.call('attachment_chunk', nid=1, attachment=attached['nid'], offset=0)['data']
            assert not raw['more']
            message = root / attached['name']
            message.write_bytes(bytes.fromhex(raw['hex']))
            assert w.call('open', path=str(message))['status'] == 'ok'
            assert w.call('item', nid=1)['data']['body'] == 'nested'
            assert w.call('open', path=str(source))['status'] == 'ok'
            p, m = save(21)
            assert list(m.iter_attachments())[0].get_filename() == '文'*150 + '.bin'
            p, m = save(22)
            assert len(list(m.iter_attachments())[0].get_payload(decode=True)) == 65*1024*1024

            # Same entry point/serializer: worker and script CLI must emit identical bytes.
            cli = root / 'cli.eml'
            command = [args.worker, '--export-eml', str(nid(10)), '--snapshot', digest, str(source), str(cli)]
            r = subprocess.run(command, capture_output=True, timeout=45)
            assert r.returncode == 0, r.stderr
            assert cli.read_bytes() == (root/'10.eml').read_bytes()
            original = cli.read_bytes()
            assert subprocess.run(command, capture_output=True, timeout=45).returncode != 0
            assert cli.read_bytes() == original
            wrong = command.copy(); wrong[4] = '0'*64; wrong[-1] = str(root/'stale.eml')
            assert subprocess.run(wrong, capture_output=True, timeout=45).returncode != 0
            assert not (root/'stale.eml').exists()
            command[1] = '--export-msg';command[-1] = str(root/'candidate.msg')
            subprocess.run(command, capture_output=True, timeout=45, check=True)
            msg_bytes = (root/'candidate.msg').read_bytes()
            assert msg_bytes.startswith(bytes.fromhex('d0cf11e0a1b11ae1'))
            assert subprocess.run(command, capture_output=True, timeout=45).returncode != 0
            assert (root/'candidate.msg').read_bytes() == msg_bytes

            # Both PNGs have the same filename and bytes. Only the one used by
            # the HTML is inline, including after reopening either saved file.
            original_parts = w.call('item', nid=nid(10))['data']['attachments']
            assert [a['hidden'] for a in original_parts] == [True, False]
            for path in (cli, root/'candidate.msg'):
                assert w.call('open', path=str(path))['status'] == 'ok'
                item = w.call('item', nid=1)['data']
                assert [a['hidden'] for a in item['attachments']] == [True, False], (path, item['attachments'])
                file = item['attachments'][1]
                assert item['attachment'] and file['name'] == original_parts[1]['name']
                saved = w.call('attachment_chunk', nid=1, attachment=file['nid'], offset=0)['data']
                ctx = w.call('render', nid=1)['data']
                url = f"https://mail.invalid/{ctx['token']}/image/0"
                image = w.call('render_resource', token=ctx['token'], url=url, offset=0, count=64)['data']
                assert image['mime'] == 'image/png'
                assert image['hex'] == saved['hex'] == '89504e470d0a1a0a00010203'
            assert w.call('open', path=str(source))['status'] == 'ok'

            # The continuation-like text stays inside the subject, including on reopen.
            cleaned, m = save(15, notices=('eml_export.subject_cleaned',), subject='subject Injected: bad')
            assert 'Injected' not in m and b'\r\nInjected:' not in cleaned.read_bytes()
            assert w.call('open', path=str(cleaned))['status'] == 'ok'
            assert w.call('item', nid=1)['data']['subject'] == 'subject Injected: bad'
            assert w.call('open', path=str(source))['status'] == 'ok'

            # Refusals must not create a final or leave an export/scratch temp behind.
            for i in (2, 6, 7, 9, 13, 16, 17, 18):
                dest = root / f'refuse-{i}.eml'
                r = prepare(i, dest)
                assert r['status'] != 'ok', (i, r)
                assert not dest.exists()
                assert not list(root.glob('*.tmp'))
            staged = root/'aborted.msg'
            r = prepare(10, staged, 'msg')
            assert r['status'] == 'ok' and r['data']['format'] == 'msg'
            aborted = w.call('export_abort', token=r['data']['token'])
            assert aborted['status'] == 'ok' and aborted['data']['format'] == 'msg'
            assert not staged.exists() and not list(root.glob('*.tmp'))
            dest = root / 'aborted.eml'
            r = prepare(0, dest)
            assert r['status'] == 'ok', r
            assert w.call('export_abort', token=r['data']['token'])['status'] == 'ok'
            assert not dest.exists() and not list(root.glob('*.tmp'))
            # A prepared export remains tied to its token; stale requests cannot publish it.
            dest = root / 'stale-token.eml'
            r = prepare(0, dest)
            assert r['status'] == 'ok', r
            assert prepare(0, root/'busy.eml')['data']['code'] == 'export.busy'
            assert w.call('export_commit', token=1)['status'] == 'error'
            assert w.call('export_abort', token=r['data']['token'])['status'] == 'ok'
            assert not dest.exists()
            # Race an existing destination between prepare and atomic publication.
            dest = root / 'raced.eml'
            r = prepare(0, dest)
            assert r['status'] == 'ok', r
            dest.write_bytes(b'existing')
            assert w.call('export_commit', token=r['data']['token'])['status'] == 'error'
            assert dest.read_bytes() == b'existing' and not list(root.glob('*.tmp'))
            # Cancel before prepare starts. The duplex reader records cancellation immediately.
            dest = root / 'canceled.eml'
            ident = w.send('export_prepare', nid=nid(22), path=str(dest), format='eml')
            w.send('cancel', target=ident)
            replies = [w.receive(), w.receive()]
            assert replies[0]['status'] == 'canceled', replies
            assert not dest.exists() and not list(root.glob('*.tmp'))
            # Commit/cancel may race: terminal success means a file; canceled means none.
            # Either outcome must release preparation so another export is possible.
            outcomes = set()
            for attempt in range(12):
                dest = root / f'commit-cancel-{attempt}.eml'
                r = prepare(0, dest)
                assert r['status'] == 'ok', r
                ident = w.send('export_commit', token=r['data']['token'])
                cancel_id = w.send('cancel', target=ident)
                terminal, ack = w.receive(), w.receive()
                assert terminal['id'] == ident and ack['id'] == cancel_id
                assert terminal['status'] in ('ok', 'canceled'), terminal
                outcomes.add(terminal['status'])
                assert dest.exists() == (terminal['status'] == 'ok')
                assert not list(root.glob('*.tmp'))
            print('commit/cancel observed outcomes:', sorted(outcomes))
            # Both formats use the same no-replace commit and session bindings.
            dest = root/'raced.msg'
            staged = prepare(10, dest, 'msg')
            assert staged['status'] == 'ok'
            dest.write_bytes(b'keep me')
            assert w.call('export_commit',token=staged['data']['token'])['status'] == 'error'
            assert dest.read_bytes() == b'keep me' and not list(root.glob('*.tmp'))
            for fmt in ('eml','msg'):
                dest = root/'missing'/('write.'+fmt)
                assert prepare(10, dest, fmt)['status'] == 'error' and not dest.exists()
                dest = root/('previous-session.'+fmt)
                staged = prepare(10, dest, fmt)
                assert staged['status']=='ok'
                old_generation=w.generation
                assert w.call('open',path=str(source))['status']=='ok'
                stale=w.call('export_commit',token=staged['data']['token'],generation=old_generation)
                assert stale['data']['code']=='browse.stale_session'
                assert w.call('export_commit',token=staged['data']['token'])['data']['code']=='export.stale_token'
                assert not dest.exists() and not list(root.glob('*.tmp'))
            # Header identity wins over the filename. This synthetic SO control
            # uses the same 512-byte structures; the real 4K OST is a desktop gate.
            ost = root/'renamed.pst'
            shutil.copyfile(source,ost)
            with ost.open('r+b') as f:
                h=bytearray(f.read(564)); h[8:10]=b'SO'
                crc=lambda b:zlib.crc32(b,0xffffffff)^0xffffffff
                struct.pack_into('<I',h,4,crc(h[8:479]))
                struct.pack_into('<I',h,524,crc(h[8:524]))
                f.seek(0);f.write(h)
            caps=w.call('open',path=str(ost))['data']
            assert caps['source_kind']=='ost' and caps['export_msg']
            dest=root/'from-ost.msg'
            from_ost=[args.worker,'--export-msg',str(nid(10)),'--snapshot',w.snapshot,str(ost),str(dest)]
            subprocess.run(from_ost,capture_output=True,check=True)
            assert dest.read_bytes().startswith(bytes.fromhex('d0cf11e0a1b11ae1'))
            for name,block,expected in [('ansi',h[:10]+bytes([14,0])+h[12:],'HEADER.wVer'),
                                        ('wip',h[:10]+bytes([37,0])+h[12:],'HEADER.wVer'),
                                        ('renamed',b'not a mailbox','HEADER.dwMagic'),
                                        ('broken',h[:200],None),('crc',h[:4]+bytes(4)+h[8:],'browse.header_crc')]:
                bad=root/(name+'-bad.pst');bad.write_bytes(block)
                refused=w.call('open',path=str(bad))
                assert refused['status']=='error' and (not expected or refused['data']['code']==expected), refused
            with ost.open('r+b'):
                refused=w.call('open',path=str(ost))
                assert refused['status']=='error' and refused['data']['code']=='FileReader.open'
            assert w.call('open',path=str(source))['data']['export_msg']
            peak, rss, job_peak = limits.peak()
            assert 0 < peak < 512*1024*1024
            print(f'export worker peak commit={peak}, peak RSS={rss}, job-accounted peak={job_peak} bytes; cap=512 MiB; <=8 logical CPUs, 4 decode threads')
        finally:
            w.close()
            limits.close()
        # Kill a worker after prepare: Windows must clean both staging and spool files.
        killed = Worker(args.worker)
        try:
            killed.call('hello')
            assert killed.call('open', path=str(source))['status'] == 'ok'
            dest = root/'killed.eml'
            r = killed.call('export_prepare', nid=nid(22), path=str(dest), format='eml')
            assert r['status'] == 'ok', r
            assert list(root.glob('*.tmp'))
            killed.p.kill(); killed.p.wait(timeout=10)
            assert not dest.exists() and not list(root.glob('*.tmp'))
        finally:
            killed.close()
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest
        assert not list(root.glob('*.tmp'))
    print('PASS eml_export independent MIME/CLI/worker publication')


if __name__ == '__main__':
    main()
