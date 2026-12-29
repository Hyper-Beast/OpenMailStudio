"""Time two searches in one fresh read-only worker; emit counters, not mailbox text."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from browse_worker_test import Worker


def measure(worker, field, word):
    def ok(op, **args):
        reply = worker.call(op, **args)
        if reply["status"] != "ok":
            raise RuntimeError((op, reply["data"].get("code")))
        return reply["data"]

    including_body = field == "including-body"
    args = {} if including_body else {"criteria": {field: word}}
    before = ok("stats")
    start = time.perf_counter()
    p = ok("search", query=word if including_body else "", nid=0, include_body=including_body, **args)
    first_ms = None
    while not p["finished"]:
        p = ok("search_step", token=p["token"])
        if p["matches"] and first_ms is None:
            first_ms = round(1000 * (time.perf_counter() - start))
    elapsed_ms = round(1000 * (time.perf_counter() - start))
    after = ok("stats")
    ids = []
    for i in range(0, p["matches"], 64):
        ids.extend(row["nid"] for row in ok("search_page", token=p["token"], offset=i, count=64)["items"])
    if len(set(ids)) != len(ids) or len(ids) != p["matches"]:
        raise RuntimeError("duplicate or missing result")
    counters = ("pc_reads", "value_reads", "body_reads", "block_reads", "attachment_payload_reads",
                "recipient_table_reads", "header_cache_hits", "parallel_bodies")
    return dict(field=field, elapsed_ms=elapsed_ms, first_ms=first_ms, matches=len(ids),
                incomplete=p["incomplete"], scanned=p["scanned"],
                id_sha256=hashlib.sha256(b"".join(n.to_bytes(4,"little") for n in sorted(ids))).hexdigest(),
                counters={k: after[k] - before[k] for k in counters if k in after},
                session_peak_queued_input_bytes=after.get("parallel_peak_bytes"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ost", type=Path)
    parser.add_argument("field", choices=("subject", "from", "to", "cc", "bcc", "including-body"))
    parser.add_argument("word", nargs=2, help="first keyword, then a different keyword")
    parser.add_argument("--worker", type=Path, default=ROOT / "build/OpenMailStudio/Release/openmailstudio-cli.exe")
    args = parser.parse_args()
    w = Worker(str(args.worker.resolve()), receive_timeout=120)
    try:
        w.call("hello")
        if w.call("open", path=str(args.ost.resolve()))["status"] != "ok":
            raise RuntimeError("could not open OST")
        for i, word in enumerate(args.word, 1):
            print(json.dumps(dict(run=i, **measure(w, args.field, word))), flush=True)
    finally:
        w.close()


if __name__ == "__main__":
    main()
