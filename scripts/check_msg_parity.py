"""Compare two independent Outlook Unicode MSG exports, optionally with an OpenMailStudio candidate.

Record the exact classic Outlook build. From the same unmodified test message in the
original store, save twice as "Outlook Message Format - Unicode", using the same file
name in different folders. Do not use a message from a PST rebuilt by the converter
as a reference for the original OST. Supply a candidate from the matching OST snapshot.
The comparison includes all container bytes and does not normalize any properties.
"""
import argparse
from contextlib import ExitStack
from hashlib import sha256
from itertools import combinations
import io
import json
from pathlib import Path
import struct
import sys


def compare_bound_offsets(paths, field_map):
    """Exact physical offsets for the one bound 127-byte A/B capture. No realignment."""
    return _compare_offsets(paths, field_map, expected_bytes=43_008)


def _compare_offsets(paths, field_map, *, expected_bytes):
    chunk = 64 * 1024
    sig = bytes.fromhex("D0 CF 11 E0 A1 B1 1A E1")
    if len(paths) != 3 or any(a.samefile(b) for a, b in combinations(paths, 2)):
        raise ValueError("Supply three distinct A/B/C files.")
    if field_map.stat().st_size > 1024 * 1024:
        raise ValueError("Unexpected field-map size.")
    manifest = json.loads(field_map.read_text(encoding="utf-8-sig"))
    total = manifest["bytes"]
    rows = manifest["bytesByOffset"]
    allowed = {int(row["offset"], 16): (int(row["A"], 16), int(row["B"], 16)) for row in rows}
    if (type(total) is not int or total != expected_bytes or not (len(sig) <= total <= 32 << 20)
            or manifest["fcDifferences"] != 127 or len(rows) != len(allowed) or len(allowed) != 127
            or any(not (0 <= k < total and 0 <= a <= 255 and 0 <= b <= 255 and a != b)
                   for k, (a, b) in allowed.items())):
        raise ValueError("Expected the pinned equal-length references and their 127 unique offsets.")
    hashes = [sha256() for _ in paths]
    sizes = [0, 0, 0]
    mismatch = missing = 0
    first = None
    with ExitStack() as stack:
        files = [stack.enter_context(p.open("rb")) for p in paths]
        for pos in range(0, (32 << 20) + chunk, chunk):
            data = [f.read(chunk) for f in files]
            if not any(data):
                break
            if pos >= 32 << 20:
                raise ValueError("File outside comparison scope.")
            if not pos and any(not d.startswith(sig) for d in data):
                raise ValueError("Invalid CFB signature.")
            for n, d in enumerate(data):
                sizes[n] += len(d)
                hashes[n].update(d)
            a, b, c = data
            if len(a) != len(b) or (a and pos + len(a) > total):
                raise ValueError("Reference lengths do not match the saved capture.")
            for j, (x, y) in enumerate(zip(a, b)):
                i = pos + j
                if x != y:
                    if allowed.get(i) != (x, y):
                        raise ValueError("Unrecorded or altered A/B difference.")
                elif i in allowed:
                    raise ValueError("Recorded A/B difference is absent.")
                elif j >= len(c):
                    missing += 1
                elif x != c[j]:
                    mismatch += 1
                    if first is None:
                        first = i
    digests = [h.hexdigest() for h in hashes]
    if sizes[:2] != [total, total] or digests[:2] != [
            manifest[k].lower() for k in ("sha256A", "sha256B")]:
        raise ValueError("Reference hashes or lengths do not match the original A/B capture.")
    return dict(reference_bytes=total, candidate_bytes=sizes[2], allowed_offsets=len(allowed),
                required_stable_bytes=total-len(allowed),
                matching_stable_bytes=total-len(allowed)-mismatch-missing,
                stable_mismatches_in_overlap=mismatch,
                first_stable_mismatch_in_overlap=first, missing_stable_bytes=missing,
                missing_tail_bytes=max(0, total-sizes[2]), extra_tail_bytes=max(0, sizes[2]-total),
                sha256=digests, stable_offsets_passed=sizes[2] == total and mismatch == 0)


