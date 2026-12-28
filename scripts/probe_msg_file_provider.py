"""Independent Windows MAPI probe: creates only disposable synthetic MSGs, without a mailbox.

Developer dependencies: matching-bitness classic Outlook MAPI, pywin32 and olefile.
No input paths, source data, profiles, GUI, or candidate writer.
"""
import gc
import struct
import tempfile
from pathlib import Path

import olefile
import pythoncom
import pywintypes
from win32com.mapi import mapi


def run(path, recipients, count):
    st = pythoncom.StgCreateDocfile(str(path), 0x1012)  # CREATE | READWRITE | SHARE_EXCLUSIVE
    msg = mapi.OpenIMsgOnIStg(0, None, st, None, 0, mapi.MAPI_UNICODE)
    msg.SetProps([(0x001A001F, "IPM.Note"), (0x1000001F, "synthetic"),
                  (0x0037001F, "Synthetic"), (0x003D001F, "")])
    pset = pywintypes.IID("{7BED424D-3350-42D9-84FD-3E365F2315D8}")
    pid, = msg.GetIDsFromNames(((pset, "SyntheticGuid"),), mapi.MAPI_CREATE)
    guid_tag = (pid & 0xffff0000) | 0x48
    guid = pywintypes.IID("{12345678-ABCD-4567-8ACD-123456789ABC}")
    assert msg.SetProps([(guid_tag, guid)]) == (0, None)
    msg.ModifyRecipients(2, [[(0x3001001F, name), (0x3002001F, "SMTP"),
                              (0x3003001F, f"p{i}@example.invalid"), (0x0C150003, role)]
                             for i, (role, name) in enumerate(recipients)])
    for i in range(count):
        _, att = msg.CreateAttach(None, 0)
        att.SetProps([(0x37050003, 1), (0x37010102, bytes([12, i, 70]))])
        if i == 0:
            att.SetProps([(0x37020102, b"")])
            pid, = att.GetIDsFromNames(((pywintypes.IID("{7BED424D-3350-42D9-84FD-3E365F2315D8}"),
                                         "SyntheticText"),), mapi.MAPI_CREATE)
            named_tag = (pid & 0xFFFF0000) | 31
            att.SetProps([(named_tag, "")])
        att.SaveChanges(0)
        del att
    msg.SaveChanges(0)
    del msg
    st.Commit(0)
    del st
    gc.collect()
    with olefile.OleFileIO(str(path)) as ole:
        # No DisplayTo or StoreSupportMask was set on any object by this probe.
        display = ole.openstream("__substg1.0_0E04001F").read()
        assert [e.name for e in ole.direntries[1:3]] == ["__properties_version1.0", "__nameid_version1.0"]
        expected = "; ".join(v for role, v in recipients if role == 1)
        assert display == (expected + "\0").encode("utf-16-le")
        for role, tag in ((2, 0x0E03001F), (3, 0x0E02001F)):
            if not any(which == role for which, _ in recipients):
                assert ole.openstream(f"__substg1.0_{tag:08X}").read() == b""
        assert ole.openstream("__substg1.0_003D001F").read() == b""
        root = ole.openstream("__properties_version1.0").read()[32:]
        assert [(size, reserved) for t, _, size, reserved in struct.iter_unpack("<4I", root)
                if t == guid_tag] == [(16, 3)]
        assert ole.openstream(f"__substg1.0_{guid_tag:08X}").read() == bytes(guid)
        if count:
            assert ole.openstream(["__attach_version1.0_#00000000", f"__substg1.0_{named_tag:08X}"]).read() == b""
        for path in ole.listdir():
            if path[-1] == "__properties_version1.0":
                raw = ole.openstream(path).read()[32 if len(path) == 1 else 8:]
                assert all(v[4:] == b"\3\0\0\0" for tag, _, v in struct.iter_unpack("<II8s",raw)
                           if tag & 0xffff == 31)
        masks = []
        for loc in [[], *[[f"__attach_version1.0_#{i:08X}"] for i in range(count)]]:
            props = ole.openstream(loc + ["__properties_version1.0"]).read()[8 if loc else 32:]
            mask, = [(flags, int.from_bytes(v[:4], "little"))
                     for tag, flags, v in struct.iter_unpack("<II8s", props) if tag == 0x340D0003]
            assert mask[0] == 2 and mask[1] & 0x00040000
            masks.append(mask[1])
            if loc:
                encoding = loc + ["__substg1.0_37020102"]
                if loc[0].endswith("#00000000"):
                    assert ole.exists(encoding) and ole.get_size(encoding) == 0
                else:
                    assert not ole.exists(encoding)
        return masks


if __name__ == "__main__":
    mapi.MAPIInitialize(None)
    try:
        with tempfile.TemporaryDirectory() as td:
            for i, (recips, n) in enumerate([([(1, "Alpha")], 0),
                                              ([(2, "Copy"), (1, "中文😀")], 1),
                                              ([(1, "One"), (1, "Two"), (3, "Hidden")], 3)]):
                print("synthetic", i, "DisplayTo verified; masks",
                      [hex(v) for v in run(Path(td) / f"{i}.msg", recips, n)])
    finally:
        mapi.MAPIUninitialize()
