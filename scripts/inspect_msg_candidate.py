"""Developer audit of Unicode MSG fixtures, including embedded message attachments.

Requires olefile 0.47. Original MSGs are never modified. Unknown structures fail closed.
Report differences by object and logical property identity; never include mail values.
"""
import argparse
import collections
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import zlib

import olefile

LIMIT = 32 << 20
PROP = "__properties_version1.0"
NAME = "__nameid_version1.0"
SUB = "__substg1.0_"
RECI = "__recip_version1.0_#"
ATT = "__attach_version1.0_#"
WIDTH = {2: 2, 3: 4, 4: 4, 5: 8, 6: 8, 7: 8, 10: 4, 11: 1, 20: 8, 64: 8}
TIMES = {"3007:0040", "3008:0040"}


def need(test, reason):
    if not test:
        raise ValueError(reason)


def names(streams):
    # MS-OXMSG §2.2.3: validate *both* directions and compare names, not store-local IDs.
    table = {k[1]: v for k, v in streams.items() if len(k) == 2 and k[0] == NAME}
    g, e, s = [table.pop(SUB + i) for i in ("00020102", "00030102", "00040102")]
    need(len(g) % 16 == 0 and len(e) % 8 == 0, "name-map alignment")
    guids = [bytes.fromhex(x + "03020000000000c000000000000046") for x in ("28", "29")]
    guids.extend(g[i:i+16] for i in range(0, len(g), 16))
    mapping, reverse = {}, collections.defaultdict(list)
    for i, (value, word, index) in enumerate(struct.iter_unpack("<IHH", e)):
        need(index == i and 1 <= word >> 1 <= len(guids), "name-map index")
        name_hash = value
        if word & 1:
            need(value % 4 == 0 and value + 4 <= len(s), "name-map string offset")
            size, = struct.unpack_from("<I", s, value)
            need(size % 2 == 0 and value + 4 + size <= len(s), "name-map string size")
            raw = s[value+4:value+4+size]
            raw.decode("utf-16-le", errors="strict")
            name_hash = zlib.crc32(raw, 0xffffffff) ^ 0xffffffff
            name = "name-sha256=" + hashlib.sha256(raw).hexdigest()
        else:
            name = f"lid={value:08X}"
        mapping[0x8000 + i] = guids[(word >> 1)-1].hex() + "/" + name
        bucket = 0x1000 + ((name_hash ^ word) % 0x1f)
        reverse[SUB + f"{bucket:04X}0102"].append((name_hash, word, i))
    need(len(set(mapping.values())) == len(mapping), "duplicate mapped identity")
    need(table.keys() == reverse.keys(), "name-map reverse bucket set")
    for key, expected in reverse.items():
        need(sorted(struct.iter_unpack("<IHH", table[key])) == sorted(expected), "name-map reverse entries")
    return mapping


