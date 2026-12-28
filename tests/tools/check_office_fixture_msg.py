"""Read desktop MSG files against the inputs from populate_office_pst.py (no Office session).

Usage: python check_office_fixture_msg.py DESKTOP_OUTPUT POPULATE_DIRECTORY
Requires olefile and compressed_rtf.
"""
from collections import Counter
from pathlib import Path
import struct
import sys

import compressed_rtf
import olefile


def verify(folder, inputs):
    for kind in ('plain', 'recipients', 'duplicates', 'html', 'rtf', 'embedded'):
        with olefile.OleFileIO(str(folder / ('office-' + kind + '.msg')),
                               raise_defects=olefile.DEFECT_INCORRECT) as f:
            def stream(tag, base=()):
                return f.openstream([*base, '__substg1.0_' + tag]).read()

            def text(tag, base=()):
                return stream(tag, base).decode('utf-16-le').rstrip('\0')

            def children(base, prefix):
                return sorted(p for p in f.listdir(streams=False, storages=True)
                              if p[:-1] == list(base) and p[-1].startswith(prefix))

            # Resolve the string by the name/GUID pair, without assuming an assigned ID.
            names = ['__nameid_version1.0']
            strings = stream('00040102', names)
            marks = []
            for offset, guid_and_kind, index in struct.iter_unpack('<IHH', stream('00030102', names)):
                if guid_and_kind != 5:  # (2 << 1) | 1: PS_PUBLIC_STRINGS, named by string
                    continue
                size, = struct.unpack_from('<I', strings, offset)
                name = strings[offset+4:offset+4+size].decode('utf-16-le')
                if name == 'StageTwoMark':
                    marks.append(f'{0x8000+index:04X}001F')
            mark, = marks

            def duplicates(base):
                atts = children(base, '__attach_version1.0_')
                assert [text('3707001F', a) for a in atts] == ['same.txt'] * 2
                assert Counter(stream('37010102', a) for a in atts) == Counter(
                    (inputs / k / 'same.txt').read_bytes() for k in ('one', 'two'))

            assert text('001A001F') == 'IPM.Note' and text('0037001F') == 'Stage 2 ' + kind
            assert text(mark) == 'source-' + kind
            recipients = []
            for r in children([], '__recip_version1.0_'):
                props = f.openstream([*r, '__properties_version1.0']).read()
                role, = (v for tag, _, v in struct.iter_unpack('<IIQ', props[8:]) if tag == 0x0C150003)
                recipients.append((role, text('3003001F', r)))
            assert sorted(recipients) == [(r, f'stage{r}@example.invalid')
                                           for r in ((1, 2, 3) if kind == 'recipients' else (1,))]
            atts = children([], '__attach_version1.0_')
            assert len(atts) == {'html': 1, 'duplicates': 2, 'embedded': 1}.get(kind, 0)
            if kind == 'rtf':
                raw = compressed_rtf.decompress(stream('10090102'))
                assert b'Stage 2 rtf body.' in raw and b'Second line.' in raw
            elif kind == 'html':
                html = stream('10130102')
                assert b'Stage 2 HTML body.' in html and b'cid:pixel@stage.invalid' in html
                assert text('3712001F', atts[0]) == 'pixel@stage.invalid'
                assert stream('37010102', atts[0]) == (inputs / 'pixel.png').read_bytes()
            else:
                assert text('1000001F').splitlines() == [f'Stage 2 {kind} body.', 'Second line.']
            if kind == 'duplicates':
                duplicates([])
            if kind == 'embedded':
                inner = atts[0] + ['__substg1.0_3701000D']
                assert text('0037001F', inner) == 'Stage 2 duplicates'
                assert text(mark, inner) == 'source-duplicates'
                assert text('1000001F', inner).splitlines() == ['Stage 2 duplicates body.', 'Second line.']
                duplicates(inner)
        print(kind, 'matches controlled fields and payloads')


if __name__ == '__main__':
    verify(*(Path(p) for p in sys.argv[1:]))
