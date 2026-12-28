"""Byte-test standalone LZFu compression against the file provider on synthetic data.

This is an external development probe, not a source of bytes for MSG export.
The encoder itself uses only Python's standard library; the oracle needs pywin32
and classic Outlook MAPI. No mailbox, profile, GUI or input files are opened.
"""
import random
import struct
import zlib

# [MS-OXRTFCP] 2.1.2.1. The remaining dictionary positions initially contain
# no input; they must never be offered as match starts.
PREFIX = (br"{\rtf1\ansi\mac\deff0\deftab720{\fonttbl;}{\f0\fnil \froman \fswiss \fmodern "
          br"\fscript \fdecor MS Sans SerifSymbolArialTimes New RomanCourier{\colortbl\red0\green0\blue0"
          b"\r\n" br"\par \pard\plain\f0\fs20\b\i\u\tab\tx")
assert len(PREFIX) == 207


def compress_rtf(raw):
    """Encode a small fixture. Tie selection is observed, not required by MS-OXRTFCP."""
    if len(raw) > 1 << 20:
        raise ValueError("RTF probe input exceeds one MiB")
    data = PREFIX + raw
    end = len(data)
    # A short lookahead at EOF retains previously written circular-buffer bytes.
    # It may choose between equal matches, but never adds these bytes to output.
    data += bytes(data[p - 4096] if 0 <= p - 4096 < end else 0 for p in range(end, end + 17))
    root = None
    tree = {}  # absolute input index -> [parent, left, right]; at most 4080 nodes

    def replace(old, new):
        nonlocal root
        parent = tree[old][0]
        if parent is None:
            root = new
        else:
            tree[parent][1 if tree[parent][1] == old else 2] = new
        if new is not None:
            tree[new][0] = parent

    def remove(old):
        _, left, right = tree[old]
        if left is None or right is None:
            replace(old, right if left is None else left)
        else:
            # The in-order successor preserves the observed tie order after wrap.
            node = right
            while tree[node][1] is not None:
                node = tree[node][1]
            if node != right:
                replace(node, tree[node][2])
                tree[node][2] = right
                tree[right][0] = node
            replace(old, node)
            tree[node][1] = left
            tree[left][0] = node
        del tree[old]

    def insert(at):
        nonlocal root
        tree[at] = [None, None, None]
        if root is None:
            root = at
            return 0, 0
        node = root
        best = count = 0
        while True:
            n = 0
            while n < 17 and data[at + n] == data[node + n]:
                n += 1
            if n > count:
                best, count = node, n
            if n == 17:
                replace(node, at)
                tree[at][1:] = tree[node][1:]
                for child in tree[at][1:]:
                    if child is not None:
                        tree[child][0] = at
                del tree[node]
                break
            branch = 1 if data[at + n] < data[node + n] else 2
            child = tree[node][branch]
            if child is None:
                tree[node][branch] = at
                tree[at][0] = node
                break
            node = child
        return best, count

    body = bytearray()
    flag_at = bit = 0
    def token(reference, payload):
        nonlocal flag_at, bit
        if bit == 0:
            flag_at = len(body)
            body.append(0)
        if reference:
            body[flag_at] |= 1 << bit
        body.extend(payload)
        bit = (bit + 1) % 8

    next_token = len(PREFIX)
    for at in range(end):
        if at - 4080 in tree:
            remove(at - 4080)
        match, n = insert(at)
        if at != next_token:
            continue
        n = min(n, end - at)
        if n >= 2:
            token(True, struct.pack(">H", (match % 4096) << 4 | (n - 2)))
        else:
            n = 1
            token(False, data[at:at + 1])
        next_token += n
    token(True, struct.pack(">H", (end % 4096) << 4))
    crc = zlib.crc32(body, 0xffffffff) ^ 0xffffffff
    return struct.pack("<II4sI", len(body) + 12, len(raw), b"LZFu", crc) + body


def main():
    import pythoncom
    from win32com.mapi import mapi
    rand = random.Random(8713)
    # These distinguish oldest/newest match policies, root partitions, eviction
    # at wrap, and EOF tie-breaking. Compare the entire header and token stream.
    cases = [b"{\\rtf1 hello}", b"abc1abc2abc3abc4", b"A" * 25, b"ABC" * 64]
    cases += [bytes(rand.randrange(65, 65 + j) for _ in range(4100 + j * 1803))
              for j in range(1, 11)]
    mapi.MAPIInitialize(None)
    try:
        for data in cases:
            s = pythoncom.CreateStreamOnHGlobal(0, True)
            wrapped = mapi.WrapCompressedRTFStream(s, mapi.MAPI_MODIFY)
            wrapped.Write(data)
            wrapped.Commit(0)
            del wrapped
            s.Seek(0, 0)
            assert s.Read(2 * len(data) + 80) == compress_rtf(data)
            del s
    finally:
        mapi.MAPIUninitialize()
    print(f"{len(cases)} synthetic RTF inputs: complete compressed streams match")


if __name__ == "__main__":
    main()
