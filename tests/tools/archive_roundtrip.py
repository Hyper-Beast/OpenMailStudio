"""Local pypff audit for a complete selective conversion, yearly split and merge.

Only aggregate counts are printed. Use with a frozen copy and trusted QA outputs.
No message data or per-item digests are saved. --memory avoids DrvFS random reads.
"""
import argparse
from collections import Counter
from hashlib import sha256
import os
import shutil
import json
from pathlib import Path

import pypff


def rows(path):
    with Path(str(path) + '.items.jsonl').open(encoding='utf-8') as log:
        for line in log:
            yield json.loads(line)


def fingerprint(message, stats):
    # Compare raw MAPI values instead of normalizing text or decoding body HTML.
    fields = {}
    has_attachments = None
    for entry in message.record_sets[0].entries:
        if entry.entry_type == 0x0e07:
            has_attachments = bool(int.from_bytes(entry.data, 'little') & 0x10)
        if entry.entry_type in (0x0037, 0x0c1a, 0x0c1f, 0x0e06, 0x0039, 0x1000, 0x1009, 0x1013):
            fields[entry.entry_type] = sha256(entry.data or b'').digest()
    payloads = []
    try:
        count = message.number_of_attachments
    except OSError as exc:
        # Some libpff versions probe the attachment table even without local
        # descriptors. Keep these separate and require flags AND ledger agreement.
        if 'invalid local descriptors node' in str(exc) and has_attachments is False:
            stats['no_table_flag_clear'] += 1
            return fields, None
        raise
    for i in range(count):
        attachment = message.get_attachment(i)
        method = next((int.from_bytes(e.data, 'little') for e in attachment.record_sets[0].entries
                       if e.entry_type == 0x3705), None)
        stats['attachments'] += 1
        if method != 1:
            stats['non_file'] += 1
            payloads.append((method, None))
            continue
        remaining = attachment.size
        stats['attachment_bytes'] += remaining
        blob = sha256()
        while remaining:
            data = attachment.read_buffer(min(remaining, 1 << 20))
            assert data and len(data) <= remaining
            blob.update(data)
            remaining -= len(data)
        payloads.append((method, blob.digest()))
    return fields, payloads


def inspect(path, memory):
    store = pypff.file()
    stream = None
    if memory:
        stream = os.fdopen(os.memfd_create('local-qa'), 'w+b')
        with path.open('rb') as data:
            shutil.copyfileobj(data, stream, 1 << 20)
        stream.flush()
        path = '/proc/self/fd/' + str(stream.fileno())
    store.open(str(path))
    messages = {}
    stats = Counter()
    try:
        queue = [(store.root_folder, ())]
        while queue:
            folder, route = queue.pop()
            queue.extend((child, route + (n,)) for n, child in enumerate(folder.sub_folders))
            stats['folders'] += 1
            for index in range(folder.number_of_sub_messages):
                fresh = None
                try:
                    try:
                        msg = folder.get_sub_message(index)
                    except OSError:
                        # libpff 20231205 sometimes reports a different bad type on
                        # different rows after large sequential walks. Reopen once,
                        # check the exact parent and position, never skip the row.
                        stats['independent_reopens'] += 1
                        fresh = pypff.file()
                        fresh.open(str(path))
                        parent = fresh.root_folder
                        for child in route:
                            parent = parent.get_sub_folder(child)
                        assert parent.identifier == folder.identifier
                        assert parent.number_of_sub_messages == folder.number_of_sub_messages
                        msg = parent.get_sub_message(index)
                    assert msg.identifier not in messages
                    messages[msg.identifier] = (folder.identifier, *fingerprint(msg, stats))
                finally:
                    if fresh is not None:
                        fresh.close()
        print('inventory', len(messages), dict(stats), flush=True)
        return messages
    finally:
        store.close()
        if stream is not None:
            stream.close()


def compare(path, sources, memory):
    result = inspect(path, memory)
    parents, mapped = {}, set()
    declared = {}
    for row in rows(path):
        if row['kind'] == 'item':
            assert row['source'] == row['committed']
            declared[row['output_nid']] = row['committed']['attachments']
    seen = [set() for _ in sources]
    errors = Counter()
    for row in rows(path):
        if row['kind'] == 'folder_map':
            parents[row['source'], row['nid']] = row['output']
        if row['kind'] != 'item_map':
            continue
        i, nid, dst = row['source'], row['nid'], row['output']
        assert row['status'] == 'converted' and nid not in seen[i] and dst not in mapped
        seen[i].add(nid)
        mapped.add(dst)
        if nid not in sources[i] or dst not in result:
            errors['missing'] += 1
            continue
        parent, old, attachments = sources[i][nid]
        target, new, payloads = result[dst]
        if parent != row['folder'] or parents[i, parent] != target:
            errors['parent'] += 1
        for key in old.keys() | new.keys():
            if old.get(key) != new.get(key):
                errors[hex(key)] += 1
        if (payloads is None or attachments is None) and declared[dst] != 0:
            errors['unverified_attachments'] += 1
        if (payloads or []) != (attachments or []):
            errors['attachments'] += 1
    print('mapped', len(mapped), 'discrepancies', dict(errors), flush=True)
    assert mapped == result.keys() == declared.keys() and not errors
    return result, seen


def audit(root, memory, select_only):
    source = inspect(root / 'copy.ost', memory)
    converted, seen = compare(root / 'everything.pst', [source], memory)
    assert seen[0] == source.keys()
    if select_only:
        return
    del source
    parts, included = [], set()
    for path in sorted(root.glob('years-*.pst')):
        result, seen = compare(path, [converted], memory)
        assert not (included & seen[0])
        included.update(seen[0])
        parts.append(result)
    assert parts and included == converted.keys()
    merged, seen = compare(root / 'merged.pst', parts, memory)
    assert len(merged) == len(converted)
    assert all(ids == part.keys() for ids, part in zip(seen, parts))
    print('roundtrip OK', len(merged), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--memory', action='store_true')
    parser.add_argument('--select-only', action='store_true')
    args = parser.parse_args()
    audit(args.root, args.memory, args.select_only)