def _root_save_times(raw):
    """Locate the two inline values by parsing the CFB and MS-OXMSG 2.4 property stream."""
    try:
        import olefile
    except ImportError as exc:
        raise ValueError("Comparing save times separately requires olefile.") from exc
    with olefile.OleFileIO(io.BytesIO(raw), raise_defects=olefile.DEFECT_INCORRECT) as ole:
        def chain(start, table, count):
            result = []
            seen = set()
            while start != olefile.ENDOFCHAIN:
                if start >= len(table) or start in seen or len(result) >= count:
                    raise ValueError("Invalid allocation chain for root property stream.")
                result.append(start)
                seen.add(start)
                start = table[start]
            if len(result) != count:
                raise ValueError("Incorrect allocation length for root property stream.")
            return result

        entry = ole.direntries[ole._find("__properties_version1.0")]
        sec, mini = ole.sectorsize, ole.minisectorsize
        # The bound capture uses v3/512 and all its root properties fit in a small
        # stream. Handle a regular candidate property stream as well.
        if sec != 512 or mini != 64 or not 32 <= entry.size <= len(raw) or (entry.size-32) % 16:
            raise ValueError("Unexpected root property stream format.")
        small = entry.size < ole.minisectorcutoff
        unit = mini if small else sec
        if small:
            ole.loadminifat()
            if ole.root.size > len(raw):
                raise ValueError("Invalid root mini-stream length.")
            container = chain(ole.root.isectStart, ole.fat, (ole.root.size+sec-1)//sec)
        slots = chain(entry.isectStart, ole.minifat if small else ole.fat, (entry.size+unit-1)//unit)
        def physical(pos):
            slot, within = divmod(pos, unit)
            n = slots[slot]
            if small:
                q = n*mini + within
                if q >= ole.root.size:
                    raise ValueError("Mini-sector outside root mini-stream.")
                k, within = divmod(q, sec)
                n = container[k]
            off = (n+1)*sec + within
            if off >= len(raw):
                raise ValueError("Property byte outside the file.")
            return off

        props = ole.openstream("__properties_version1.0").read()
        result = {}
        for j in range(32, len(props), 16):
            tag, = struct.unpack_from("<I", props, j)
            if tag >> 16 not in (0x3007, 0x3008):
                continue
            if tag & 0xffff != 0x40 or tag in result:
                raise ValueError("Wrong type or duplicate top-level save time.")
            offsets = tuple(physical(i) for i in range(j+8, j+16))
            value = props[j+8:j+16]
            if bytes(raw[i] for i in offsets) != value:
                raise ValueError("Property value and physical location disagree.")
            result[tag] = (offsets, int.from_bytes(value, "little"))
        if len(result) != 2 or ole.parsing_issues:
            raise ValueError("Missing top-level save time or invalid compound file.")
        return result


def compare_separate_save_times(paths, field_map, window):
    return _separate_times(paths, compare_bound_offsets(paths, field_map), window)


def _separate_times(paths, strict, window):
    if not 0 < window[0] <= window[1]:
        raise ValueError("Expected the candidate's recorded start and end FILETIME.")
    blobs = []
    for path, digest in zip(paths, strict["sha256"]):
        with path.open("rb") as f:
            blob = f.read((32 << 20) + 1)
        if len(blob) > 32 << 20 or sha256(blob).hexdigest() != digest:
            raise ValueError("Input changed during comparison.")
        blobs.append(blob)
    a, b, c = blobs
    ta, tb, tc = map(_root_save_times, blobs)
    def slots(times):
        return {tag: pair[0] for tag, pair in times.items()}
    if slots(ta) != slots(tb):
        raise ValueError("The original save-time fields are not at the same offsets.")
    # Ignore only additional reference value bytes. Never ignore bytes at some
    # other location just because an incorrectly laid-out candidate calls them a time.
    extra = {i for offsets, _ in ta.values() for i in offsets if a[i] == b[i]}
    if len(extra) != 10:
        raise ValueError("Unexpected overlap with the original 127-offset capture.")
    mismatch = strict["stable_mismatches_in_overlap"] - sum(i < len(c) and a[i] != c[i] for i in extra)
    missing = strict["missing_stable_bytes"] - sum(i >= len(c) for i in extra)
    required = strict["required_stable_bytes"] - len(extra)
    placement = slots(ta) == slots(tc)
    in_window = all(window[0] <= value <= window[1] for _, value in tc.values())
    same_length = len(a) == len(c)
    return dict(original_127_offset_comparison=strict, size_matches=same_length,
                required_other_bytes=required, matching_other_bytes=required-mismatch-missing,
                other_mismatches_in_overlap=mismatch, missing_other_bytes=missing,
                save_times_at_reference_positions=placement, save_times_in_actual_window=in_window,
                size_and_non_time_passed=same_length and placement and in_window and mismatch == 0)


def first_difference(a, b):
    for pos, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return pos
    return min(len(a), len(b))  # one chunk ends here


def compare(paths):
    for left, right in combinations(paths, 2):
        if left.samefile(right):
            raise ValueError("Use distinct files. Export the Outlook item twice; do not copy it.")
    hashes = [sha256() for _ in paths]
    sizes = [0] * len(paths)
    differences = [None] * (len(paths) - 1)
    chunk_size = 1024 * 1024
    with ExitStack() as stack:
        files = [stack.enter_context(p.open("rb")) for p in paths]
        offset = 0
        while True:
            chunks = [f.read(chunk_size) for f in files]
            if not offset:
                # A signature check catches empty files and obvious mix-ups; this is not an MSG parser.
                signature = bytes.fromhex("D0 CF 11 E0 A1 B1 1A E1")
                if not all(c.startswith(signature) for c in chunks):
                    raise ValueError("An input is empty or lacks the compound-file signature of a MSG.")
            if not any(chunks):
                break
            for i, data in enumerate(chunks):
                hashes[i].update(data)
                sizes[i] += len(data)
                if i and differences[i - 1] is None and data != chunks[0]:
                    differences[i - 1] = offset + first_difference(chunks[0], data)
            offset += chunk_size
    for label, digest, size in zip(("outlook_a", "outlook_b", "candidate"), hashes, sizes):
        print(f"{label}: {size} bytes, SHA-256 {digest.hexdigest()}")
    if differences[0] is not None:
        print(f"BASELINE DIFFERS: first differing byte offset {differences[0]}. No candidate verdict.")
        return 1
    if len(paths) == 2:
        print("BASELINE MATCH: these two Outlook exports are byte-identical. No candidate tested.")
        return 0
    if differences[1] is not None:
        print(f"CANDIDATE DIFFERS: first differing byte offset {differences[1]}.")
        return 1
    print("EXACT MATCH: candidate is byte-identical to both Outlook exports for this item.")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("outlook_a", type=Path, help="First Outlook Save As (Unicode MSG)")
    parser.add_argument("outlook_b", type=Path, help="Second save of the same unmodified item")
    parser.add_argument("candidate", type=Path, nargs="?", help="Optional native export of that item")
    parser.add_argument("--stable-offsets", type=Path, metavar="FIELD_MAP",
                        help="Compare C to the exact stable bytes of the bound 127-offset capture")
    parser.add_argument("--separate-save-times", nargs=2, type=int, metavar=("START", "END"),
                        help="With --stable-offsets, verify both top-level save times at their original "
                             "positions against C's actual FILETIME window instead of Outlook's old clock")
    args = parser.parse_args()
    paths = [args.outlook_a, args.outlook_b]
    if args.candidate is not None:
        paths.append(args.candidate)
    try:
        if args.separate_save_times is not None:
            if args.stable_offsets is None:
                raise ValueError("--separate-save-times requires the original --stable-offsets map.")
            result = compare_separate_save_times(paths, args.stable_offsets, args.separate_save_times)
            print(json.dumps(result, indent=2))
            return 0 if result["size_and_non_time_passed"] else 1
        if args.stable_offsets is not None:
            result = compare_bound_offsets(paths, args.stable_offsets)
            print(json.dumps(result, indent=2))
            return 0 if result["stable_offsets_passed"] else 1
        return compare(paths)
    except (OSError, ValueError, TypeError, KeyError, AttributeError) as exc:
        print(f"Input error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
