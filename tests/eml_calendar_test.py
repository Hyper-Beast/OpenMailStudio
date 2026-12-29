"""Independent RFC MIME parsing and synthetic iCalendar field/escaping checks."""
import argparse
import base64
import datetime
import email.parser
import email.policy
import pathlib
import re
import subprocess
import tempfile


def calendar(path,primary=True):
    message=email.parser.BytesParser(policy=email.policy.default).parsebytes(path.read_bytes())
    parts=[p for p in message.walk() if p.get_content_type()=='text/calendar']
    part,=parts
    for p in message.walk():
        assert not p.defects
        assert all(not getattr(h,'defects',[]) for h in p.values())
    assert part.get_content_charset()=='utf-8'
    raw=base64.b64decode(''.join(part.get_payload().split()),validate=True)
    assert max(map(len,raw.split(b'\r\n')))<=75
    text=re.sub(rb'\r\n[ \t]',b'',raw).decode('utf-8')
    assert text.startswith('BEGIN:VCALENDAR\r\n') and text.endswith('END:VCALENDAR\r\n')
    fields={}
    for line in text.split('\r\n'):
        if not line:continue
        # A content-line colon can occur inside quoted TZID/CN parameters.
        tokens=re.split(r':(?=(?:[^\"]*\"[^\"]*\")*[^\"]*$)',line,maxsplit=1)
        assert len(tokens)==2
        key,value=tokens
        fields.setdefault(key,[]).append(value)
    assert fields['VERSION']==['2.0']
    assert fields['METHOD']==[part.get_param('method').upper()]
    assert fields['UID']==['synthetic-uid']
    assert fields['SEQUENCE']==['0']
    assert fields['SUMMARY']==['unit']
    assert fields['LOCATION']==[r'Room\, A\; B']
    assert fields['DESCRIPTION']==['body']
    assert fields['ORGANIZER;CN="Organizer ^^ ^\'A^\'"']==['mailto:organizer@example.invalid']
    if primary:
        attendee=next(k for k in fields if k.startswith('ATTENDEE;'))
        assert ';ROLE=REQ-PARTICIPANT;' in attendee and ';PARTSTAT=NEEDS-ACTION;' in attendee and ';RSVP=TRUE;' in attendee
        assert fields[attendee]==['mailto:attendee@example.invalid']
    return fields


