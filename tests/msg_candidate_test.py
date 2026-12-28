"""Synthetic-only diagnostic writer and comparator regressions; requires olefile 0.47."""
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import inspect_msg_candidate as audit
import check_msg_parity as parity
from msg_cfb_edges import check_cfb_edges


def ticks():
    return 116444736000000000 + time.time_ns() // 100


def check_stable_offsets(root):
    # A change at one unlisted offset fails even when the total is far below 127.
    # The allowed interval crosses a read boundary; the oracle is independent of C.
    a, b, c, record = [root / n for n in ("raw-a", "raw-b", "raw-c", "field-map.json")]
    left = bytearray(bytes.fromhex("D0CF11E0A1B11AE1")) + bytearray(65640)
    right = left.copy()
    offsets = range(65485, 65485 + 127)
    for i in offsets:
        right[i] = 255
    a.write_bytes(left)
    b.write_bytes(right)
    manifest = dict(bytes=len(left), fcDifferences=127, sha256A=hashlib.sha256(left).hexdigest(),
                    sha256B=hashlib.sha256(right).hexdigest(),
                    bytesByOffset=[dict(offset=hex(i), A="00", B="FF") for i in offsets])
    record.write_text(json.dumps(manifest))
    def check(blob):
        c.write_bytes(blob)
        return parity._compare_offsets([a,b,c], record, expected_bytes=len(left))
    mixed = left.copy()
    mixed[offsets.start:offsets.stop] = b"\xa5" * 127
    assert check(mixed)["stable_offsets_passed"]
    try:
        parity.compare_bound_offsets([a,b,c], record)
    except ValueError:
        pass
    else:
        raise AssertionError("formal check accepted a capture of the wrong length")
    changed = left.copy()
    changed[offsets.start-1] = 1
    bad = check(changed)
    assert not bad["stable_offsets_passed"] and bad["stable_mismatches_in_overlap"] == 1
    assert bad["first_stable_mismatch_in_overlap"] == offsets.start-1
    short = check(mixed[:65536])
    assert not short["stable_offsets_passed"] and short["missing_stable_bytes"] == len(left)-offsets.stop
    long = check(mixed+b"\0")
    assert not long["stable_offsets_passed"] and long["extra_tail_bytes"] == 1
    # Even editing the same stable byte in both references cannot redefine the oracle.
    right[100] = left[100] = 2
    a.write_bytes(left)
    b.write_bytes(right)
    try:
        check(mixed)
    except ValueError:
        pass
    else:
        raise AssertionError("replaced A/B capture accepted")

    # Production-sized synthetic capture. Even the absent final byte being
    # individually exempt cannot make a truncated file pass the length gate.
    aa = left[:43_008]
    bb = aa.copy()
    cc = aa.copy()
    allowed = range(len(aa) - 127, len(aa))
    for i in allowed:
        bb[i], cc[i] = 0xff, 0xa5
    a.write_bytes(aa)
    b.write_bytes(bb)
    c.write_bytes(cc)
    record.write_text(json.dumps(dict(bytes=len(aa), fcDifferences=127,
        sha256A=hashlib.sha256(aa).hexdigest(), sha256B=hashlib.sha256(bb).hexdigest(),
        bytesByOffset=[dict(offset=hex(i), A="00", B="FF") for i in allowed])))
    verdict = parity.compare_bound_offsets([a,b,c], record)
    assert verdict["stable_offsets_passed"] and verdict["matching_stable_bytes"] == 42_881
    c.write_bytes(cc[:-1])
    verdict = parity.compare_bound_offsets([a,b,c], record)
    assert not verdict["stable_offsets_passed"] and verdict["missing_stable_bytes"] == 0


