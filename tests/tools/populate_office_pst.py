"""Add controlled, unsent mail to a disposable copy of a PST. No default folders are written."""
import base64
import json
import shutil
import sys
from pathlib import Path
import win32com.client as com


def populate(seed, out):
    out.mkdir()
    path = out / 'working.pst'
    shutil.copyfile(seed, path)
    ns = com.GetActiveObject('Outlook.Application').Session
    ns.AddStoreEx(str(path), 2)
    store, = [s for s in ns.Stores if Path(s.FilePath) == path]
    root = store.GetRootFolder()
    try:
        box = root.Folders.Add('Stage 2 mail', 6)
        assert Path(box.Store.FilePath) == path
        root.Folders.Add('Stage 2 empty')
        for label, payload in [('one', b'first attachment\r\n'), ('two', b'second attachment\r\n')]:
            (out / label).mkdir()
            (out / label / 'same.txt').write_bytes(payload)
        png = out / 'pixel.png'
        png.write_bytes(base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a7xkAAAAASUVORK5CYII='))
        rows = []
        for i, kind in enumerate(('plain', 'recipients', 'duplicates', 'html', 'rtf', 'embedded')):
            m = box.Items.Add('IPM.Note')
            # Before its first Save Outlook reports a transient parent, even for Items.Add.
            m.Subject = 'Stage 2 ' + kind
            m.BodyFormat = {'html':2, 'rtf':3}.get(kind, 1)
            if kind == 'html':
                a = m.Attachments.Add(str(png), 1)
                a.PropertyAccessor.SetProperty('http://schemas.microsoft.com/mapi/proptag/0x3712001F','pixel@stage.invalid')
                m.HTMLBody = '<html><body><p>Stage 2 HTML body.</p><img src="cid:pixel@stage.invalid"></body></html>'
                del a
            else:
                m.Body = 'Stage 2 '+kind+' body.\r\nSecond line.'
            # One-off SMTP addresses only; the test never sends these messages.
            for role in ((1,2,3) if kind == 'recipients' else (1,)):
                r = m.Recipients.Add('stage'+str(role)+'@example.invalid'); r.Type = role
            assert m.Recipients.ResolveAll()
            if kind == 'duplicates':
                for label in ('one','two'):
                    m.Attachments.Add(str(out / label / 'same.txt'), 1)
            if kind == 'embedded':
                inner = ns.GetItemFromID(rows[2]['entry'], store.StoreID)
                m.Attachments.Add(inner, 5)
                del inner
            m.UserProperties.Add('StageTwoMark', 1, False).Value = 'source-'+kind
            m.Save()
            if not ns.CompareEntryIDs(m.Parent.EntryID, box.EntryID):
                m = m.Move(box)
            assert Path(m.Parent.Store.FilePath) == path and ns.CompareEntryIDs(m.Parent.EntryID, box.EntryID)
            assert not m.Sent
            rows.append(dict(kind=kind, entry=m.EntryID, subject=m.Subject, attachments=m.Attachments.Count))
            del m,r
        (out/'created.json').write_text(json.dumps(rows,indent=2),encoding='utf8')
        print('Outlook created',len(rows),'items; folder count:',box.Items.Count)
        del box
    finally:
        ns.RemoveStore(root)


if __name__ == '__main__':
    populate(*(Path(v).resolve() for v in sys.argv[1:]))
