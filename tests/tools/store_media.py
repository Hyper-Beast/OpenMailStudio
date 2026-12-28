"""Generate fictional localized mailboxes, never using a profile or source mailbox.

Usage (Python with Pillow): store_media.py STORE_MEDIA_FIXTURE_EXE NEW_DIRECTORY CLI_FIXTURE_BUILDER
"""
import csv
import json
from pathlib import Path
import struct
import subprocess
import sys
import zlib
from PIL import Image, ImageDraw


def attachment_files(work, subjects):
    """Small, valid files in common formats, generated entirely from demo copy."""
    for index, subject in enumerate(subjects):
        folder = work / 'attachments' / str(index)
        folder.mkdir(parents=True)
        safe = ''.join('_' if c in '<>:"/\\|?*' else c for c in subject)
        (folder / (safe + '.txt')).write_text(subject + '\nAtlas · demo\n', encoding='utf8')
        # The same illustration intentionally occurs in two messages for duplicate-saving demos.
        if index % 3 == 0:
            (folder / (safe + '.png')).write_bytes((work / 'Panorama.png').read_bytes())
        else:
            with (folder / (safe + '.csv')).open('w', encoding='utf-8-sig', newline='') as f:
                csv.writer(f).writerows([['Atlas', '2026'], [subject, index + 1]])
        # A complete minimal PDF with an ASCII demo label.
        chunks = [b'%PDF-1.4\n']
        stream = b'BT /F1 24 Tf 72 720 Td (Atlas - Field guide 2026) Tj ET'
        objects = [b'<< /Type /Catalog /Pages 2 0 R >>',
                   b'<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
                   b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>',
                   b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>',
                   b'<< /Length ' + str(len(stream)).encode() + b' >>\nstream\n' + stream + b'\nendstream']
        offsets = [0]
        for n, obj in enumerate(objects, 1):
            offsets.append(sum(map(len, chunks)))
            chunks.append(str(n).encode() + b' 0 obj\n' + obj + b'\nendobj\n')
        start = sum(map(len, chunks))
        chunks.append(b'xref\n0 6\n0000000000 65535 f \n' + b''.join(
            f'{o:010d} 00000 n \n'.encode() for o in offsets[1:]) +
            f'trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n{start}\n%%EOF\n'.encode())
        (folder / (safe + '.pdf')).write_bytes(b''.join(chunks))


def panorama(path):
    # Original flat illustration of a lighthouse, a distant headland and tidal pools.
    image = Image.new("RGB", (1440, 324), "#f6dfae")
    d = ImageDraw.Draw(image)
    d.ellipse((942, 32, 1052, 142), fill="#e7a451")
    d.polygon([(0, 151), (180, 85), (294, 130), (441, 62), (649, 142), (870, 108),
               (1038, 154), (1272, 95), (1440, 133), (1440, 249), (0, 249)], fill="#89aaa4")
    d.polygon([(0, 163), (210, 149), (410, 165), (621, 141), (850, 159),
               (1110, 142), (1440, 155), (1440, 324), (0, 324)], fill="#3a8188")
    d.polygon([(0, 172), (155, 150), (266, 161), (352, 193), (458, 213),
               (300, 226), (191, 256), (0, 263)], fill="#314e58")
    d.polygon([(146, 155), (155, 80), (174, 80), (184, 155)], fill="#fff3d6")
    d.polygon([(152, 105), (177, 105), (179, 120), (150, 120)], fill="#ce7754")
    d.rectangle((154, 71, 175, 81), fill="#3b5158")
    d.polygon([(148, 71), (165, 59), (181, 71)], fill="#a7523c")
    for x, y, n in [(496, 183, 94), (712, 215, 133), (937, 193, 74), (269, 266, 155),
                    (1031, 251, 199), (110, 290, 118), (593, 279, 246), (1236, 178, 76)]:
        d.rounded_rectangle((x, y, x+n, y+3), radius=2, fill="#a9d0c2")
    d.polygon([(0, 317), (173, 295), (381, 305), (504, 324), (0, 324)], fill="#bb8563")
    d.polygon([(1440, 226), (1310, 252), (1233, 273), (1088, 290), (976, 324),
               (1440, 324)], fill="#1d5057")
    image.resize((720, 162), Image.Resampling.LANCZOS).save(path)