def inspect(path, window, *, candidate=False):
    need(0 < path.stat().st_size <= LIMIT, "file size outside diagnostic scope")
    with olefile.OleFileIO(str(path), raise_defects=olefile.DEFECT_INCORRECT) as ole:
        paths = ole.listdir()
        need(len(paths) <= 8192 and sum(ole.get_size(p) for p in paths) <= LIMIT, "stream budget")
        streams = {tuple(p): ole.openstream(p).read() for p in paths}
        folders = {tuple(f): ole.getclsid(f) for f in ole.listdir(streams=False, storages=True)}
        folders[()] = ole.root.clsid
        need(not ole.parsing_issues, "CFB parsing issues")
    mapping = names(streams)
    headers, props, defects = {}, {}, []
    used = {p for p in streams if p[0] == NAME}
    embedded = SUB + "3701000D"
    referenced = set()
    need(bool(window) and 0 < window[0] <= window[1], "missing save window")
    for loc in sorted(folders):
        if loc == (NAME,):
            continue
        is_message = not loc or loc[-1] == embedded
        if loc:
            parent_message = len(loc) == 1 or loc[-2] == embedded
            need((is_message and len(loc) >= 2 and loc[-2].startswith(ATT)) or
                 (parent_message and loc[-1].startswith((RECI, ATT))), "unsupported object type")
        obj = "/".join(loc) or "message"
        prop = loc + (PROP,)
        used.add(prop)
        data = streams[prop]
        h = (24 if loc else 32) if is_message else 8
        need(len(data) >= h and (len(data)-h) % 16 == 0, "property stream alignment")
        need(data[:8] == bytes(8), "header reserved")
        if is_message:
            nr, na, r, a = struct.unpack_from("<IIII", data, 8)
            need(loc or data[24:32] == bytes(8), "top-level header reserved")
            for pref, count, nxt in ((RECI, r, nr), (ATT, a, na)):
                actual = {f for f in folders if f and f[:-1] == loc and f[-1].startswith(pref)}
                need(count <= 2048 and actual == {loc + (pref + f"{i:08X}",) for i in range(count)}, "object count or numbering")
                need(nxt >= count and (count or nxt == 0), "invalid next object ID")
            headers[obj] = (nr, na, r, a)
        for pos in range(h, len(data), 16):
            tag, flags = struct.unpack_from("<II", data, pos)
            t, pid = tag & 65535, tag >> 16
            key = (mapping[pid] if pid >= 0x8000 else f"{pid:04X}") + f":{t:04X}"
            key = obj + "|" + key
            need(key not in props, "duplicate property")
            payload = data[pos+8:pos+16]
            if t in WIDTH:
                w = WIDTH[t]
                if candidate and any(payload[w:]):
                    defects.append((key, "nonzero fixed reserved"))
                value = payload[:w]
                if not loc and key == "message|340D:0003":
                    # MS-OXMSG 2.1.1.1: only STORE_UNICODE_OK has meaning here.
                    value = int.from_bytes(value, "little") & 0x00040000
                    if not value:
                        defects.append((key, "STORE_UNICODE_OK not set"))
                if not loc and key.split("|", 1)[1] in TIMES:
                    ticks = int.from_bytes(value, "little")
                    if not window[0] <= ticks <= window[1]:
                        defects.append((key, "time outside its own execution window"))
                    value = b"verified separately against save window"
            elif t == 0x000d:
                ref = loc + (embedded,)
                need(loc and loc[-1].startswith(ATT) and tag == 0x3701000d and
                     ref in folders and struct.unpack("<II", payload) == (0xffffffff, 1),
                     "invalid embedded attachment entry")
                referenced.add(ref)
                value = ref
            else:
                need(t in (0x001f, 0x0102, 0x0048, 0x101f), "unsupported property type")
                size, reserved = struct.unpack("<II", payload)
                ref = loc + (SUB + f"{tag:08X}",)
                value = streams[ref]
                used.add(ref)
                if size != len(value) + (2 if t == 31 else 0):
                    defects.append((key, "incorrect variable size"))
                if t == 31:
                    if not value:
                        defects.append((key, "MS-OXMSG 2.4.2.2 zero-length PtypString"))
                    value.decode("utf-16-le", errors="strict")
                if t == 0x48:
                    need(len(value) == 16, "GUID size")
                if t == 0x101f:
                    # MS-OXMSG 2.1.4.2.1.2 / 2.1.4.2.2. Compare the ordered
                    # member payloads, not just the table of their byte lengths.
                    need(size == len(value) and size % 4 == 0, "MV Unicode length table")
                    members = []
                    for i, (length,) in enumerate(struct.iter_unpack("<I", value)):
                        part = loc + (ref[-1] + f"-{i:08X}",)
                        need(part in streams, "missing MV Unicode member")
                        raw = streams[part]
                        need(length == len(raw) and length >= 2 and not length % 2 and
                             raw.endswith(bytes(2)), "MV Unicode member length/terminator")
                        need("\x00" not in raw[:-2].decode("utf-16-le", errors="strict"), "MV Unicode embedded NUL")
                        used.add(part)
                        members.append(raw)
                    value = tuple(members)
                if candidate and reserved:
                    defects.append((key, "nonzero reserved (ordinary by-value fixture)"))
            props[key] = (flags, value)
    need(referenced == {p for p in folders if p and p[-1] == embedded}, "unreferenced embedded storage")
    for ref in referenced:
        key = "/".join(ref[:-1]) + "|3705:0003"
        need(key in props and props[key][1] == bytes((5, 0, 0, 0)), "embedded attachment method")
    need(streams.keys() == used, "unexplained stream outside the property and name maps")
    need("message|340D:0003" in props, "Unicode fixture without PidTagStoreSupportMask")
    return folders, headers, props, defects, set(mapping.values())


def compare(ref, other):
    errors = []
    for label, i in (("storage/class", 0), ("header", 1)):
        if ref[i] != other[i]:
            errors.append((label, "different"))
    if ref[4] != other[4]:
        errors.append(("named identities", "different"))
    a, b = ref[2], other[2]
    for k in sorted(a.keys() | b.keys()):
        if k not in a:
            errors.append((k, "extra"))
        elif k not in b:
            errors.append((k, "missing"))
        else:
            if a[k][0] != b[k][0]:
                errors.append((k, "flags"))
            if a[k][1] != b[k][1]:
                errors.append((k, "value"))
    return errors


