"""Verify the HasAttach reserved DWORD on independent synthetic MAPI file copies.

Requires pywin32, olefile and the Windows file message provider. No mailbox or
reference MSG is opened. MS-OXMSG 2.4.2.1.1 requires zero on a strict write.
"""
import struct
import tempfile
from pathlib import Path

from probe_msg_file_provider import mapi, olefile, pythoncom

ROUTE = 0x0E0A0102
VALUE = bytes(range(46))


def message(path, count, extra):
    storage = pythoncom.StgCreateDocfile(str(path), 0x1012)
    src = mapi.OpenIMsgOnIStg(0, None, storage, None, 0, mapi.MAPI_UNICODE)
    assert src.SetProps([(0x001A001F, "IPM.Note"), (0x0037001F, "Synthetic"),
                         (0x1000001F, "Body"), (ROUTE, VALUE), extra]) == (0, None)
    for j in range(count):
        _, att = src.CreateAttach(None, 0)
        assert att.SetProps([(0x37050003, 1), (0x37010102, bytes([j]))]) == (0, None)
        att.SaveChanges(0)
        del att
    src.SaveChanges(0)
    del src
    storage.Commit(0)


def check(path, target, action):
    source = pythoncom.StgOpenStorage(str(path), None, 0x10)
    src = mapi.OpenIMsgOnIStg(0, None, source, None, 0, mapi.MAPI_UNICODE)
    dest = pythoncom.StgCreateDocfile(str(target), 0x10012)
    dst = mapi.OpenIMsgOnIStg(0, None, dest, None, 0, mapi.MAPI_UNICODE)
    exclude = (ROUTE,) if action == "exclude" else ()
    assert src.CopyTo((), exclude, 0, None, mapi.IID_IMessage, dst, 0) == (0, None)
    if action == "delete":
        assert dst.GetProps((ROUTE,), 0)[1][0] == (ROUTE, VALUE)
        assert dst.DeleteProps((ROUTE,)) == (0, None)
    dst.SaveChanges(0)
    del dst, src
    dest.Commit(0)
    del dest
    with olefile.OleFileIO(target) as ole:
        rows = {t: b for t, _, b in struct.iter_unpack(
            "<II8s", ole.openstream("__properties_version1.0").read()[32:])}
        assert (ROUTE in rows) == ole.exists("__substg1.0_0E0A0102") == (action == "keep")
        assert rows[0x0E1B000B] == struct.pack("<II", 1, 3 if action == "delete" else 0)


if __name__ == "__main__":
    mapi.MAPIInitialize(None)
    try:
        with tempfile.TemporaryDirectory() as d:
            for n in (1, 3):
                for tag, val in ((0x6050001F, "Sample"), (0x60500102, b"Bytes"), (0x60500003, 7)):
                    p = Path(d) / f"synthetic-{n}-{tag}.msg"
                    message(p, n, (tag, val))
                    for mode in ("keep", "exclude", "delete"):
                        check(p, p.with_stem(p.stem + "-" + mode), mode)
        print("Verified 18 synthetic copies: keep, exclude, and delete before first save.")
    finally:
        mapi.MAPIUninitialize()
