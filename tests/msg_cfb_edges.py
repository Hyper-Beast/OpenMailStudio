"""Independent disk checks on a MSG emitted by the main program from synthetic OST data."""
import hashlib
import struct
import subprocess

import olefile


def check_cfb_edges(program, src, digest, root):
    # Item 22 has a 65 MiB by-value attachment. Its disk-spooled payload must
    # not consume the writer's workspace budget for property metadata.
    large = root / "spooled.partial.msg"
    subprocess.run([program, "--export-msg", str(((65537 + 22) << 5) | 4), "--snapshot",
                    digest, src, large, "--comparison-copy"], capture_output=True, check=True, timeout=90)
    with olefile.OleFileIO(str(large), raise_defects=olefile.DEFECT_INCORRECT) as o:
        path = ["__attach_version1.0_#00000000", "__substg1.0_37010102"]
        assert o.get_size(path) == 65 << 20
        with o.openstream(path) as stream:
            block = b"\x42" * (1 << 20)
            for _ in range(65):
                assert stream.read(len(block)) == block
            assert stream.read(1) == b""
    out = root / "cfb-edges.partial.msg"
    item = str(((65537 + 31) << 5) | 4)
    subprocess.run([program, "--export-msg", item, "--snapshot", digest, src, out,
                    "--comparison-copy"], capture_output=True, check=True, timeout=90)
    with olefile.OleFileIO(str(out), raise_defects=olefile.DEFECT_INCORRECT) as o:
        assert (o.dll_version, o.sectorsize, o.minisectorcutoff) == (3, 512, 4096)
        assert o.num_fat_sectors > 109 and o.num_difat_sectors > 0
        fat_ids = []
        with out.open("rb") as f:
            f.seek(76)
            fat_ids.extend(struct.unpack("<109I", f.read(436)))
            sector = o.first_difat_sector
            for _ in range(o.num_difat_sectors):
                assert o.fat[sector] == olefile.DIFSECT
                f.seek((1 + sector) * 512)
                *ids, sector = struct.unpack("<128I", f.read(512))
                fat_ids.extend(i for i in ids if i != olefile.FREESECT)
            assert sector == olefile.ENDOFCHAIN
        assert len(fat_ids) == len(set(fat_ids)) == o.num_fat_sectors
        assert all(o.fat[i] == olefile.FATSECT for i in fat_ids)
        entries = [e for e in o.direntries if e is not None]
        assert len(entries) > 128
        # MS-CFB 2.6.4 permits an all-black tree. All storage/stream names
        # in this fixture are ASCII; the Unicode filenames are stream values.
        seen = set()
        def visit(sid, lo=None, hi=None, red_parent=False):
            if sid == olefile.NOSTREAM:
                return
            assert sid not in seen
            seen.add(sid)
            e = o.direntries[sid]
            assert e.name.isascii() and e.color in (0, 1)
            key = (len(e.name), e.name.upper())
            assert (lo is None or lo < key) and (hi is None or key < hi)
            assert not (red_parent and e.color == 0)
            visit(e.sid_left, lo, key, e.color == 0)
            visit(e.sid_right, key, hi, e.color == 0)
            visit(e.sid_child)
        visit(o.root.sid_child)
        assert seen == {e.sid for e in entries if e.sid != o.root.sid}
        empty = [e for e in entries if e.entry_type == olefile.STGTY_STREAM and not e.size]
        assert empty and all(e.isectStart == olefile.ENDOFCHAIN for e in empty)
        assert o.openstream("__substg1.0_0037001F").read().decode("utf-16-le") == "Edge 😀𠀀"
        for i in range(36):
            owner = f"__attach_version1.0_#{i:08X}"
            name = o.openstream([owner, "__substg1.0_3707001F"]).read().decode("utf-16-le")
            assert name == ("x" * 260 + "𠀀" if i == 0 else "no:ext/😀")
            path = [owner, "__substg1.0_37010102"]
            size = (4095, 4096, 4097, 8 << 20)[i] if i < 4 else 17 + i
            e = o.direntries[o._find(path)]
            assert e.size == size
            mini = size < 4096
            if mini and o.minifat is None:
                o.loadminifat()
            table, width = (o.minifat, 64) if mini else (o.fat, 512)
            sector = e.isectStart
            for _ in range((size + width - 1) // width):
                assert 0 <= sector < len(table)
                sector = table[sector]
            assert sector == olefile.ENDOFCHAIN
            # The generated pattern repeats every 65536 bytes. Check the
            # entire payload, including the tail on both sides of the cutoff.
            pattern = bytes((j * 13 + (j >> 8) + i) & 255 for j in range(min(size, 65536)))
            expected = hashlib.sha256()
            for j in range(0, size, len(pattern)):
                expected.update(pattern[:size - j])
            assert hashlib.sha256(o.openstream(path).read()).digest() == expected.digest()
