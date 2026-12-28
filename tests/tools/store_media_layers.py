"""Reassemble actual WebView2 pixels at native HWND coordinates; no marketing overlays."""
import json
from pathlib import Path
import sys
from PIL import Image


def assemble(path,repair_only=False):
    work = path / 'work'
    proof = json.loads((work / ('proof-repair.json' if repair_only else 'proof.json')).read_text(encoding='utf8'))
    def load(name):
        with Image.open(work / name) as image:
            return image.convert('RGB')
    def save(image, name):
        assert image.size == (1600, 900)
        image.save(path / name, optimize=True)
    if not repair_only:
        with Image.open(path / '01-home.png') as im:
            home = im.convert('RGB')
        save(home, '01-home.png')
        wx, wy, _, _ = proof['body']['client']
        bx, by, bw, bh = proof['body']['panel']
        body = load('body.png')
        assert list(body.size) == [bw, bh] == proof['bodyViewport'][:2]
        shell = load('shell.png')
        shell.paste(body, (bx-wx, by-wy-proof['caption']))
        save(shell, '02-message.png')
        assert not proof['batchHasRich']
        save(load('batch.png'), '03-batch-export.png')
        save(load('folder.png'), '04-folder-export.png')
    for key, framefile, surface, background, dest in [
        ('converter','frame.bmp','cv.png','back.png','05-conversion.png'),
        ('repair','recovery-frame.bmp','recovery-client.png','recovery-back.png','06-pst-repair.png')]:
        if repair_only and key!='repair':continue
        geom = proof[key]
        mx, my, _, _ = geom['main']
        left, top, right, bottom = geom['frame']
        cx, cy, cw, ch = geom['client']
        frame, client, back = load(framefile), load(surface), load(background)
        my += proof['caption']
        assert frame.size == (right-left,bottom-top) and client.size == (cw,ch-proof['caption'])
        assert left>=mx and top>=my and right<=mx+back.width and bottom<=my+back.height
        frame.paste(client, (cx-left,cy-top+proof['caption']))
        frame = frame.crop((cx-left, 0, cx-left+cw, cy-top+ch))
        back.paste(frame, (cx-mx,top-my))
        save(back, dest)


if __name__ == '__main__':
    assemble(Path(sys.argv[1]),'--repair' in sys.argv[2:])