def html_evidence(objects, source_bytes, codepage, reader):
    """Verify RTF-encapsulated A/B against either a direct or encapsulated candidate.

    Supply raw PR_HTML and its declared code page from the independently bound source packet.
    Never fill a missing body, strip characters or change a property comparison.
    """
    limit = 1 << 20
    need(0 < len(source_bytes) <= limit and 0 < codepage <= 65535, "source HTML input/CPID")
    encoding = f"cp{codepage}"
    source_text = source_bytes.decode(encoding, errors="strict")
    need(source_text.encode(encoding) == source_bytes, "source code page does not round trip")
    props = [o[2] for o in objects]
    def field(p, key):
        return p["message|" + key][1]
    for p in props:
        need(int.from_bytes(field(p, "3FDE:0003"), "little") == codepage, "HTML code page mismatch")
    rtf_tag, html_tag = "1009:0102", "1013:0102"
    for p in props[:2]:
        need(not any(k.startswith("message|1013:") for k in p), "ambiguous reference body")
    direct = "message|" + html_tag in props[2]
    has_rtf = "message|" + rtf_tag in props[2]
    need(direct != has_rtf and not any(k.startswith("message|1013:") and k != "message|"+html_tag
                                       for k in props[2]), "ambiguous or missing candidate body")
    packed = [field(p, rtf_tag) for p in props[:2]]
    def recover(data):
        need(0 < len(data) <= limit, "compressed body budget")
        out = subprocess.run([reader], input=data, stdout=subprocess.PIPE, timeout=30, check=True)
        need(len(out.stdout) <= limit, "decoded body budget")
        return out.stdout.decode("utf-8", errors="strict")
    recovered = [recover(r) for r in packed]
    checks = dict(reference_rtf_bytes_equal=packed[0] == packed[1],
                  both_decapsulated_html_equal_source=all(t == source_text for t in recovered))
    if direct:
        checks["candidate_html_bytes_equal_source"] = field(props[2], html_tag) == source_bytes
    else:
        candidate = field(props[2], rtf_tag)
        checks["candidate_rtf_bytes_equal_both_references"] = packed[0] == packed[1] == candidate
        checks["candidate_decapsulated_html_bytes_equal_source"] = recover(candidate).encode(encoding) == source_bytes
    return dict(**checks, source_bytes=len(source_bytes), codepage=codepage,
                html_only_passed=all(checks.values()))


def audit(files, windows, *, html=None):
    need(len(files) == len(windows) == 3, "supply A, B and C")
    need(not any(os.path.samefile(files[i], files[j]) for i in range(3) for j in range(i)), "same-file misuse")
    data = [inspect(p, w, candidate=i == 2) for i, (p, w) in enumerate(zip(files, windows))]
    # A hash or a successful parse alone can never set comparison_passed.
    hashes = [hashlib.sha256(p.read_bytes()).hexdigest() for p in files]
    ab, ac, bc = compare(data[0], data[1]), compare(data[0], data[2]), compare(data[1], data[2])
    checks = {"AB": ab, "AC": ac, "BC": bc}
    defects = [x[3] for x in data]
    result = dict(sha256=hashes, hash_equal=len(set(hashes)) == 1, property_counts=[len(x[2]) for x in data],
                  fixture_defects=defects, differences=checks,
                  comparison_passed=not any(checks.values()) and not any(defects))
    if html is not None:
        try:
            result["html_body"] = html_evidence(data, *html)
        except (ValueError, LookupError, OSError, subprocess.SubprocessError) as exc:
            # Keep the full structural verdict if the supplementary reader rejects the fixture.
            result["html_body"] = dict(html_only_passed=False, error=type(exc).__name__)
        result["comparison_passed"] &= result["html_body"]["html_only_passed"]
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs=3, type=Path, metavar="MSG")
    parser.add_argument("--window", type=int, nargs=2, action="append", required=True,
                        metavar=("START_FILETIME", "END_FILETIME"), help="UTC FILETIME ticks, once each for A, B and C")
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--source-html", type=Path, help="Raw PR_HTML from the bound frozen source")
    parser.add_argument("--codepage", type=int, help="PidTagInternetCodepage of that frozen item")
    parser.add_argument("--rtf-html-reader", type=Path, help="Path to the test-only msg_rtf_html_probe")
    args = parser.parse_args()
    html = None
    if any(v is not None for v in (args.source_html, args.codepage, args.rtf_html_reader)):
        if None in (args.source_html, args.codepage, args.rtf_html_reader):
            parser.error("supply --source-html, --codepage and --rtf-html-reader together")
        with args.source_html.open("rb") as src:
            html = (src.read((1 << 20) + 1), args.codepage, args.rtf_html_reader.resolve(strict=True))
    result = audit(args.files, args.window, html=html)
    with args.report.open("x", encoding="utf-8") as out:
        json.dump(result, out, indent=2)
    print("comparison_passed=" + str(result["comparison_passed"]))
    raise SystemExit(0 if result["comparison_passed"] else 2)
