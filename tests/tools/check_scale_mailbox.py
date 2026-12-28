"""Independent libpff check of an intact synthetic --scale-mailbox before index damage."""
import sys
import pypff


def payload_word(serial, offset):
    mask = (1 << 64) - 1
    w = ((serial << 32) + offset // 8 + 0x9e3779b97f4a7c15) & mask
    w = ((w ^ (w >> 30)) * 0xbf58476d1ce4e5b9) & mask
    w = ((w ^ (w >> 27)) * 0x94d049bb133111eb) & mask
    return (w ^ (w >> 31)).to_bytes(8, 'little')


def main(path, count, dense=False):
    inspected = {}
    store = pypff.file()
    store.open(path)
    def visit(folder):
        n = folder.number_of_sub_messages
        if n:
            group = int(folder.name.removeprefix('Scale archive '))
            assert group not in inspected
            assert n == min(256, count - (group - 1) * 256)
            inspected[group] = n
            for idx in {0, n // 2, n - 1}:
                serial = (group - 1) * 256 + idx + 1
                mail = folder.get_sub_message(idx)
                assert mail.subject == f'Scale message {serial}'
                assert mail.plain_text_body == f'Synthetic recovery test message {serial}'.encode()
                if dense:
                    flags,=(e.data_as_integer for s in mail.record_sets for e in s.entries
                            if e.entry_type==0x0e07 and e.value_type==3)
                    assert flags==1  # read, with mfHasAttach clear
                    continue
                assert mail.number_of_attachments == 1
                att = mail.get_attachment(0)
                assert att.size == 4 << 20
                for offset in (0, 2 << 20, att.size - 8):
                    att.seek_offset(offset, 0)
                    assert att.read_buffer(8) == payload_word(serial, offset)
        for child in folder.sub_folders:
            visit(child)
    try:
        visit(store.root_folder)
    finally:
        store.close()
    assert sum(inspected.values()) == count
    print(f'libpff {pypff.get_version()}: {len(inspected)} folders, {count} messages; '
          + ('sampled subjects, bodies and message flags verified' if dense else 'sampled subjects, bodies and attachment start/middle/end verified'), flush=True)


if __name__ == '__main__':
    main(sys.argv[1], int(sys.argv[2]),'--dense' in sys.argv[3:])