def check_separate_save_times(root, synthetic):
    raw = synthetic.read_bytes()
    fields = parity._root_save_times(raw)
    a, b, c, manifest = [root / f"time-case-{x}" for x in ("a", "b", "c", "map.json")]
    paths = [a,b,c]
    with audit.olefile.OleFileIO(str(synthetic)) as o:
        free = list(o.fat).index(0xffffffff)
        free_start = (free+1)*o.sectorsize
    # The 121 non-time differences are all in a synthetic FREESECT; another
    # three bytes per FILETIME vary. Never use mail fixtures for this regression.
    left, right, candidate = map(bytearray, (raw, raw, raw))
    for i in range(free_start, free_start+121):
        right[i] ^= 0x55
    stamp = ticks()
    for positions, _ in fields.values():
        for j, i in enumerate(positions):
            right[i] ^= 0xff if j in (1,2,3) else 0
            candidate[i] = (stamp >> (j*8)) & 255
    # Force a difference in a stable time byte (independent of the system clock).
    for positions, _ in fields.values():
        for blob in (left,right):
            blob[positions[0]] = (stamp ^ 1) & 255
    a.write_bytes(left)
    b.write_bytes(right)
    rows = [dict(offset=hex(i), A=f"{x:02X}", B=f"{y:02X}")
            for i,(x,y) in enumerate(zip(left,right)) if x!=y]
    assert len(rows)==127
    manifest.write_text(json.dumps(dict(bytes=len(raw), fcDifferences=127, bytesByOffset=rows,
        sha256A=hashlib.sha256(left).hexdigest(), sha256B=hashlib.sha256(right).hexdigest())))
    def judge(data, window):
        c.write_bytes(data)
        strict = parity._compare_offsets(paths, manifest, expected_bytes=len(raw))
        return parity._separate_times(paths, strict, window)
    same = judge(candidate, (stamp,stamp))
    assert same["size_and_non_time_passed"] and not same["original_127_offset_comparison"]["stable_offsets_passed"]
    assert not judge(candidate, (stamp+1,stamp+10))["save_times_in_actual_window"]
    altered = candidate.copy()
    first,second = [fields[k][0][0]-8 for k in (0x30070040,0x30080040)]
    altered[first+4] ^= 1  # only change a property flag
    bad = judge(altered, (stamp,stamp))
    assert bad["other_mismatches_in_overlap"]==1 and not bad["size_and_non_time_passed"]
    # Both types and actual values remain valid, but exchanging the two entries
    # moves their tags and their value locations.
    altered = candidate.copy()
    altered[first:first+16],altered[second:second+16] = candidate[second:second+16],candidate[first:first+16]
    bad = judge(altered, (stamp,stamp))
    assert bad["save_times_in_actual_window"] and not bad["save_times_at_reference_positions"]
    assert not bad["size_and_non_time_passed"]


def check_html_evidence(reader):
    source = "<p>中文</p>".encode("cp936")
    escapes = "".join("\\'%02x" % b for b in "中文".encode("cp936"))
    raw = (r"{\rtf1\ansi\ansicpg936\fromhtml1{\*\htmltag <p>}" + escapes +
           r"{\*\htmltag </p>}}").encode("ascii")
    packed = struct.pack("<IIII", len(raw) + 12, len(raw), 0x414c454d, 0) + raw
    cp = {"message|3FDE:0003": (6, (936).to_bytes(4, "little"))}
    def fixture(key, value):
        return (None, None, {**cp, key: (6, value)})
    rtf = fixture("message|1009:0102", packed)
    def inspect(candidate):
        return audit.html_evidence((rtf, rtf, fixture("message|1013:0102", candidate)),
                                   source, 936, reader)
    assert inspect(source)["html_only_passed"]
    bad = inspect(source.replace(b"<p>", b"<b>"))
    assert bad["both_decapsulated_html_equal_source"] and not bad["html_only_passed"]
    altered = source.replace(b"p", b"b")
    bad = audit.html_evidence((rtf, rtf, fixture("message|1013:0102", altered)), altered, 936, reader)
    assert bad["candidate_html_bytes_equal_source"] and not bad["html_only_passed"]
    exact = audit.html_evidence((rtf, rtf, rtf), source, 936, reader)
    assert exact["html_only_passed"] and exact["candidate_rtf_bytes_equal_both_references"]
    # A different, valid RTF with an ignored destination decapsulates to the
    # same HTML. Only the compressed-stream comparison should reject it.
    other = raw[:-1] + b"{\\*\\unrecognized x}}"
    other_packet = struct.pack("<IIII", len(other) + 12, len(other), 0x414c454d, 0) + other
    changed = audit.html_evidence((rtf, rtf, fixture("message|1009:0102", other_packet)),
                                  source, 936, reader)
    assert changed["candidate_decapsulated_html_bytes_equal_source"]
    assert not changed["candidate_rtf_bytes_equal_both_references"] and not changed["html_only_passed"]


