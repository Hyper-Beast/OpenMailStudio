"""Collect local 1.5 review drafts only. No Partner Center or website changes."""
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET
import zipfile

from PIL import Image
from store_listing import ROOT, TAGS


def collect(captures, output):
    product = ROOT / 'store/windows'
    version = ET.parse(product / 'AppxManifest.xml').find('{*}Identity').get('Version')
    releases = json.loads((product / 'release.json').read_text(encoding='utf8'))
    copy = json.loads((product / 'workspace-media.json').read_text(encoding='utf8'))
    assert set(copy) == set(TAGS.values())
    names = ['01-home.png', '02-mail.png', '03-files.png']
    output.mkdir(parents=True, exist_ok=False)
    overview = Image.new('RGB', (1440, len(TAGS) * 270))
    files = {}
    for i, (language, tag) in enumerate(TAGS.items()):
        source = captures / language
        proof = json.loads((source / 'work/workspace.json').read_text(encoding='utf8'))
        assert proof == {'lang': language, 'mail': 4, 'files': 12}
        description = (product / 'listings' / (tag + '.txt')).read_text(encoding='utf8')
        release, captions = releases[tag], copy[tag]['captions']
        assert 0 < len(description) <= 10000 and 0 < len(release) <= 1500
        assert 'OpenMailStudio' in release and 'OpenMailStudio' in description
        assert len(captions) == len(names) and all(0 < len(c) <= 200 for c in captions)
        files[tag + '/description.txt'] = description
        files[tag + '/release.txt'] = release
        files[tag + '/captions.txt'] = '\n'.join(captions)
        for j, name in enumerate(names):
            with Image.open(source / name) as image:
                assert image.format == 'PNG' and image.size == (1600, 900)
                assert image.convert('L').getextrema()[1] - image.convert('L').getextrema()[0] > 120
                overview.paste(image.resize((480, 270), Image.Resampling.LANCZOS), (j * 480, i * 270))
            files[tag + '/' + name] = (source / name).read_bytes()
    overview.save(output / 'Overview.jpg', quality=92)
    path = output / f'OpenMailStudio-{version}-Store-Drafts.zip'
    with zipfile.ZipFile(path, 'x', zipfile.ZIP_DEFLATED) as package:
        for key, content in files.items():
            package.writestr(key, content)
    with zipfile.ZipFile(path) as package:
        assert sorted(package.namelist()) == sorted(files) and package.testzip() is None
    print('Verified', len(TAGS), 'languages,', len(files), 'files in', path)


if __name__ == '__main__':
    collect(*(Path(arg).resolve() for arg in sys.argv[1:]))
