"""Build a local Store import folder and matching website images from real captures.

Usage, with Pillow installed
    python tests/tools/store_listing.py SOURCE_CSV CAPTURES FIXTURES NEW_DELIVERY
"""
import csv
from hashlib import sha256
import json
from pathlib import Path
import shutil
import sys
import zipfile
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
TAGS = {'en': 'en-US', 'zh-Hans': 'zh-CN', 'zh-Hant': 'zh-TW', 'ja': 'ja-JP',
        'fr': 'fr-FR', 'it': 'it-IT', 'es': 'es-ES', 'de': 'de-DE', 'ko': 'ko-KR', 'pt-BR': 'pt-BR'}
SHOTS = ['01-home.png', '08-attachments.png', '09-attachment-search.png', '10-attachment-save.png',
         '02-message.png', '03-batch-export.png', '04-folder-export.png',
         '05-conversion.png', '06-pst-repair.png', '07-search.png']
FOLDER = 'OpenMailStudio-1.3-Store'


def build(source, captures, fixtures, out):
    original = source.read_bytes()
    out.mkdir(parents=True, exist_ok=False)
    listing = out / FOLDER
    listing.mkdir()
    web_images = out / 'webp'
    web_images.mkdir()
    with source.open(encoding='utf-8-sig', newline='') as f:
        reader = csv.DictReader(f)
        fields, rows = reader.fieldnames, list(reader)
    assert len(fields) == 14 and len(set(fields)) == len(fields)
    assert set(fields[4:]) == {t.lower() for t in TAGS.values()}
    assert all(set(row) == set(fields) for row in rows)
    before = [row.copy() for row in rows]
    table = {r['Field']: r for r in rows if r['Field']}
    assert len(table) == sum(bool(r['Field']) for r in rows)
    media = json.loads((ROOT / 'store/windows/listing-media.json').read_text(encoding='utf8'))
    copy = json.loads((ROOT / 'store/windows/attachment-copy.json').read_text(encoding='utf8'))
    releases = json.loads((ROOT / 'store/windows/release.json').read_text(encoding='utf8'))
    description_dir = out / 'Descriptions'
    description_dir.mkdir()
    import xml.etree.ElementTree as ET
    version = ET.parse(ROOT / 'store/windows/AppxManifest.xml').find('{*}Identity').get('Version')
    manifest = {'version': version, 'sourceCsvSha256': sha256(original).hexdigest(),
                'screenshots': [], 'csvChanges': []}
    allowed = {'Description', 'ReleaseNotes', 'ShortDescription', 'Feature5', 'Feature6', 'Feature7'}
    allowed |= {f'DesktopScreenshot{i}' for i in range(1, 11)}
    allowed |= {f'DesktopScreenshotCaption{i}' for i in range(1, 11)}
    font = ImageFont.truetype('segoeui.ttf', 20)
    overview = Image.new('RGB', (1710, 10 * 430), '#edf2f5')
    draw = ImageDraw.Draw(overview)
    for n, (lang, tag) in enumerate(TAGS.items()):
        c, m = copy[tag], dict(media[tag], release=releases[tag])
        proof = json.loads((captures / lang / 'work/proof.json').read_text(encoding='utf8'))
        report = json.loads((fixtures / lang / 'Archive.pst.report.json').read_text(encoding='utf8'))
        assert proof['lang'] == lang and proof['attachmentCenter'] == {
            'total': 19, 'filtered': 8, 'selected': 19, 'query': '*.pdf ; *.png'}
        assert proof['recoveryCounts'] == ['21', '0', '1'] and report['status'] == 'complete' and report['exit_code'] == 0
        assert len(m['captions']) == len(SHOTS)
        description = (ROOT / 'store/windows/listings' / (tag + '.txt')).read_text(encoding='utf8')
        assert 0 < len(description) <= 10000 and 'OpenMailStudio' in description
        assert len(m['short']) <= 270 and len(m['release']) <= 1500
        (description_dir / (tag + '.txt')).write_text(description, encoding='utf8')
        col = tag.lower()
        for field, value in [('Description', description.strip()), ('ReleaseNotes', m['release']),
                             ('ShortDescription', m['short'])]:
            table[field][col] = value
        for i, value in enumerate(c['captions'], 5):
            assert len(value) <= 200
            table[f'Feature{i}'][col] = value
        draw.text((16, n * 430 + 8), tag, font=font, fill='#20364c')
        for i, name in enumerate(SHOTS, 1):
            src = captures / lang / name
            dest = listing / 'images' / tag / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            web = web_images / f'{tag}-{i}.webp'
            with Image.open(src) as image:
                assert image.format == 'PNG' and image.size == (1600, 900)
                rgb = image.convert('RGB')
                assert rgb.convert('L').getextrema()[1] - rgb.convert('L').getextrema()[0] > 120
                rgb.save(dest, optimize=True)
                rgb.save(web, lossless=True, method=6)
                with Image.open(web) as decoded:
                    assert decoded.convert('RGB').tobytes() == rgb.tobytes()
                x, y = 16 + ((i - 1) % 5) * 338, n * 430 + 38 + ((i - 1) // 5) * 196
                draw.text((x, y), f'{i:02d}', font=font, fill='#20364c')
                overview.paste(rgb.resize((326, 183), Image.Resampling.LANCZOS), (x, y + 22))
            caption = m['captions'][i - 1]
            assert len(caption) <= 200
            table[f'DesktopScreenshot{i}'][col] = f'{FOLDER}/images/{tag}/{name}'
            table[f'DesktopScreenshotCaption{i}'][col] = caption
            manifest['screenshots'].append(dict(language=tag, position=i, file=f'images/{tag}/{name}',
                                                 sha256=sha256(dest.read_bytes()).hexdigest(),
                                                 webpSha256=sha256(web.read_bytes()).hexdigest(), caption=caption))
    for old, new in zip(before, rows):
        assert all(old[k] == new[k] for k in fields[:4])
        for k in fields[4:]:
            if old[k] != new[k]:
                assert new['Field'] in allowed, new['Field']
                manifest['csvChanges'].append(dict(field=new['Field'], language=k))
    target = listing / source.name
    with target.open('w', encoding='utf-8-sig', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    with target.open(encoding='utf-8-sig', newline='') as f:
        reader = csv.DictReader(f)
        assert reader.fieldnames == fields and list(reader) == rows
    assert source.read_bytes() == original
    assert len(manifest['screenshots']) == 100
    assert len({s['sha256'] for s in manifest['screenshots']}) == 100
    for tag in TAGS.values():
        for i in range(1, 11):
            assert (out / table[f'DesktopScreenshot{i}'][tag.lower()]).is_file()
    (out / 'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf8')
    overview.save(out / 'Contact-sheet.jpg', quality=92)
    with zipfile.ZipFile(out / (FOLDER + '.zip'), 'x', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(listing.rglob('*')):
            if path.is_file():
                archive.write(path, path.relative_to(out).as_posix())
    with zipfile.ZipFile(out / (FOLDER + '.zip')) as archive:
        assert len(archive.namelist()) == 101 and archive.testzip() is None
    with zipfile.ZipFile(out / 'OpenMailStudio-1.3-Descriptions.zip', 'x', zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(description_dir.glob('*.txt')):
            archive.write(path, path.name)
    with zipfile.ZipFile(out / 'OpenMailStudio-1.3-Descriptions.zip') as archive:
        assert len(archive.namelist()) == 10 and archive.testzip() is None
    print('Verified 100 screenshots, 10 descriptions, source preservation and', len(manifest['csvChanges']), 'localized CSV changes')
    print(out)


if __name__ == '__main__':
    build(*(Path(a).resolve() for a in sys.argv[1:]))
