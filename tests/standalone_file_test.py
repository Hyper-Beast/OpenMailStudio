"""Open an external-style RFC message, switch inputs, and check capabilities and exact payloads."""
from pathlib import Path
import base64
import hashlib
import quopri
import sys
import tempfile
from browse_worker_test import Worker


def check(exe, folder):
    w = Worker(exe)
    try:
        check_messages(w, folder)
    finally:
        # The worker keeps the current file open until close, even on a failed assertion.
        w.close()


def check_messages(w, folder):
    p = folder / 'mail.EML'
    raw = b'''From: "Example, Sender" <sender@example.invalid>
To: =?UTF-8?Q?M=C3=BCller?= <r@example.invalid>
Subject: =?utf-8?q?caf=C3=A9?=
 =?utf-8?b?5L+h?=
Date: Fri, 27 Nov 2026 10:20:30 +0800
Content-Type: multipart/mixed; boundary="outer"

--outer
Content-Type: multipart/alternative; boundary=alt

--alt
Content-Type: text/plain; charset=windows-1252
Content-Transfer-Encoding: quoted-printable

co=FBt
--alt
Content-Type: multipart/related; boundary=rel

--rel
Content-Type: text/html; charset=utf-8

<b>rich</b><img src="cid:IMG"><img src="https://external.invalid/image">
--rel
Content-Type: image/png
Content-ID: <IMG>
Content-Transfer-Encoding: base64

iVBORw0KGgo=
--rel--
--alt--
--outer
Content-Disposition: attachment; filename*=UTF-8''caf%C3%A9.txt
Content-Transfer-Encoding: base64

AAEC
--outer
Content-Disposition: attachment; filename="=?utf-8?Q?caf=C3=A9.txt?="

two
--outer
Content-Type: message/rfc822

Subject: nested

inner
--outer--
'''.replace(b'\n', b'\r\n')
    p.write_bytes(raw)
    w.call('hello')
    # Recovery must not silently fall back to the ordinary standalone reader.
    for mode in ({}, {'recovery_mode': 'deep'}, {'recovery_mode': 'deleted'}):
        reply = w.call('open', path=str(p), recover=True, **mode)
        assert reply['status'] == 'error' and reply['data']['code'] == 'recovery.session', reply
    def item():
        r=w.call('item',nid=1);assert r['status']=='ok',r;return r['data']
    def open_file(path):
        r=w.call('open',path=str(path)); assert r['status']=='ok',r
        assert r['snapshot']==hashlib.sha256(path.read_bytes()).hexdigest()
        assert r['data']['nid']==1 and not r['data']['export_eml'] and not r['data']['export_msg']
    def payload(i):
        return bytes.fromhex(w.call('attachment_chunk',nid=1,attachment=i,offset=0)['data']['hex'])
    open_file(p);r=item()
    assert (r['subject'],r['body'],r['state'])==('café信','coût','ok'),r
    assert r['html_available'] and r['plain_available'] and r['folder']==0
    assert w.call('recipients',nid=1,offset=0,count=10)['data']['rows']==[
        dict(role='to',name='Müller',address='r@example.invalid')]
    assert [a['name'] for a in r['attachments'][1:]]==['café.txt','café.txt','message.eml']
    assert [payload(i) for i in (2,3,4)]==[b'\0\1\2',b'two',b'Subject: nested\r\n\r\ninner']
    # RFC 2231 sections 3-5. Continuations may be reordered and split a
    # multibyte character. A damaged extended name must not win by prefix.
    def parameter_case(tag, params, state, expected):
        path = folder / f'parameters-{tag}.eml'
        path.write_bytes(b'From: =?UTF-8*zh-Hant?Q?=E9=99=B3?= <test@example.invalid>\r\n'
                         b'Subject: =?UTF-8*zh-CN?B?5Lya6K6u?=\r\n =?UTF-8*en?Q?_A?=\r\n'
                         b'Content-Type: multipart/mixed; boundary=M\r\n\r\n'
                         b'--M\r\nContent-Type: text/plain\r\n\r\nBody\r\n'
                         b'--M\r\nContent-Disposition: attachment; ' + params.encode('ascii') +
                         b'\r\n\r\nbinary\r\n--M--\r\n')
        open_file(path)
        record = item()
        assert record['subject'] == '会议 A' and record['sender'] == '陳 <test@example.invalid>', record
        assert record['body'] == 'Body' and record['state'] == state, (tag, record)
        assert record['attachments'][0]['name'] == expected and payload(1) == b'binary', (tag, record)
    parameter_case('split', "filename*1*=%9C%BA; filename*0*=UTF-8'zh'%E6; filename*2=.txt",
                   'ok', '机.txt')
    parameter_case('many', '; '.join(f'filename*{n}=a' for n in reversed(range(65))),
                   'ok', 'a' * 65)
    for number, extended in enumerate((
            "filename*0*=UTF-8''one; filename*2*=two", "filename*1=two", "filename*00=zero",
            "filename*0=one; filename*0=two", "filename*0=one; filename*0*=UTF-8''two",
            "filename*=utf-8''part%QQ", "filename*=utf-8''part%C2", 'filename*0="unclosed')):
        parameter_case(number, 'filename=backup.bin; ' + extended, 'corrupt', 'backup.bin')
    # A text attachment can precede the body. A malformed name alone must
    # never promote its contents into the message body.
    for number, (params, expected) in enumerate((
            (b'name="\xff.txt"', ''), (b'name*0=\xff; name*1=.txt', ''),
            (b'name*0=\xff; name*1=.txt; name=valid.txt', 'valid.txt'))):
        path = folder / f'first-attachment-{number}.eml'
        path.write_bytes(b'Subject: text attachment\r\nContent-Type: multipart/mixed; boundary=x\r\n\r\n'
                         b'--x\r\nContent-Type: text/plain; ' + params + b'\r\n\r\nattachment\r\n'
                         b'--x\r\nContent-Type: text/plain\r\n\r\nbody\r\n--x--')
        open_file(path)
        record = item()
        assert (record['state'], record['body']) == ('corrupt', 'body')
        assert [a['name'] for a in record['attachments']] == [expected] and payload(1) == b'attachment'
    open_file(p)
    ctx=w.call('render',nid=1)['data']
    assert ctx['external_images']
    assert w.call('render_resource',token=ctx['token'],url='https://external.invalid/image',offset=0,count=64)['status']=='error'
    target=folder/'forbidden.eml'
    assert w.call('export_prepare',nid=1,path=str(target),format='eml')['status']=='error' and not target.exists()
    assert w.call('item',nid=2)['status']=='error'
    assert w.call('folders',offset=0,count=10)['status']=='error'
    damaged=folder/'truncated.eml';damaged.write_bytes(raw.split(b'--outer--')[0])
    open_file(damaged);assert item()['state']=='corrupt' and item()['body']=='coût'
    assert w.call('render_resource',token=ctx['token'],url=ctx['url'],offset=0,count=64)['status']=='error'
    inline = folder/'body-image.eml'
    encoded = b'R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw=='
    inline.write_bytes(b'Subject: inline\r\nContent-Type: text/html\r\n\r\n'
                       b'<img src="data:image/gif;base64,' + encoded + b'">')
    open_file(inline)
    assert not item()['attachments']
    token = w.call('render', nid=1)['data']['token']
    image_url = f'https://mail.invalid/{token}/image/0'
    def image_resource():
        return w.call('render_resource', token=token, url=image_url, offset=0, count=64)
    resource = image_resource()['data']
    assert resource['mime'] == 'image/gif' and not resource['more']
    assert bytes.fromhex(resource['hex']) == base64.b64decode(encoded)
    assert w.call('render_close', token=token)['status'] == 'ok'
    assert image_resource()['status'] == 'error'
    groups = folder/'groups.eml'
    groups.write_bytes(
        b'From: "Team: \\"East\\", Sales" :;\r\n'
        b'To: =?UTF-8?Q?M=C3=BCller?= :;, Team: A <a@example.invalid>, b@example.invalid;\r\n'
        b'Cc: "Ops <offline>" :;\r\nSubject: offline\r\n\r\ntext')
    open_file(groups)
    assert item()['sender'] == 'Team: "East", Sales'
    assert w.call('recipients', nid=1, offset=0, count=10)['data']['rows'] == [
        dict(role='to', name='Müller', address=''),
        dict(role='to', name='A', address='a@example.invalid'),
        dict(role='to', name='', address='b@example.invalid'),
        dict(role='cc', name='Ops <offline>', address='')]
    headers=folder/'headers.eml';headers.write_bytes(b'Subject: retained\r\nTo: example@example.invalid')
    open_file(headers);assert item()['subject']=='retained' and item()['state']=='corrupt'
    bad=folder/'wrong.eml';bad.write_bytes(b'not mail')
    assert w.call('open',path=str(bad))['status']=='error'
    assert w.call('item',nid=1)['status']=='error'
    # Resolve only unique body references. A filename does not disqualify an
    # inline image, and explicit attachments stay visible even if referenced.
    named = folder/'named.eml'
    def picture(cid, disposition='inline'):
        return (b'--B\r\nContent-Type: image/png\r\nContent-ID: <' + cid.encode() +
                b'>\r\nContent-Disposition: ' + disposition.encode() +
                b'; filename="picture.png"\r\n\r\n\x89PNG\r\n\x1a\n\r\n')
    start = (b'Content-Type: multipart/related; boundary=B\r\n\r\n'
             b'--B\r\nContent-Type: text/html\r\n\r\n<img src="cid:photo%40example.invalid">')
    photo = picture('photo@example.invalid')
    named.write_bytes(start + b'\r\n' + photo + b'--B--\r\n')
    open_file(named)
    record = item()
    assert not record['attachment'] and record['attachments'][0]['hidden']
    named = folder/'ambiguous.eml'
    named.write_bytes(start + b'<img src="cid:duplicate"><img src="cid:attached">\r\n' +
                      photo + picture('unused') + picture('duplicate') * 2 +
                      picture('attached', 'attachment') + b'--B--\r\n')
    open_file(named)
    record = item()
    assert record['attachment'] and [a['hidden'] for a in record['attachments']] == [True] + [False]*4
    # A folded Content-ID can identify a non-first related root. An unnamed
    # sibling is only hidden when the reader can resolve it as an inline image.
    related = (b'Content-Type: multipart/related; boundary=B; type="text/html";\r\n'
               b' start="<root@example.invalid>"\r\n\r\n')
    def related_part(mime, cid, data):
        return (b'--B\r\nContent-Type: ' + mime + b'\r\nContent-ID:' + cid +
                b'\r\n\r\n' + data + b'\r\n')
    png = b'\x89PNG\r\n\x1a\n'
    root = related_part(b'text/html', b'\r\n\t<root@example.invalid>',
                    b'<img src="cid:valid"><img src="cid:duplicate">')
    unnamed = folder / 'unnamed.eml'
    unnamed.write_bytes(related + related_part(b'image/png', b' <unused>', png) + root +
                        related_part(b'application/pdf', b' <document>', b'%PDF') +
                        related_part(b'image/png', b' <duplicate>', png) * 2 +
                        related_part(b'image/png', b' <valid>', png) + b'--B--\r\n')
    open_file(unnamed)
    record = item()
    assert record['state'] == 'ok' and record['html_available'] and record['attachment'], record
    assert [a['hidden'] for a in record['attachments']] == [False] * 4 + [True], record
    assert [payload(i) for i in range(1, 6)] == [png, b'%PDF', png, png, png]
    # Referencing a file with an image-like name or MIME type cannot make
    # its bytes renderable. Keep unsupported data available for saving.
    mismatched = folder / 'mismatched.eml'
    mismatched.write_bytes(start + b'<img src="cid:bad"><img src="cid:png">\r\n' +
                           b'--B\r\nContent-Type: application/pdf\r\nContent-ID: <photo@example.invalid>\r\n'
                           b'Content-Disposition: inline; filename="photo.png"\r\n\r\n%PDF\r\n' +
                           related_part(b'image/png', b' <bad>', b'not an image') +
                           related_part(b'image/png', b' <png>', png) + b'--B--\r\n')
    open_file(mismatched)
    record = item()
    assert [a['hidden'] for a in record['attachments']] == [False, False, True], record
    assert [payload(i) for i in range(1, 4)] == [b'%PDF', b'not an image', png]
    # Multiple candidates for a requested root must not silently replace each other.
    duplicate_root = folder / 'duplicate-root.eml'
    duplicate_root.write_bytes(related + root +
                               related_part(b'text/html', b' <root@example.invalid>', b'other') +
                               b'--B--\r\n')
    open_file(duplicate_root)
    record = item()
    assert record['state'] == 'corrupt' and not record['html_available'], record
    assert len(record['attachments']) == 2 and all(not a['hidden'] for a in record['attachments'])
    assert payload(2) == b'other'
    no_body = folder / 'no-body.eml'
    no_body.write_bytes(b'Content-Type: multipart/related; boundary=B; type="application/pdf"\r\n\r\n'
                        + related_part(b'application/pdf', b' <document>', b'%PDF')
                        + related_part(b'image/png', b' <other>', png) + b'--B--\r\n')
    open_file(no_body)
    record = item()
    assert record['body_state'] == 'absent' and record['attachment'], record
    assert [a['hidden'] for a in record['attachments']] == [False, False]
    assert [payload(1), payload(2)] == [b'%PDF', png]
    signed=folder/'signed.eml';s=b'Subject: sig\r\nContent-Type: multipart/signed; boundary=s\r\n\r\n--s\r\nContent-Type: text/plain\r\n\r\nsigned text\r\n--s\r\nContent-Type: application/pkcs7-signature\r\n\r\nsig\r\n--s--\r\n'
    signed.write_bytes(s);open_file(signed);r=item()
    assert r['security']=='unverified' and r['body']=='signed text' and payload(1)==s
    ics=folder/'event.eml'
    ics.write_text('Subject: Invite\nContent-Type: text/calendar\n\nBEGIN:VCALENDAR\nMETHOD:REQUEST\nBEGIN:VEVENT\nSUMMARY:Test\nDTSTART:20261127T020000Z\nDTEND:20261127T030000Z\nLOCATION:Room\nEND:VEVENT\nEND:VCALENDAR\n',encoding='ascii')
    open_file(ics);r=item();assert r['item_kind']=='request' and ('location','Room') in [(x['key'],x['value']) for x in r['fields']]
    assert b'BEGIN:VCALENDAR' in payload(1)
    calendar = (b'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Test//EN\r\nMETHOD:REQUEST\r\n'
                b'BEGIN:VEVENT\r\nUID:test@example.invalid\r\nDTSTAMP:20261127T000000Z\r\n'
                b'DTSTART:20261127T020000Z\r\nSUMMARY:Team meeting\r\n'
                b'ATTENDEE;CN="Team: West";ROLE=OPT-PARTICIPANT:mailto:team@example.invalid\r\n'
                b'END:VEVENT\r\nEND:VCALENDAR\r\n')
    calendar_type = b'Content-Type: text/calendar; charset=UTF-8; method=REQUEST\r\n'
    named_invite = folder / 'named-invite.eml'
    named_invite.write_bytes(b'Subject: Invite\r\n' + calendar_type + b'Content-Disposition: inline; filename="invite.ics"\r\n\r\n' + calendar)
    open_file(named_invite)
    assert item()['item_kind'] == 'request'
    guests = w.call('recipients', nid=1, calendar_guests=True, offset=0, count=10)['data']['rows']
    assert guests == [dict(role='cc', name='Team: West', address='team@example.invalid')], guests
    attachment = calendar_type + b'Content-Disposition: attachment; filename="invite.ics"\r\n\r\n' + calendar
    text = b'Content-Type: text/plain\r\n\r\nPlease review the attachment.'
    cms = (b'Content-Type: application/pkcs7-mime; name=sealed.p7m\r\n'
           b'Content-Disposition: attachment; filename=sealed.p7m\r\n\r\nunknown CMS')
    protected = folder / 'protected.eml'
    protected.write_bytes(cms)
    open_file(protected)
    assert item()['security'] == 'protected'
    for order, parts in enumerate(((text, cms), (cms, text))):
        mixed = folder / f'mixed-cms-{order}.eml'
        mixed.write_bytes(b'Subject: Mail\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n'
                          + b''.join(b'--b\r\n' + part + b'\r\n' for part in parts) + b'--b--\r\n')
        open_file(mixed)
        record = item()
        assert not record.get('security') and record['state'] == 'ok', record
        assert record['body'] == 'Please review the attachment.' and payload(1) == b'unknown CMS'
    for order, parts in enumerate(((text, attachment), (attachment, text))):
        mixed = folder / ('mixed-%d.eml' % order)
        mixed.write_bytes(b'Subject: Mail\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n'
                          + b''.join(b'--b\r\n' + p + b'\r\n' for p in parts) + b'--b--\r\n')
        open_file(mixed)
        record = item()
        assert not record.get('item_kind') and record['state'] == 'ok' and record['body'] == 'Please review the attachment.'
        assert [a['name'] for a in record['attachments']] == ['invite.ics'] and payload(1) == calendar
    # Last file is nonempty and spans both QP token/index and wire chunk boundaries.
    plain = bytes(range(256)) * 513
    start = b'Subject: many\r\nContent-Type: multipart/mixed; boundary=B\r\n\r\n'
    header = b'--B\r\nContent-Disposition: attachment; filename="a.bin"\r\n'
    many = start + (header + b'\r\nx\r\n') * 249 + header + b'Content-Transfer-Encoding: quoted-printable\r\n\r\n'
    # Encode CR/LF explicitly; literal line endings otherwise carry transport semantics.
    encoded = b'=\r\n'.join(b''.join(b'=%02X' % x for x in plain[i:i+47]) for i in range(0,len(plain),47))
    assert quopri.decodestring(encoded) == plain
    many += encoded + b'\r\n'
    for extra in (False,True):
        target = folder/f'count-{extra}.eml'
        target.write_bytes(many + ((header+b'\r\nextra\r\n') if extra else b'') + b'--B--\r\n')
        open_file(target)
        rows = item()
        assert len(rows['attachments'])==250 and rows['attachments_state']==('truncated' if extra else 'ok')
        got=bytearray()
        while len(got)<len(plain):
            d=w.call('attachment_chunk',nid=1,attachment=250,offset=len(got))['data']
            assert d['total']==len(plain) and d['hex']
            got.extend(bytes.fromhex(d['hex']))
        assert got==plain
    # An unlisted last part can reuse a CID. The readable HTML and all 250
    # metadata rows survive, but a renderer cannot establish a unique image.
    ambiguous=folder/'many-inline.eml'
    inline=(b'--B\r\nContent-Type: image/png\r\nContent-ID: <p>\r\n'
            b'Content-Transfer-Encoding: base64\r\n\r\niVBORw0KGgo=\r\n')
    ambiguous.write_bytes(start+b'--B\r\nContent-Type: text/html\r\n\r\n<img src="cid:p">\r\n'
                          +inline+(header+b'\r\nx\r\n')*249+inline+b'--B--\r\n')
    open_file(ambiguous);assert item()['attachments_state']=='truncated'
    ctx=w.call('render',nid=1)['data']
    assert w.call('render_resource',token=ctx['token'],url=f"https://mail.invalid/{ctx['token']}/image/0",
                  offset=0,count=64)['status']=='error'
    assert p.read_bytes()==raw

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as d:check(sys.argv[1],Path(d))