def build(builder, root, recovery_builder):
    root.mkdir(parents=True, exist_ok=False)
    copy = json.loads(Path(__file__).with_name("store_media_copy.json").read_text(encoding="utf8"))
    route = json.loads(Path(__file__).with_name("store_media_route.json").read_text(encoding="utf8"))
    for lang, labels in copy.items():
        work = root / lang
        work.mkdir()
        folder, team, subject, heading, intro, series, study, where, color, a, b, c, d, follow, *subjects = labels
        panorama(work / "Panorama.png")
        with (work / "Atlas.csv").open("w", encoding="utf-8-sig", newline="") as f:
            csv.writer(f).writerows([(where, color), (a, b), (c, d)])
        doc = f'''<!doctype html><html lang="{lang}"><head><meta charset="utf-8"></head>
<body style="font-family:Segoe UI,sans-serif;color:#233f48">
<p style="color:#286966;font-size:13px"><b style="font-family:Consolas,monospace">ATLAS &nbsp; / &nbsp; 07</b> &nbsp;·&nbsp; {series}</p>
<h2 style="font-family:Georgia,serif;font-size:25px;color:#183f4b">{heading}</h2>
<p>{intro}</p><p><img width="540" height="122" src="cid:panorama@atlas.example" alt="{heading}"></p>
<p><b>{study}</b></p><table cellpadding="5" cellspacing="0" border="1" style="border-collapse:collapse;border-color:#afc8c4">
<tr bgcolor="#e4eeea"><th>{where}</th><th>{color}</th></tr><tr><td>{a}</td><td>{b}</td></tr><tr><td>{c}</td><td>{d}</td></tr></table>
<p><i>{follow}</i></p></body></html>'''
        plain = [heading, intro, study, follow]
        if lang == 'en':
            question = 'Could you send the revised cover and color notes before we sign off on the proofs?'
            quote = 'On Thu, Mar 26, 2026, Sol Marin <studio3@atlas.example> wrote:'
            doc = f'''<!doctype html><html lang="en"><head><meta charset="utf-8"></head>
<body style="font:16px Segoe UI, sans-serif;color:#223a48">
<p>Hi Sol,</p>
<p>{intro} <b>{follow}</b></p>
<div style="font: bold 13px Consolas, monospace;color:#14736f;letter-spacing:2px">COASTAL ATLAS &nbsp; / &nbsp; FIELD GUIDE &nbsp; 07</div>
<h2 style="font:bold 29px Georgia,serif;margin:6px 0 12px;color:#193e4b">{heading}</h2>
<img width="720" height="162" src="cid:panorama@atlas.example" alt="Lighthouse over the tide pools">
<table width="720" cellpadding="7" cellspacing="0" style="border-collapse:collapse;margin-top:10px;text-align:left">
<tr bgcolor="#214b58" style="color:white"><th align="left">{where}</th><th align="left">{color}</th><th align="left">Ink reference</th><th align="left">Proof</th></tr>
<tr bgcolor="#fbf3e6"><td><b>{a}</b></td><td>{b}</td><td style="font-family:Consolas;color:#905021">#E7A451</td><td>Revised</td></tr>
<tr bgcolor="#e6f3f1"><td><b>{c}</b></td><td>{d}</td><td style="font-family:Consolas;color:#126463">#3A8188</td><td>Approved</td></tr></table>
<p><i>Thanks,</i><br><b style="font-family:Georgia;color:#186b70">Mira Vale</b> &nbsp;·&nbsp; Atlas Studio</p>
<blockquote style="margin:0;padding:4px 14px;border-left:3px solid #6593b6;color:#536477">
<b>On Thu, Mar 26, 2026, Sol Marin &lt;studio3@atlas.example&gt; wrote:</b><br>
<i>{question}</i></blockquote></body></html>'''
            plain = ['Hi Sol,', intro, follow, heading, f'{a} · {b} · #E7A451 · Revised',
                     f'{c} · {d} · #3A8188 · Approved', 'Thanks,', 'Mira Vale · Atlas Studio', quote, question]
        (work / "body.html").write_text(doc, encoding="utf8")
        (work / "body.utf16").write_bytes(('\r\n'.join(plain)).encode('utf-16le'))
        (work / "map.utf16").write_bytes((route[lang]+'\r\n\r\nNoa Lin\r\nAtlas').encode('utf-16le'))
        attachment_files(work, subjects)
        pst = work / "Atlas.pst"
        subprocess.run([builder, work, pst, folder, team, subject, *subjects], check=True)
        # Same synthetic Unicode 512-byte SO control as workspace_baseline_inputs.py.
        buf = bytearray(pst.read_bytes())
        assert buf[8:10] == b'SM'
        buf[8:10] = b'SO'
        for offset, end in ((4, 479), (524, 524)):
            struct.pack_into('<I', buf, offset, zlib.crc32(buf[8:end], 0xffffffff) ^ 0xffffffff)
        (work / "Atlas.ost").write_bytes(buf)
        # A second, distinct mailbox for multi-mailbox search and PDF captures.
        survey = work / 'survey'
        survey.mkdir()
        for name in ('body.html', 'body.utf16', 'map.utf16', 'Panorama.png', 'Atlas.csv'):
            (survey / name).write_bytes((work / name).read_bytes())
        notes = [study, a, b, c, d, series]
        attachment_files(survey, notes)
        subprocess.run([builder, survey, work / 'Survey.pst', series, team, heading, *notes], check=True)
    # Only damage the index reference of this generated fixture; the builder
    # already supplies one unreadable message among its 22 synthetic messages.
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from pst_recovery_test import header
    damaged = root / 'Atlas-Archive.pst'
    subprocess.run([recovery_builder, damaged, '--recovery-bad', '22'], check=True)
    with damaged.open('r+b') as f:
        prefix = bytearray(f.read(564))
        struct.pack_into('<Q', prefix, 0xe0, 512)
        header(prefix)
        f.seek(0)
        f.write(prefix)


if __name__ == '__main__':
    build(*(Path(a).resolve() for a in sys.argv[1:]))
