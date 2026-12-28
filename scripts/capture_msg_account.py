"""Capture one live item's two Outlook account fields for the opt-in MSG comparison CLI.

Requires classic Outlook and pywin32 on Windows. Locator JSON has only store_id and
entry_id (hex); alternatively use the single selected item in the active Explorer.
Never opens an MSG, saves the mail, or chooses an account by name. The offline
consumer independently checks the snapshot, NID, version and three other identities.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path

import pywintypes
import win32crypt
from win32com.mapi import mapi

MAGIC = b"OPENMAILSTUDIO-ACCOUNT\x01"
IDENTITY = (0x65E20102, 0x300B0102, 0x1035001F, 0x00710102)
LIDS = (0x8580, 0x8581)


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def get(obj, tags):
    hr, pairs = obj.GetProps(tuple(tags), mapi.MAPI_UNICODE)
    require(hr == 0 and [t & 0xffffffff for t, _ in pairs] == list(tags), "missing or mistyped field")
    values = []
    for tag, (_, value) in zip(tags, pairs, strict=True):
        if tag & 0xffff == 31:
            require(isinstance(value, str) and "\0" not in value, "invalid Unicode field")
            raw = value.encode("utf-16-le", errors="strict")
        else:
            require(isinstance(value, bytes), "invalid binary field")
            raw = value
        require(0 < len(raw) <= 8192, "field length")
        values.append(raw)
    return values


def capture(snapshot, nid, store_id, entry_id, destination):
    require(len(snapshot) == 64 and bytes.fromhex(snapshot).hex() == snapshot, "snapshot hash")
    require(0 < nid <= 0xffffffff and nid & 31 == 4, "expected normal message NID")
    require(0 < len(store_id) <= 8192 and 0 < len(entry_id) <= 8192, "locator length")
    session = mapi.MAPILogonEx(0, "", "", mapi.MAPI_EXTENDED | mapi.MAPI_USE_DEFAULT)
    store = session.OpenMsgStore(0, store_id, None, mapi.MDB_NO_DIALOG)
    item = store.OpenEntry(entry_id, mapi.IID_IMessage, 0)
    before = get(item, IDENTITY)
    require(17 <= len(before[0]) <= 24, "invalid change key")
    common = pywintypes.IID("{00062008-0000-0000-C000-000000000046}")
    ids = item.GetIDsFromNames([(common, lid) for lid in LIDS], 0)
    tags = [(v & 0xffff0000) | 31 for v in ids]
    require(len(tags) == len(set(tags)) == 2 and all(0x8000 <= t >> 16 < 0xffff for t in tags),
            "missing or ambiguous account names")
    values = get(item, tags)
    require(get(item, IDENTITY) == before, "item version changed")
    del item
    reopened = store.OpenEntry(entry_id, mapi.IID_IMessage, 0)
    require(get(reopened, IDENTITY) == before and get(reopened, tags) == values,
            "reopened item differs")
    frames = b"".join(struct.pack("<II", t, len(v)) + v for t, v in
                      zip((*IDENTITY, 0x8580001F, 0x8581001F), before + values, strict=True))
    payload = MAGIC + snapshot.encode("ascii") + struct.pack("<I", nid) + frames
    protected = win32crypt.CryptProtectData(payload, None, None, None, None, 1)
    # Publish complete ciphertext without overwriting an existing capture (Windows rename).
    import tempfile
    tmp = None
    try:
        with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as f:
            tmp = Path(f.name)
            f.write(MAGIC + protected)
        tmp.rename(destination)
    finally:
        if tmp is not None:
            tmp.unlink(missing_ok=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("ost", type=Path)
    ap.add_argument("nid", type=int)
    ap.add_argument("output", type=Path)
    pick = ap.add_mutually_exclusive_group(required=True)
    pick.add_argument("--locator", type=Path)
    pick.add_argument("--selected", action="store_true")
    args = ap.parse_args()
    if args.locator:
        require(args.locator.stat().st_size <= 40000, "locator length")
        loc = json.loads(args.locator.read_text(encoding="utf-8-sig"))
        require(set(loc) == {"store_id", "entry_id"}, "locator fields")
        store_id, entry_id = loc["store_id"], loc["entry_id"]
    else:
        import win32com.client
        selection = win32com.client.GetActiveObject("Outlook.Application").ActiveExplorer().Selection
        require(selection.Count == 1, "select exactly one saved mailbox item")
        item = selection.Item(1)
        require(item.Saved and item.EntryID, "item is not saved")
        store_id, entry_id = item.Parent.StoreID, item.EntryID
    with args.ost.open("rb") as f:
        snapshot = hashlib.file_digest(f, "sha256").hexdigest()
    mapi.MAPIInitialize(None)
    try:
        capture(snapshot, args.nid, bytes.fromhex(store_id), bytes.fromhex(entry_id), args.output)
    finally:
        mapi.MAPIUninitialize()
    print("Captured two account fields for one item; the exporter must verify the frozen identity.")


if __name__ == "__main__":
    main()
