"""Extra source checks for two MSGs whose classic Outlook projections differ.

Usage: python stage4_msg_sources.py WORKER POI_CP1251_MSG SIGNED_MSG NEW_RECEIPT
The receipt contains counts and check results, never names or message text.
"""
from collections import Counter
from email import policy
from email.parser import BytesParser
from pathlib import Path
import json
import re
import struct
import sys

import olefile
from stage4_office_compare import Worker, load, norm, sha


def properties(ole, folder, header_size):
    b = ole.openstream(folder + ["__properties_version1.0"]).read()
    assert len(b) >= header_size and (len(b) - header_size) % 16 == 0
    return {tag: val for tag, _, val, _ in struct.iter_unpack("<4I", b[header_size:])}


def blob(ole, folder, tag):
    return ole.openstream(folder + [f"__substg1.0_{tag:08X}"]).read()


def resource(w, token, url):
    buf = bytearray()
    while True:
        r = w.call("render_resource", token=token, url=url, offset=len(buf), count=65536)
        assert r["status"] == "ok"
        buf.extend(bytes.fromhex(r["data"]["hex"]))
        if not r["data"]["more"]:
            return bytes(buf)


def cp1251(w, path):
    d, _, _ = load(w, path)
    with olefile.OleFileIO(path) as ole:
        p = properties(ole, [], 32)
        subject, plain = (blob(ole, [], tag).decode("cp1251").rstrip("\0")
                          for tag in (0x0037001E, 0x1000001E))
    # Independent public expectations: Apache POI Test7BitCodepage.test7BitEncoding.
    word = "автоматически"
    ctx = w.call("render", nid=1)["data"]
    html = resource(w, ctx["token"], ctx["url"]).decode("utf-8")
    w.call("render_close", token=ctx["token"])
    return {
        "source_encoding_evidence": 0x3FFD0003 not in p and p[0x3FDE0003] == 1251 and p[0x3FF10003] == 1049,
        "stored_subject_and_poi": subject == d["subject"] == f"Subject {word} Subject",
        "stored_plain_and_poi": plain == d["body"] == f"Body {word} Body",
        "rendered_html_and_poi": f"HTML {word}" in html,
        "encoding_notice": d.get("locale_encoding") is True,
    }


def signed(w, path):
    d, env, payloads = load(w, path)
    roles = {1: "to", 2: "cc", 3: "bcc"}
    with olefile.OleFileIO(path) as ole:
        folders = [p for p in ole.listdir(streams=False, storages=True) if len(p) == 1]
        attachments = [p for p in folders if p[0].startswith("__attach_version1.0_#")]
        assert len(attachments) == 1
        raw = blob(ole, attachments[0], 0x37010102)
        root = properties(ole, [], 32)
        roster = []
        for folder in (p for p in folders if p[0].startswith("__recip_version1.0_#")):
            props = properties(ole, folder, 8)
            def string(tag,folder=folder,props=props):
                return blob(ole, folder, tag).decode("utf-16le").rstrip("\0") if tag in props else ""
            role = roles.get(props.get(0x0C150003), "other")
            roster.append((role, string(0x3001001F), string(0x39FE001F) or string(0x3003001F)))

    m = BytesParser(policy=policy.default).parsebytes(raw)
    plain = m.get_body(preferencelist=("plain",))
    parts = [p for p in m.walk() if not p.is_multipart() and
             (p.get_filename() or p.get_content_type() not in ("text/plain", "text/html"))]
    expected = Counter([sha(raw)] + [sha(p.get_payload(decode=True)) for p in parts])
    cid_hashes = Counter(sha(p.get_payload(decode=True)) for p in parts if p["Content-ID"])
    ctx = w.call("render", nid=1)["data"]
    html = resource(w, ctx["token"], ctx["url"])
    urls = set(re.findall(rb"https://mail\.invalid/\d+/image/\d+", html))
    served = Counter(sha(resource(w, ctx["token"], u.decode())) for u in urls)
    w.call("render_close", token=ctx["token"])
    checks = {
        "root_rtf_without_plain": 0x10090102 in root and not ({0x1000001E, 0x1000001F} & root.keys()),
        "signed_mime_unverified": m.get_content_type() == "multipart/signed" and d["security"] == "unverified",
        "stored_envelope": Counter(roster) == Counter((r["role"], r["name"], r["address"]) for r in env),
        "signed_plain": plain is not None and norm(plain.get_content()) == norm(d["body"]),
        "exact_original": sum(x[3] == raw for x in payloads) == 1,
        "all_payloads_and_counts": expected == Counter(x[1] for x in payloads),
        "all_rendered_cids": bool(served) and served == cid_hashes,
    }
    return dict(envelope=len(roster), mime_attachments=len(parts), cid_resources=served.total(), checks=checks)


def main():
    exe, cp, sig, out = map(lambda x: Path(x).resolve(), sys.argv[1:])
    w = Worker(str(exe))
    try:
        w.call("hello")
        receipt = dict(worker=sha(exe.read_bytes()), cp1251=cp1251(w, cp), signed=signed(w, sig))
    finally:
        w.close()
    with out.open("x", encoding="utf-8") as f:
        json.dump(receipt, f, indent=2)
    print(json.dumps(receipt))
    assert all(receipt["cp1251"].values()) and all(receipt["signed"]["checks"].values())


if __name__ == "__main__":
    main()
