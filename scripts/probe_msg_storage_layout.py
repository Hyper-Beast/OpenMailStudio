"""Compare Windows storage transactions to Outlook SaveAs on synthetic MSGs only.

Requires classic Outlook, pywin32, olefile; no mailbox item or candidate as input.
The CFB header/FAT fields are defined in MS-CFB 2.2-2.3, not in MS-OXMSG.
"""
import struct
import tempfile
from pathlib import Path

import olefile
import pythoncom
import pywintypes
from win32com.client import Dispatch
from win32com.mapi import mapi

from probe_msg_file_provider import run


def layout(path):
    with olefile.OleFileIO(path) as o:
        slots = [(o._find(p), o.direntries[o._find(p)].isectStart) for p in o.listdir()]
        tree = [(e.sid, e.name, e.sid_left, e.sid_right, e.sid_child, e.color)
                for e in o.direntries if e]
        return (o.first_dir_sector, o.first_mini_fat_sector, o.root.isectStart,
                list(o.fat), slots, tree)


def rebuild(path, nodes, nested_transactions, staged, refresh=False, interleave=False):
    # Replay a fully synthetic set of directory creations to isolate IStorage
    # transaction behavior. No part of this probe is used by the writer.
    root = pythoncom.StgCreateDocfile(str(path), 0x10012)
    stores = {(): root}
    cls = pywintypes.IID("{00020D0B-0000-0000-C000-000000000046}")
    if not staged:
        root.SetClass(cls)
    initial = root.CreateStream("__properties_version1.0", 0x12, 0, 0)
    if staged:
        root.Commit(0)
    displays = {}
    group_names = tuple("__substg1.0_" + t + "001F" for t in ("0E04", "0E03", "0E02"))
    if interleave:
        # CopyTo creates the three forward name streams first, fills one row or
        # attachment at a time, then transfers the root's ordinary properties.
        # These synthetic Outlook SaveAs files have only a root reverse bucket.
        # No hardcoded directory IDs, sectors or reference file bytes in the writer.
        name = "__nameid_version1.0"
        children = [p for p, kind, _ in nodes if kind == 1 and p != (name,)]
        def phase(node):
            p, _, _ = node
            if p == ("__properties_version1.0",) or p == (name,):
                return 0
            if p[0] == name and p[1].startswith("__substg1.0_000"):
                return 1
            if len(p) == 1 and p[0] in group_names:
                return 2
            if p[:1] in children:
                return 3 + children.index(p[:1])
            return 3 + len(children) + int(p[0] != name)
        nodes = sorted(nodes, key=phase)
    for item, kind, data in nodes:
        parent = stores[item[:-1]]
        if item == ("__substg1.0_0E1D001F",) and refresh:
            # A public IStorage receiving a synthetic MAPI copy sees these three
            # display groups replaced before creation of the normalized subject.
            for name in group_names:
                assert name in displays  # this probe supplies To and Cc, and an empty Bcc
                stream = root.CreateStream(name, 0x1012, 0, 0)
                stream.Write(displays[name])
                del stream
        if len(item) == 1 and item[0] in group_names:
            displays[item[0]] = data
        if kind == 1:
            stores[item] = parent.CreateStorage(item[-1], 0x12 | (0x10000 if nested_transactions else 0), 0, 0)
        else:
            stream = initial if item == ("__properties_version1.0",) else parent.CreateStream(item[-1], 0x12, 0, 0)
            stream.Write(data)
            del stream
    del parent
    for item in reversed(list(stores)):
        if item:
            stores.pop(item).Commit(0)
    root.Commit(0)
    if staged:
        root.SetClass(cls)
        root.Commit(0)


def previous_directory_and_fat(path):
    raw = path.read_bytes()  # exclusively small generated fixtures
    sec = lambda n: raw[(n + 1) * 512:(n + 2) * 512]
    directory, fat = (struct.unpack_from("<I", raw, at)[0] for at in (48, 76))
    if (directory, fat) != (2, 3):
        return False
    prev, active = sec(0), sec(directory)
    old_fat = list(struct.unpack("<128I", sec(1)))
    new_fat = list(struct.unpack("<128I", sec(fat)))
    # Previous commit: unclassified root, same tree, with only the live
    # directory/FAT relocated and the root modification time refreshed.
    return (prev[:80] == active[:80] and prev[80:96] == bytes(16)
            and active[80:96] == bytes.fromhex("0B0D020000000000C000000000000046")
            and prev[96:108] == active[96:108] and prev[116:] == active[116:]
            and old_fat[:4] == [new_fat[2], new_fat[3], *new_fat[:2]]
            and old_fat[4:] == new_fat[4:])


def main(base):
    app = Dispatch("Outlook.Application")
    for n in (0, 1, 3):
        source, saved = (base / f"{s}{n}.msg" for s in ("source", "outlook"))
        run(source, [(1, "One"), (2, "Two")], n)
        mail = app.Session.OpenSharedItem(str(source))
        mail.SaveAs(str(saved), 9)  # olMSGUnicode
        del mail
        with olefile.OleFileIO(saved) as o:
            paths = sorted(o.listdir(streams=True, storages=True), key=o._find)
            nodes = [(tuple(p), o.get_type(p), o.openstream(p).read() if o.get_type(p) == 2 else None)
                     for p in paths]
            print(n, "first directory entries:", [p[-1] for p in paths[:7+n]])
        ref = layout(saved)
        assert previous_directory_and_fat(saved)
        for nested, staged, refresh in ((False, False, False), (True, False, False),
                                        (False, True, False), (False, True, True)):
            out = base / f"rebuilt-{n}-{nested}-{staged}-{refresh}.msg"
            rebuild(out, nodes, nested, staged, refresh)
            built = layout(out)
            assert built[:4] == ref[:4] and previous_directory_and_fat(out) == staged
            assert (built[5] == ref[5]) == refresh
            print(n, "nested transactions:", nested, "staged root:", staged, "header (directory, miniFAT, mini-stream):",
                  ref[:3], built[:3], "FAT equal:", ref[3] == built[3],
                  "refresh display groups:", refresh, "whole directory tree equal:", ref[5] == built[5],
                  "previous directory/FAT:", previous_directory_and_fat(saved), previous_directory_and_fat(out),
                  "identical stream slots:", sum(x == y for x, y in zip(ref[4], built[4])),
                  "/", len(ref[4]))
        sequenced = base / f"sequenced-{n}.msg"
        rebuild(sequenced, nodes, False, True, True, interleave=True)
        assert layout(sequenced) == ref and previous_directory_and_fat(sequenced)
        print(n, "interleaved object writes: every stream slot, directory tree and FAT matches")


if __name__ == "__main__":
    mapi.MAPIInitialize(None)
    try:
        with tempfile.TemporaryDirectory() as td:
            main(Path(td))
    finally:
        mapi.MAPIUninitialize()
