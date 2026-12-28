"""Optional external gate: libpff against the generated pst_recovery_test corpus."""
import hashlib
import sys
from pathlib import Path
import pypff

def contents(path, empty_subject=None):
    store=pypff.file();store.open(str(path))
    rows=[];folders=[]
    def visit(folder,trail):
        here=(*trail,folder.name)
        folders.append(here)
        for item in folder.sub_messages:
            attachments=[a.read_buffer(a.size) if a.size else b'' for a in item.attachments]
            assert attachments==([b''] if item.subject==empty_subject else [b'Z'*12000])
            flags,=(e.data_as_integer for s in item.record_sets for e in s.entries
                    if e.entry_type==0x0e07 and e.value_type==3)
            # Both the source fixture and rebuilt output use the shared writer.
            assert flags & 0x10
            rows.append((here,item.subject,item.sender_name,item.get_delivery_time_as_integer(),
                         hashlib.sha256(item.plain_text_body).hexdigest(),hashlib.sha256(attachments[0]).hexdigest(),
                         flags))
        for child in folder.sub_folders:visit(child,here)
    try:visit(store.root_folder,())
    finally:store.close()
    return sorted(folders),sorted(rows)

if __name__=='__main__':
    work=Path(sys.argv[1])
    folders,reference=contents(work/'fixture.pst')
    assert [r[1] for r in reference]==['Recovery sample A','Recovery sample B','Recovery sample C']
    for mode,expected in [('broken',reference),('bad-item',reference[1:]),
                          ('orphan-row',reference[1:]),('missing-data',reference[1:]),
                          ('bad-stream',reference[1:])]:
        tree,actual=contents(work/(mode+'-rebuilt.pst'))
        assert tree==folders,(mode,tree,folders)
        assert actual==expected,(mode,actual,expected)
        print('libpff',pypff.get_version(),mode,len(actual),'messages, folder paths, sender, dates, bodies and attachment bytes verified')
    tree,actual=contents(work/'empty-data-rebuilt.pst',empty_subject='Recovery sample A')
    empty=(*reference[0][:-2],hashlib.sha256(b'').hexdigest(),reference[0][-1])
    assert tree==folders and actual==[empty,*reference[1:]]
    print('libpff',pypff.get_version(),'verified one empty and two intact attachments')
    folders,reference=contents(work/'teams.pst')
    tree,actual=contents(work/'teams-rebuilt.pst')
    assert tree==folders and actual==reference,(tree,folders,actual,reference)
    assert {p[-2:] for p in tree if p[-1] in ('Contracts','Empty')}=={('Team A','Contracts'),('Team B','Contracts'),('Team A','Empty')}
    print('libpff',pypff.get_version(),'verified nested folders, empty folder and messages under both identically named Contracts folders')
    if len(sys.argv) > 2:
        source, converted = sys.argv[2:]
        folders, reference = contents(source)
        tree, actual = contents(converted)
        # The exporter creates its own PST scaffold and places the whole
        # source below Imported OST, excluding the source search folder.
        root = (None, 'Top of Personal Folders')
        imported = (*root, 'Imported OST')
        expected = [(None,), (None, 'Search Root'), (None, 'SPAM Search Folder 2'),
                    root, (*root, 'Deleted Items')]
        expected.extend((*imported, *path[1:]) for path in folders
                        if path != (None, 'SPAM Search Folder 2'))
        assert tree == sorted(expected), (tree, expected)
        assert len(reference) == 3
        assert actual == [((*imported, *path[1:]), *row) for path, *row in reference]
        print('libpff',pypff.get_version(),'verified complete conversion, mapped tree and all three messages with attachment bytes')
