"""Independent MIME and CFB content checks on --msg-edges desktop outputs (requires olefile).

Input is the evidence directory from desktop-mail-save.mjs, never live mailbox data.
"""
from collections import Counter
from email import policy
from email.parser import BytesParser
from pathlib import Path
import hashlib
import struct
import sys
import olefile


def verify(folder):
    for i in (1, 10, 11, 31, 45):
        stem = 'case' + str(i)
        m = BytesParser(policy=policy.default).parsebytes((folder / (stem+'.eml')).read_bytes())
        assert all(not p.defects for p in m.walk())
        with olefile.OleFileIO(str(folder / (stem+'.msg'))) as f:
            def prop(tag, parent=()):
                return f.openstream([*parent, '__substg1.0_'+tag]).read()
            def text(tag, parent=()):
                return prop(tag,parent).decode('utf-16-le').rstrip('\0')
            def dirs(prefix):
                return sorted(p for p in f.listdir(streams=False,storages=True) if len(p)==1 and p[0].startswith(prefix))
            subject = 'Edge 😀𠀀' if i==31 else '同名邮件 — Synthetic mail'
            assert text('0037001F') == str(m['Subject']) == subject
            assert text('0C1A001F') == m['From'].addresses[0].display_name == '合成寄件人'
            assert text('5D01001F') == m['From'].addresses[0].addr_spec == 'sender@example.invalid'
            recipients=dirs('__recip_version1.0_')
            assert len(recipients)==3
            for idx, (role, path) in enumerate(zip(('To','Cc','Bcc'),recipients),1):
                assert text('39FE001F',path)==m[role].addresses[0].addr_spec==role.lower()+'@example.invalid'
                fields=f.openstream(path+['__properties_version1.0']).read()
                assert any(struct.unpack_from('<I',fields,k)[0]==0x0c150003 and
                           struct.unpack_from('<I',fields,k+8)[0]==idx for k in range(8,len(fields),16))
            attachments=dirs('__attach_version1.0_')
            if i==11:
                packed=prop('10090102');assert len(packed)>=16
                rtf=next(p for p in m.walk() if p.get_content_type()=='application/rtf')
                assert b'rtf' in rtf.get_payload(decode=True)
                assert len(attachments)==1
                assert text('1000001F',attachments[0]+['__substg1.0_3701000D'])=='nested'
                child=next(p for p in m.walk() if p.get_content_type()=='message/rfc822').get_payload()[0]
                assert child.get_content()=='nested'
            else:
                body=m.get_body(preferencelist=('html','plain'))
                if i in (1,10):
                    html=prop('10130102') if f.exists('__substg1.0_10130102') else text('1013001F').encode()
                    ref=b'<p>HTML</p>' if i==1 else b'cid:picture@example.invalid'
                    assert ref in html and ref.decode() in body.get_content()
                    if i==10:
                        assert text('1000001F').splitlines()==m.get_body(('plain',)).get_content().splitlines()==['纯文本','第二行']
                else:
                    assert text('1000001F')==body.get_content()=='Synthetic body '+str(i)
                expected=[b'Z'*12000] if i in (1,45) else [b'\x89PNG\r\n\x1a\n\x00\x01\x02\x03']*2
                if i==31:
                    sizes=[4095,4096,4097,8<<20]+[17+n for n in range(4,36)]
                    expected=[bytes((j*13+(j>>8)+n)&255 for j in range(size)) for n,size in enumerate(sizes)]
                    names=Counter(text('3707001F',p) for p in attachments)
                    assert sorted(names.values())==[1,35]
                def hashes(content):
                    return Counter(hashlib.sha256(b).digest() for b in content)
                parts=[p.get_payload(decode=True) for p in m.walk()
                       if p.get_content_maintype() in ('image','application') and p.get_filename()]
                assert hashes(parts)==hashes(expected)==hashes(prop('37010102',p) for p in attachments)
        print(stem,'MIME/CFB fields, bodies and attachment checks passed')


def verify_ordinary(folder):
    # The source has a single UTF-16 terminator on its IPM.Note class.
    m = BytesParser(policy=policy.default).parsebytes((folder / 'case0.eml').read_bytes())
    assert all(not part.defects for part in m.walk())
    with olefile.OleFileIO(str(folder / 'case0.msg'), raise_defects=olefile.DEFECT_INCORRECT) as f:
        def text(tag):
            return f.openstream('__substg1.0_' + tag).read().decode('utf-16-le').rstrip('\0')
        assert text('001A001F') == 'IPM.Note'
        assert text('0037001F') == str(m['Subject']) == '同名邮件 — Synthetic mail'
        assert text('1000001F') == m.get_body(('plain',)).get_content() == 'Synthetic body 0'
    print('case0 ordinary MIME/CFB class, subject and body passed')


if __name__=='__main__':
    verify(Path(sys.argv[1]))
    if '--with-ordinary' in sys.argv[2:]:
        verify_ordinary(Path(sys.argv[1]))