def main():
    parser=argparse.ArgumentParser();parser.add_argument('--unit',required=True);args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='openmailstudio-calendar-') as folder:
        subprocess.run([args.unit,folder],check=True)
        root=pathlib.Path(folder)
        cleaned=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'cleaned-headers.eml').read_bytes())
        assert all(not p.defects for p in cleaned.walk())
        assert cleaned['Subject']=='Report 中文' and 'Bcc' not in cleaned
        sender,=cleaned['From'].addresses
        recipient,=cleaned['To'].addresses
        assert (sender.display_name,sender.addr_spec)==('Eve Bcc: test','sender@example.invalid')
        assert (recipient.display_name,recipient.addr_spec)==('Bob Smith','bob@example.invalid')
        file,=cleaned.iter_attachments()
        assert file.get_filename()=='a_b.txt' and file.get_payload(decode=True)==b'B'
        roster=calendar(root/'roster-request.eml',False)
        attendees={values[0]:key for key,values in roster.items() if key.startswith('ATTENDEE;')}
        assert len(attendees)==3 and 'mailto:removed@example.invalid' not in attendees
        assert ';ROLE=OPT-PARTICIPANT;' in attendees['mailto:attendee@example.invalid'] and ';PARTSTAT=ACCEPTED;' in attendees['mailto:attendee@example.invalid']
        assert ';CN="Calendar Alias"' in attendees['mailto:attendee@example.invalid']
        assert ';CN="参会者"' in attendees['mailto:other@example.invalid']
        assert ';PARTSTAT=TENTATIVE;' in attendees['mailto:optional@example.invalid']
        assert base64.b64decode(roster['X-OPENMAILSTUDIO-UNSENDABLE-RECIPIENTS-BASE64'][0],validate=True)==(root/'roster-source.bin').read_bytes()
        envelope=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'roster-request.eml').read_bytes())
        assert [a.addr_spec for a in envelope['To'].addresses]==['attendee@example.invalid']
        plain_rtf=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'plain-rtf-only.eml').read_bytes())
        assert plain_rtf.get_body(preferencelist=('plain',)).get_content()=='Synthetic body'
        assert [p.get_content_type() for p in plain_rtf.get_payload()]==['text/plain','application/rtf']
        assert plain_rtf.get_payload()[1].get_payload(decode=True)==b'{\\rtf1\\ansi Synthetic body}'
        paragraphs=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'paragraph-rtf-only.eml').read_bytes())
        assert paragraphs.get_body(preferencelist=('plain',)).get_content()=='\r\nA\r\n\r\nB\tC\u4e2d\r\n'
        cancellation=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'empty-fromtext-cancel.eml').read_bytes())
        plain,rtf,calendar_part=cancellation.get_payload()
        assert plain.get_content_type()=='text/plain' and plain.get_payload(decode=True)==b''
        assert rtf.get_content_type()=='application/rtf' and rtf.get_payload(decode=True)==(
            br'{\rtf1\ansi\fbidis\ansicpg1252\deff0\deftab720\fromtext'
            br'{\fonttbl{\f0\fnil\fcharset0 Arial;}}{\*\bkmkstart Marker}\pard\plain\f0 }')
        assert calendar_part.get_content_type()=='text/calendar' and calendar_part.get_param('method').upper()=='CANCEL'
        fromtext=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'fromtext-message.eml').read_bytes())
        assert fromtext.get_body(preferencelist=('plain',)).get_content()=='A\r\n\u00e9'
        restored=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'html-rtf-only.eml').read_bytes())
        assert restored.get_content_type()=='multipart/alternative'
        original,standard=restored.get_payload()
        assert original.get_content_type()=='application/rtf'
        assert original.get_payload(decode=True)==(b'{\\rtf1\\ansi\\ansicpg1252\\fromhtml1 {\\*\\htmltag <html><head>'
            b'<meta charset="windows-1252"></head><body><p>caf\\\'e9 &amp; tea</p></body></html>}}')
        assert standard.get_content_type()=='text/html' and standard.get_content_charset()=='utf-8'
        assert standard.get_content()=='<html><head><meta charset="utf-8"></head><body><p>caf\u00e9 &amp; tea</p></body></html>'
        assert all(not p.defects for p in restored.walk())
        symbol=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'symbol-html-rtf-only.eml').read_bytes())
        assert symbol.get_body(preferencelist=('html',)).get_content()=='<html><body><span style="font-family:Symbol">\u00b7</span></body></html>'
        assert next(p for p in symbol.walk() if p.get_content_type()=='application/rtf').get_payload(decode=True).count(b"\\'b7")==1
        wing=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'wingdings-html-rtf.eml').read_bytes())
        wing_html=wing.get_body(preferencelist=('html',))
        assert wing_html is not None, 'missing HTML alternative for Wingdings source characters'
        assert wing_html.get_content()=='<span style="font-family:Wingdings">l\u00e0</span>'
        assert next(p for p in wing.walk() if p.get_content_type()=='application/rtf').get_payload(decode=True)==(
            br'{\rtf1\ansi\ansicpg936\fromhtml1\deff0{\fonttbl{\f0\fcharset134 Arial;}{\f1\fcharset2 Wingdings;}}'
            br'{\*\htmltag <span style="font-family:Wingdings">}\htmlrtf\f1\htmlrtf0 l' + b"\\'e0" + br'{\*\htmltag </span>}}')
        mixed=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'mixed-font-charset.eml').read_bytes())
        assert mixed.get_body(preferencelist=('html',)).get_content()=='<html><body>G\u00f6tt\u00a0\u00a0\u4e2d\u4e2d</body></html>'
        ansi_plain=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'ansi-font-plain.eml').read_bytes())
        assert ansi_plain.get_body(preferencelist=('plain',)).get_content()=='caf\u00e9'
        assert not any(p.get_content_type()=='application/ms-tnef' for p in ansi_plain.walk())
        opaque=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'opaque-rtf-only.eml').read_bytes())
        rtf,tnef=opaque.get_payload()
        source_rtf=b'{\\rtf1\\ansi A\\unsupported42 B}'
        assert rtf.get_content_type()=='application/rtf' and rtf.get_payload(decode=True)==source_rtf
        assert tnef.get_content_type()=='application/ms-tnef' and tnef.get_filename() is None
        # Independent MS-OXTNEF decoder: framing/checksums, four-property allowlist,
        # binary cardinality/padding and exact original MS-OXRTFCP MELA bytes.
        import struct
        data=tnef.get_payload(decode=True)
        assert struct.unpack_from('<IH',data)==(0x223e9f78,1)
        at=6;attributes={}
        while at<len(data):
            level,tag,size=struct.unpack_from('<BII',data,at);at+=9
            payload=data[at:at+size];at+=size
            checksum,=struct.unpack_from('<H',data,at);at+=2
            assert level==1 and tag not in attributes and len(payload)==size and sum(payload)%65536==checksum
            attributes[tag]=payload
        assert at==len(data) and set(attributes)=={0x89006,0x69007,0x78008,0x69003}
        assert attributes[0x89006]==bytes.fromhex('00000100')
        assert struct.unpack('<II',attributes[0x69007])==(1252,0)
        assert attributes[0x78008]==b'IPM.Note\0'
        props=attributes[0x69003];count,=struct.unpack_from('<I',props);assert count==4
        at=4;values={}
        for _ in range(count):
            tag,=struct.unpack_from('<I',props,at);at+=4
            assert tag not in values
            if tag==0x10090102:
                cardinality,size=struct.unpack_from('<II',props,at);at+=8
                assert cardinality==1
            else:
                assert tag in (0x0e1f000b,0x10160003,0x3ffd0003)
                size=2 if tag==0x0e1f000b else 4
            values[tag]=props[at:at+size];at+=size
            padding=(-size)%4;assert props[at:at+padding]==b'\0'*padding;at+=padding
        assert at==len(props)
        packed=values[0x10090102]
        assert struct.unpack_from('<IIII',packed)==(len(source_rtf)+12,len(source_rtf),0x414c454d,0)
        assert packed[16:]==source_rtf
        assert int.from_bytes(values[0x0e1f000b],'little')==1 and int.from_bytes(values[0x10160003],'little')==2
        inline=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'inline-duplicate.eml').read_bytes())
        images=[p for p in inline.walk() if p.get_content_type()=='image/png'];image,=images
        assert image.get_content_disposition()=='inline'
        assert image.get_payload(decode=True)==bytes([137,80,78,71,13,10,26,10,0,0,0,0])
        import json
        alias=json.loads(str(image['X-OPENMAILSTUDIO-Inline-Resource-Alias']))
        assert alias['cid']=='synthetic-image-001' and alias['name']=='synthetic.png'
        assert alias['content_type']=='application/octet-stream'
        assert str(image['X-OPENMAILSTUDIO-Original-Content-Type'])=='application/octet-stream'
        signed_bytes=(root/'signed.eml').read_bytes()
        signed=email.parser.BytesParser(policy=email.policy.default).parsebytes(signed_bytes)
        assert signed.get_content_type()=='multipart/signed'
        assert signed.get_param('protocol')=='application/pkcs7-signature'
        assert signed.get_param('micalg')=='sha-256'
        assert len(signed.get_payload())==2
        assert signed.get_payload()[0].get_payload(decode=True)==b'Signed body'
        assert signed.get_payload()[1].get_payload(decode=True)==bytes([1,2,3])
        assert signed_bytes.endswith(b'--signed-boundary--\r\n')
        assert all(not p.defects for p in signed.walk())
        report=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'report.eml').read_bytes())
        assert report.get_content_type()=='multipart/report' and report.get_param('report-type')=='delivery-status'
        human,dsn=report.get_payload()
        assert human.get_content()=='body'
        assert dsn.get_content_type()=='message/delivery-status' and dsn['Content-Transfer-Encoding']=='7bit'
        source,recipient=dsn.get_payload()
        assert str(source['Reporting-MTA'])=='dns; synthetic.example.invalid'
        assert str(recipient['Final-Recipient'])=='rfc822; failed@example.invalid'
        assert str(recipient['Action'])=='failed' and str(recipient['Status'])=='5.1.0'
        assert all(not p.defects and all(not getattr(h,'defects',[]) for h in p.values()) for p in report.walk())
        protected=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/'protected.eml').read_bytes())
        assert protected.get_content_type()=='multipart/mixed' and str(protected['Content-Class'])=='rpmsg.message'
        container,=protected.get_payload()
        assert container.get_content_type()=='application/x-microsoft-rpmsg-message'
        assert container.get_filename()=='message.rpmsg' and str(container['Content-ID'])=='<protected@example.invalid>'
        assert container.get_payload(decode=True)==bytes.fromhex('76e80460c411e386a00f0000010000000100000042')
        assert str(protected['X-OPENMAILSTUDIO-Export-Notice'])=='eml_export.protected_content'
        for name in ['weekly','weekly-changed']:
            recurring=email.parser.BytesParser(policy=email.policy.default).parsebytes((root/(name+'.eml')).read_bytes())
            part,=[p for p in recurring.walk() if p.get_content_type()=='text/calendar']
            raw=part.get_payload(decode=True);assert max(map(len,raw.split(b'\r\n')))<=75
            unfolded=re.sub(rb'\r\n[ \t]',b'',raw).decode('utf-8')
            events=unfolded.split('BEGIN:VEVENT\r\n')[1:];assert len(events)==2
            master,changed=events
            assert 'RRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TH;WKST=MO;UNTIL=20270429T020000Z\r\n' in master
            assert re.search(r'EXDATE;TZID="[^"]+":20261224T100000\r\n',master)
            assert master.count('EXDATE;')==1 and 'BEGIN:VALARM\r\n' in master
            assert re.search(r'DTSTART;TZID="[^"]+":20261126T100000\r\n',master)
            assert re.search(r'DTEND;TZID="[^"]+":20261126T113000\r\n',master)
            assert 'RRULE:' not in changed and 'EXDATE;' not in changed
            assert re.search(r'RECURRENCE-ID;TZID="[^"]+":20261210T100000\r\n',changed)
            assert re.search(r'DTSTART;TZID="[^"]+":20261210T110000\r\n',changed)
            assert re.search(r'DTEND;TZID="[^"]+":20261210T123000\r\n',changed)
            assert all('UID:synthetic-uid\r\n' in event and 'mailto:attendee@example.invalid' in event for event in events)
            if name=='weekly':assert 'BEGIN:VALARM\r\n' not in changed and 'DESCRIPTION:body\r\n' in changed
            else:
                assert 'LOCATION:R\r\n' in changed and 'TRANSP:OPAQUE\r\n' in changed
                assert 'DESCRIPTION:body\r\n' not in changed and 'DESCRIPTION:Reminder\r\n' in changed
                assert 'X-OPENMAILSTUDIO-EXCEPTION-BODY-UNAVAILABLE:TRUE\r\n' in changed
            assert all(not p.defects and all(not getattr(h,'defects',[]) for h in p.values()) for p in recurring.walk())
        request=calendar(root/'request.eml')
        resolved=calendar(root/'resolved.eml')
        assert resolved['ORGANIZER;CN="Organizer ^^ ^\'A^\'"']==['mailto:organizer@example.invalid']
        assert request['METHOD']==['REQUEST'] and 'STATUS' not in request
        assert request['DTSTART']==['20220618T042640Z']
        canceled=calendar(root/'cancel.eml')
        assert canceled['METHOD']==['CANCEL'] and canceled['STATUS']==['CANCELLED']
        instance=calendar(root/'instance.eml')
        assert 'VTIMEZONE' in instance['BEGIN']
        assert instance['TZOFFSETFROM']==['+0800'] and instance['TZOFFSETTO']==['+0800']
        tzid,=instance['TZID']
        assert instance['RECURRENCE-ID;TZID="'+tzid+'"']==['20261128T090000']
        start,=instance['DTSTART;TZID="'+tzid+'"']
        local=datetime.datetime.strptime(start,'%Y%m%dT%H%M%S')
        assert (local-datetime.timedelta(hours=8)).strftime('%Y%m%dT%H%M%SZ')==request['DTSTART'][0]
    print('synthetic request/cancel/instance MIME and calendar content verified')


if __name__=='__main__':main()
