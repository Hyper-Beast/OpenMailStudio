"""Check name allocation and attachment stream order on synthetic file-to-file MAPI copies."""
import struct
import tempfile
from pathlib import Path

from inspect_msg_candidate import ATT, NAME, PROP, SUB, names
from probe_msg_file_provider import mapi, olefile, pythoncom, pywintypes


def fixture(path, count, reversed_ids):
    storage = pythoncom.StgCreateDocfile(str(path), 0x1012)
    msg = mapi.OpenIMsgOnIStg(0, None, storage, None, 0, mapi.MAPI_UNICODE)
    guid = pywintypes.IID("{12121212-1111-2222-3333-444444444444}")
    lids = [0x8200, 0x8201, *range(0x8210, 0x8210 + count)]
    tags = {}
    for lid in reversed(lids) if reversed_ids else lids:
        tag, = msg.GetIDsFromNames(((guid, lid),), mapi.MAPI_CREATE)
        tags[lid] = (tag & 0xffff0000) | 3
    assert msg.SetProps([(0x001a001f, "IPM.Note"), (0x0037001f, "Synthetic"),
                         (0x1000001f, "text"), *[(tags[n], n) for n in lids[:2]]])[0] == 0
    for j, lid in enumerate(lids[2:]):
        _, att = msg.CreateAttach(None, 0)
        assert att.SetProps([(0x37050003, 1), (0x37010102, bytes([j, 0x69])),
                             (tags[lid], lid)])[0] == 0
        att.SaveChanges(0)
        del att
    msg.SaveChanges(0)
    del msg
    storage.Commit(0)


def check(source, out, count):
    a = pythoncom.StgOpenStorage(str(source), None, 0x10)
    b = pythoncom.StgCreateDocfile(str(out), 0x10012)
    src = mapi.OpenIMsgOnIStg(0, None, a, None, 0, mapi.MAPI_UNICODE)
    dst = mapi.OpenIMsgOnIStg(0, None, b, None, 0, mapi.MAPI_UNICODE)
    assert src.CopyTo((), (), 0, None, mapi.IID_IMessage, dst, 0)[0] == 0
    dst.SaveChanges(0)
    del dst, src, a
    b.Commit(0)
    del b
    with olefile.OleFileIO(out) as ole:
        streams = {tuple(p): ole.openstream(p).read() for p in ole.listdir()}
        identity = names(streams)
        expected = [*range(0x8210, 0x8210 + count), 0x8200, 0x8201]
        assert [int(identity[k].split("lid=")[1], 16) for k in sorted(identity)] == expected
        def slot(path):
            return ole.direntries[ole._find(list(path))].isectStart
        for ix, lid in enumerate(expected):
            tag = ((0x8000 + ix) << 16) | 3
            owner = (ATT + f"{ix:08X}",) if ix < count else ()
            props = streams[owner + (PROP,)][8 if owner else 32:]
            val, = [v for t, _, v in struct.iter_unpack("<II8s", props) if t == tag]
            assert int.from_bytes(val[:4], "little") == lid
            if owner:
                assert streams[owner + (SUB + "37010102",)] == bytes([ix, 0x69])
                bucket = 0x1000 + ((lid ^ (3 << 1)) % 31)  # MS-OXMSG 2.2.3.2.2.1
                assert slot(owner + (SUB + "0FF90102",)) < slot((NAME, SUB + f"{bucket:04X}0102")) < slot(owner + (PROP,))


if __name__ == "__main__":
    mapi.MAPIInitialize(None)
    try:
        with tempfile.TemporaryDirectory() as td:
            for n, reverse in ((1, False), (2, False), (3, True)):
                path = Path(td)
                src, dest = path / f"{n}.msg", path / f"{n}-copy.msg"
                fixture(src, n, reverse)
                check(src, dest, n)
        print("3 synthetic file-provider copies: names, values and interleaved mini-stream order verified")
    finally:
        mapi.MAPIUninitialize()
