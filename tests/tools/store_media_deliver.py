"""Package final screenshots and optional demo mail separately, without logs or profiles.

Python with Pillow; invoke on Windows with a system 'python' containing pywin32.
Usage: store_media_deliver.py CAPTURES FIXTURES WORKER NEW_DELIVERY
"""
from email import policy
from email.parser import BytesParser
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile
from PIL import Image, ImageDraw, ImageFont


TAGS = {'en':'en-US', 'zh-Hans':'zh-CN', 'zh-Hant':'zh-TW', 'ja':'ja-JP', 'fr':'fr-FR',
        'it':'it-IT', 'es':'es-ES', 'de':'de-DE', 'ko':'ko-KR', 'pt-BR':'pt-BR'}
SHOTS = ['01-home.png','02-message.png','03-batch-export.png','04-folder-export.png',
         '05-conversion.png','06-pst-repair.png','07-search.png']
MSG_CHECK = """import pathlib,sys,pythoncom
from win32com import storagecon as s
p, output, label=sys.argv[1:]
def content(store,key):
    stream=store.OpenStream(key,None,s.STGM_READ|s.STGM_SHARE_EXCLUSIVE,0)
    return stream.Read(stream.Stat()[2])
o=pythoncom.StgOpenStorage(p,None,s.STGM_READ|s.STGM_SHARE_DENY_WRITE)
assert content(o,'__substg1.0_0037001F').decode('utf-16le').rstrip(chr(0))==label
attachments={}
for name,*_ in o.EnumElements():
    if name.startswith('__attach'):
        a=o.OpenStorage(name,None,s.STGM_READ|s.STGM_SHARE_EXCLUSIVE)
        k=content(a,'__substg1.0_3707001F').decode('utf-16le').rstrip(chr(0))
        attachments[k]=content(a,'__substg1.0_37010102')
assert set(attachments)=={'Panorama.png','Atlas.csv'}
assert all(v==(pathlib.Path(output)/k).read_bytes() for k,v in attachments.items())
"""


def package(captures, fixtures, worker, out):
    out.mkdir(parents=True,exist_ok=False)
    copy=json.loads(Path(__file__).with_name('store_media_copy.json').read_text(encoding='utf8'))
    hashes, languages = set(), {}
    font=ImageFont.truetype('segoeui.ttf',19)
    sheet=Image.new('RGB',(len(SHOTS)*332+12,10*213+60),'#f3f6f7')
    d=ImageDraw.Draw(sheet)
    for col,heading in enumerate(['Home','Formatted mail','Batch export','Folder export','OST → PST','PST repair','Search options']):
        d.text((12+332*col,8),heading,font=font,fill='#174958')
    with zipfile.ZipFile(out/'OpenMailStudio-Screenshots.zip','x',zipfile.ZIP_DEFLATED) as screen_zip, \
         zipfile.ZipFile(out/'Atlas-Demo-Mail.zip','x',zipfile.ZIP_DEFLATED) as sample_zip:
        for n,(lang,tag) in enumerate(TAGS.items()):
            work=fixtures/lang
            proof=json.loads((captures/lang/'work/proof.json').read_text(encoding='utf8'))
            assert proof['lang']==lang and proof['subject']==copy[lang][2]
            assert proof['attachmentNames']==['Atlas.csv'] and len(proof['batchMenu'])==4
            assert proof['recoveryCounts']==['21','0','1'] and proof['folder']
            report=json.loads((work/'Archive.pst.report.json').read_text(encoding='utf8'))
            assert report['status']=='complete' and report['exit_code']==0
            subprocess.run([worker,'--verify',work/'Archive.pst'],check=True,stdout=subprocess.DEVNULL)
            dest=out/'PNG'/tag
            dest.mkdir(parents=True)
            entries=[]
            y=38+n*213
            d.text((12,y),tag,font=font,fill='#245064')
            for i,name in enumerate(SHOTS):
                p=captures/lang/name
                with Image.open(p) as im:
                    assert im.format=='PNG' and im.size==(1600,900) and im.mode=='RGB'
                    low,high=im.convert('L').getextrema()
                    assert high-low>120
                    sheet.paste(im.resize((320,180),Image.Resampling.LANCZOS),(12+i*332,y+26))
                digest=sha256(p.read_bytes()).hexdigest()
                assert digest not in hashes
                hashes.add(digest)
                entries.append({'file':name,'sha256':digest})
                shutil.copyfile(p,dest/name)
                screen_zip.write(dest/name,tag+'/'+name)
            pst=work/'Atlas.pst'
            identity=sha256(pst.read_bytes()).hexdigest()
            # First normal message NID allocated by build_store for these generated fixtures.
            for ext in ['eml','msg']:
                target=dest.parent.parent/'samples'/tag/('Atlas.'+ext)
                target.parent.mkdir(parents=True,exist_ok=True)
                subprocess.run([worker,'--export-'+ext,str(65537*32+4),'--snapshot',identity,pst,target],check=True,stdout=subprocess.DEVNULL)
                if ext=='eml':
                    mail=BytesParser(policy=policy.default).parsebytes(target.read_bytes())
                    assert mail['Subject']==proof['subject']
                    assert mail['To'].addresses[0].addr_spec=='team@atlas.example'
                    assert mail['From'].addresses[0].addr_spec=='studio1@atlas.example'
                    assert copy[lang][3] in mail.get_body(('html',)).get_content()
                    payload={p.get_filename():p.get_payload(decode=True) for p in mail.walk() if p.get_filename()}
                    assert payload=={name:(work/name).read_bytes() for name in ['Atlas.csv','Panorama.png']}
                else:
                    subprocess.run([os.environ.get('MEDIA_WIN32_PYTHON') or shutil.which('python'),
                                    '-c',MSG_CHECK,str(target),str(work),proof['subject']],check=True)
                sample_zip.write(target,tag+'/'+target.name)
            for name in ['Atlas.pst','Atlas.ost']:
                sample_zip.write(work/name,tag+'/'+name)
            languages[tag]=dict(subject=proof['subject'],freeConversion=proof['freeConversion'],folder=proof['folder'],batch=proof['batchMenu'],
                                converted=proof['conversion']['displayed'],screenshots=entries)
    for name,count in [('OpenMailStudio-Screenshots.zip',len(TAGS)*len(SHOTS)),('Atlas-Demo-Mail.zip',40)]:
        with zipfile.ZipFile(out/name) as archive:
            assert len(archive.namelist())==count and archive.testzip() is None
    sheet.save(out/'Contact-sheet.jpg',quality=91,subsampling=0)
    (out/'index.json').write_text(json.dumps(languages,indent=2,ensure_ascii=False),encoding='utf8')
    shutil.copyfile(Path(__file__).resolve().parents[2]/'store/windows/screenshots.md', out/'Captions.md')
    listings = Path(__file__).resolve().parents[2]/'store/windows/listings'
    with zipfile.ZipFile(out/'OpenMailStudio-Descriptions.zip','x',zipfile.ZIP_DEFLATED) as archive:
        for tag in TAGS.values():
            description = listings / (tag+'.txt')
            copy_text = description.read_text(encoding='utf8')
            assert len(copy_text) < 10000 and all(s in copy_text for s in ('OST','PST','MSG','EML','PDF','Outlook','20'))
            archive.write(description, description.name)
    with zipfile.ZipFile(out/'OpenMailStudio-Descriptions.zip') as archive:
        assert set(archive.namelist()) == {t+'.txt' for t in TAGS.values()} and archive.testzip() is None


if __name__ == '__main__':
    package(*(Path(a).resolve() for a in sys.argv[1:]))
