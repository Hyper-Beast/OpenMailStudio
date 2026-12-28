"""Run the real native session up to the OS file association boundary."""
from pathlib import Path
from email.message import EmailMessage
from email.policy import SMTP
import subprocess
import sys
import tempfile
from center_fixture import Worker, make, ok

with tempfile.TemporaryDirectory() as root:
    for marker in 'AB':
        path = Path(root) / 'same.pst'
        subprocess.run([sys.argv[2], path, '--center', marker], check=True)
        subprocess.run([sys.argv[1], '--test-preview', path, marker], check=True)
        path.unlink()

    archive = make(Path(root), sys.argv[2], 'embedded')
    worker = Worker(sys.argv[3])
    try:
        ok(worker, 'hello')
        ok(worker, 'open', path=str(archive))
        folder = next(f for f in ok(worker,'folders',offset=0,count=64)['folders'] if f['normal'])
        rows = ok(worker,'page',nid=folder['nid'],offset=0,count=64,associated=False)['items']
        nid = next(r['nid'] for r in rows if r['subject']=='Outer private')
        embedded = next(a for a in ok(worker, 'item', nid=nid)['attachments'] if a['method'] == 5)
        msg = bytearray()
        while True:
            chunk = ok(worker, 'attachment_chunk', nid=nid, attachment=embedded['nid'], offset=len(msg))
            msg.extend(bytes.fromhex(chunk['hex']))
            if not chunk['more']:
                break
    finally:
        worker.close()
    subprocess.run([sys.argv[1], '--test-embedded', archive, str(nid)], check=True)
    subprocess.run([sys.argv[1], '--test-preview', archive, 'M'], check=True)

    # Forwarded messages stored as ordinary file bytes must also bypass the shell.
    inner = EmailMessage(policy=SMTP)
    inner['Subject'] = 'Inside only'
    inner.set_content('Forwarded text')
    for name, payload in [('note.MsG', bytes(msg)), ('note.EML', inner.as_bytes())]:
        outer = EmailMessage(policy=SMTP)
        outer['Subject'] = 'Forwarded file'
        outer.set_content('See attached')
        outer.add_attachment(payload, maintype='application', subtype='octet-stream', filename=name)
        forwarded = Path(root) / 'forwarded.eml'
        forwarded.write_bytes(outer.as_bytes())
        subprocess.run([sys.argv[1], '--test-embedded', forwarded, '1'], check=True)

    mail = EmailMessage(policy=SMTP)
    mail['Subject'] = 'PDF test'
    mail.set_content('Body')
    for payload in (bytes(range(256)) * 257, b'second file'):
        mail.add_attachment(payload, maintype='application', subtype='octet-stream', filename='test.bin')
    eml = Path(root) / 'sample.eml'
    pdf = Path(root) / 'sample.pdf'
    eml.write_bytes(mail.as_bytes())
    subprocess.run([sys.argv[1], '--test-pdf', eml, pdf], check=True)
    data = pdf.read_bytes()
    assert data.startswith(b'%PDF-') and b'/EmbeddedFiles' in data
    assert data.count(b'/Subtype /FileAttachment') == 2
    assert b'/PageMode /UseAttachments' in data and b'https://mail.invalid/pdf-attachment/' not in data
    assert bytes(range(256)) * 257 in data and b'second file' in data