def main(exe, builder, reader, program):
    check_html_evidence(reader)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        check_stable_offsets(root)
        src = root / "synthetic.ost"
        subprocess.run([builder, src, "--msg-edges"], check=True)
        digest = hashlib.sha256(src.read_bytes()).hexdigest()
        check_cfb_edges(program, src, digest, root)
        nid = str(((65537 + 10) << 5) | 4)
        a, b, c = (root / (x + ".msg") for x in "ABC")
        def emit(out, sha=digest):
            return subprocess.run([exe, sha, nid, src, out], capture_output=True, timeout=30)
        assert emit(c, "0"*64).returncode and not c.exists()
        windows = []
        for p in (a,b,c):
            start = ticks()
            assert emit(p).returncode == 0
            windows.append((start, ticks()))
        frozen = a.read_bytes()
        assert emit(a).returncode and a.read_bytes() == frozen
        parsed = audit.inspect(a, windows[0], candidate=True)
        main_copy = root / "main.partial.msg"
        start = ticks()
        command = [program, "--export-msg", nid, "--snapshot", digest, src, main_copy, "--comparison-copy"]
        result = subprocess.run(command, capture_output=True, timeout=30)
        assert result.returncode == 0 and b"content_acceptance=NOT_VERIFIED" in result.stdout
        main_props = audit.inspect(main_copy, (start,ticks()), candidate=True)[2]
        check_separate_save_times(root, main_copy)
        for i in range(2):
            assert main_props[f"__attach_version1.0_#{i:08X}|340D:0003"] == (2,(0x40e79).to_bytes(4,"little"))
        for key, value in parsed[2].items():
            if key in {"message|0E02:001F", "message|0E03:001F"}:
                assert main_props[key] == (2,value[1])
            elif not key.endswith("|340D:0003"):
                assert main_props[key] == value, key
        # A separate provider-created synthetic MSG exhibits Reserved=3 for Unicode entries.
        assert b"unicode_reserved" in result.stderr
        with audit.olefile.OleFileIO(str(main_copy)) as native:
            assert [e.name for e in native.direntries[1:3]] == [audit.PROP, audit.NAME]
            # Independent classic Outlook SaveAs on synthetic messages with 0, 1
            # and 3 attachments left two FREESECTs before directory and FAT.
            # This is observed provider layout, not an MS-CFB validity rule.
            assert native.first_dir_sector == 2 and list(native.fat[:2]) == [0xFFFFFFFF] * 2
            assert native.fat[3] == 0xFFFFFFFD
            # In three independent synthetic Outlook re-saves with a short subject,
            # the finalized normalized subject starts the mini-stream. This tests
            # the write sequence independently of any absolute mailbox file offset.
            normalized = native.direntries[native._find("__substg1.0_0E1D001F")]
            assert 0 < normalized.size < native.minisectorcutoff and normalized.isectStart == 0
            head = (normalized.size + native.minisectorsize - 1) // native.minisectorsize
            for group in ("0E02", "0E03", "0E04"):
                stream = "__substg1.0_" + group + "001F"
                if native.exists(stream) and native.get_size(stream):
                    entry = native.direntries[native._find(stream)]
                    assert entry.isectStart == head
                    head += (entry.size + native.minisectorsize - 1) // native.minisectorsize
            # Independent synthetic saves retain the previous directory/FAT in the
            # freed pair, before the root MSG class was set. Check the relationship
            # to *this* export's live metadata, never compare with mailbox bytes.
            raw = main_copy.read_bytes()
            prev, active = raw[512:1024], raw[1536:2048]
            assert prev[:80] == active[:80] and prev[80:96] == bytes(16)
            assert prev[96:108] == active[96:108] and prev[116:] == active[116:]
            oldfat, fat = (list(struct.unpack_from("<128I", raw, pos)) for pos in (1024, 2048))
            assert oldfat == [fat[2], fat[3], fat[0], fat[1], *fat[4:]]
            paths = sorted(native.listdir(streams=True, storages=True), key=native._find)
            displays = [[f"__substg1.0_{tag:04X}001F"] for tag in (0x0e04, 0x0e03, 0x0e02)]
            tables = sorted((p for p in paths if len(p) == 1 and p[0].startswith(audit.RECI)))
            tables += sorted((p for p in paths if len(p) == 1 and p[0].startswith(audit.ATT)))
            prefix = [[audit.PROP], [audit.NAME]] + [p for p in displays if p in paths] + tables
            assert paths[:len(prefix)] == prefix
            assert [p for p in paths if len(p) == 2 and p[-1] == audit.PROP] == [
                p + [audit.PROP] for p in reversed(tables)]
            # Outlook allocates the nonempty child property streams in reverse
            # object order within the mini-stream. Directory IDs alone cannot
            # detect a writer that puts the attachment bytes in the wrong blocks.
            mini = [native.direntries[native._find(p + [audit.PROP])].isectStart for p in tables]
            assert len(mini) >= 2 and all(a > b for a,b in zip(mini, mini[1:])), mini
            for p in tables:
                assert next(path for path in paths if path[:-1] == p) == p + [audit.PROP]
            for owner, header, expected in [
                    ([], 32, [0x3007, 0x3008, 0x0ff7, 0x0ff4, 0x340d, 0x0e04, 0x0e03, 0x0e02]),
                    *((p, 8, [0x0e21, 0x0ffe, 0x0ff4, 0x0ff7, 0x3705, 0x370b, 0x340d, 0x0ff9])
                      for p in tables if p[0].startswith(audit.ATT))]:
                raw_props = native.openstream(owner + [audit.PROP]).read()[header:]
                ids = [tag >> 16 for tag, _, _ in struct.iter_unpack("<II8s", raw_props)]
                prefix = [pid for pid in expected if pid in ids]
                assert ids[:len(prefix)] == prefix
                if owner:
                    children = [path[-1] for path in paths if path[:-1] == owner]
                    assert children[:2] == [audit.PROP, "__substg1.0_0FF90102"]
        assert subprocess.run(command, capture_output=True, timeout=30).returncode != 0
        command[-2] = root / "unmarked.msg"
        assert subprocess.run(command, capture_output=True, timeout=30).returncode != 0
        assert not command[-2].exists()
        props = parsed[2]
        def integer(key):
            return int.from_bytes(props[key][1], "little")
        # Item 10 has both plain and Unicode HTML. Neither proves which is native.
        assert {"message|1000:001F", "message|1013:001F"} <= props.keys()
        assert "message|1016:0003" not in props
        # No access metadata in the source: the exporter's snapshot objects support read only.
        for obj in ["message|", *(f"__attach_version1.0_#{i:08X}|" for i in range(2))]:
            assert props[obj + "0FF4:0003"] == (2, b"\x02\0\0\0")
            assert props[obj + "0FF7:0003"] == (2, bytes(4))
        assert props["message|0E1D:001F"][1] == props["message|0037:001F"][1]
        for i in range(2):
            obj = f"__attach_version1.0_#{i:08X}|"
            assert integer(obj + "0E21:0003") == i and integer(obj + "0FFE:0003") == 7
            # A standalone attachment has its own durable, read-only binary key within the MSG.
            assert props[obj + "0FF9:0102"] == (2, i.to_bytes(4, "little"))
            assert props[obj + "340D:0003"] == (2, (0x40000).to_bytes(4, "little"))
        rows = [v[1] for k,v in props.items() if k.startswith("__recip") and k.endswith("|3000:0003")]
        assert len(rows) == len(set(rows)) == 3
        # OST row bookkeeping and server storage charges are not properties of the new file.
        instance_keys = []
        for i in range(3):
            obj = f"__recip_version1.0_#{i:08X}|"
            assert obj + "67F2:0003" not in props and obj + "67F3:0003" not in props
            instance_keys.append(props[obj + "0FF6:0102"][1])
        assert len(set(instance_keys)) == 3 and all(len(k) == 4 for k in instance_keys)
        assert "message|0E08:0003" not in props
        assert not any(k.endswith("|0E20:0003") for k in props if k.startswith("__attach"))
        # The fixture explicitly supplies HasAttachments; do not replace it with the flags bit.
        assert integer("message|0E1B:000B") == 1
        # The single-body cases cover plain, binary HTML and Unicode HTML.
        for index, body, native in [(4, "1000:001F", 1), (12, "1013:0102", 3),
                                    (24, "1013:001F", 3)]:
            target = root / f"single-{index}.msg"
            item = str(((65537 + index) << 5) | 4)
            start = ticks()
            subprocess.run([exe, digest, item, src, target], check=True, capture_output=True)
            fields = audit.inspect(target, (start, ticks()), candidate=True)[2]
            assert "message|" + body in fields
            assert int.from_bytes(fields["message|1016:0003"][1], "little") == native
        assert parsed[2]["message|0037:001F"][1].decode("utf-16-le") == "同名邮件 — Synthetic mail"
        assert any(k.endswith("|3701:0102") and v[1] == b"\x89PNG\r\n\x1a\n\x00\x01\x02\x03" for k,v in parsed[2].items())
        assert audit.audit((a,b,c),windows)["comparison_passed"]
        assert not audit.audit((a,b,c), [*windows[:2], (1,2)])["comparison_passed"]
        try: audit.audit((a,a,c),windows)
        except ValueError: pass
        else: raise AssertionError("same file accepted")
        short=root/"short.msg";short.write_bytes(b"\xd0\xcf")
        try: audit.audit((a,b,short),windows)
        except (OSError,ValueError): pass
        else: raise AssertionError("truncated file accepted")
        stream="__attach_version1.0_#00000000/__substg1.0_37010102"
        with audit.olefile.OleFileIO(str(c),write_mode=True) as ole:
            data=bytearray(ole.openstream(stream).read())
            data[len(data)//2]^=1
            ole.write_stream(stream,bytes(data))
        diff=audit.audit((a,b,c),windows)
        assert diff["differences"]["AC"] == [("__attach_version1.0_#00000000|3701:0102","value")]
        assert not diff["comparison_passed"]
        shutil.copyfile(a,c)
        assert audit.audit((a,b,c),[windows[0],windows[1],windows[0]])["comparison_passed"]


if __name__ == "__main__":
    main(*sys.argv[1:])
