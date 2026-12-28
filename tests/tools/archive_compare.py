"""Run with external python3-pypff. Expectations are independent of engine reports."""
import argparse
from pathlib import Path
from collections import Counter
import hashlib
import pypff

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('root',type=Path)
parser.add_argument('--pst-only',action='store_true',help='Check only PST split and merge outputs')
args=parser.parse_args()
root=args.root
print(pypff.get_version())
def walk(folder,path=()):
    here=path+(folder.name,)
    for m in folder.sub_messages:
        assert here[-2:]==('Top of Personal Folders','M7 synthetic corpus'),here
        assert m.plain_text_body==b'A'*12000
        assert m.sender_name=='Synthetic sender'
        assert m.number_of_attachments==1
        data=m.get_attachment(0).read_buffer(20000)
        assert data in (b'Z'*12000,b'Z'*11+b'B'+b'Z'*11988)
        letter=m.subject[-1]
        assert m.subject=='Recovery sample '+letter
        assert m.get_delivery_time_as_integer()==dict(A=133485407990000000,B=133536384000000000,C=0)[letter]
        yield (here[-3],letter+('*' if data[11]==66 else ''))
    for child in folder.sub_folders:
        yield from walk(child,here)

def check(name,expected):
    path=root/(name+'.pst')
    f=pypff.file()
    f.open(str(path))
    actual=list(walk(f.root_folder))
    assert Counter(actual)==Counter(expected),(name,actual,expected)
    f.close()
    print(name,hashlib.sha256(path.read_bytes()).hexdigest(),actual)

a=[('PST 1',c) for c in 'ABC']
b=[('PST 2',c) for c in ('A*','B')]
if not args.pst_only:
    check('selected',[('Imported OST','B')])
named=(root/'year-undated.pst').exists()
same=(root/'month-2024-01.pst').exists()
for kind,labels in [('year',['2023','2024']),('month',['2023-12','2024-02']),
                    ('range',['before-2024-01-01','2024-01-01_to_2024-02-29'])]:
    if same and kind!='month':
        check(f'{kind}-{labels[1]}',a[:2])
        check(f'{kind}-undated',a[2:])
        assert not (root/f'{kind}-{labels[0]}.pst').exists()
    else:
        if same:
            labels[0]='2024-01'
        for i,(item,suffix) in enumerate(zip(a,labels+['undated'])):
            check(f'{kind}-{suffix if named else i+1}',[item])
check('folder-M7 synthetic corpus' if named else 'folder',a)
check('size',a)
check('merged',a+b)
check('combined',[('Merged',c) for c in ('A','B','C','A*')])

def folders(folder):
    yield folder
    for child in folder.sub_folders:
        yield from folders(child)

if (root/'typed.pst').exists():
    f=pypff.file()
    f.open(str(root/'typed.pst'))
    actual=[]
    for folder in folders(f.root_folder):
        if not folder.number_of_sub_messages:
            continue
        kind=next(e.data.decode('utf-16le') for e in folder.record_sets[0].entries if e.entry_type==0x3613)
        for message in folder.sub_messages:
            for entry in message.record_sets[0].entries:
                if entry.entry_type>=0x8000:
                    actual.append((kind,entry.entry_type,entry.data.decode('utf-16le')))
    assert sorted(actual)==[('IPF.Appointment',0x8001,'Test')]*2+[('IPF.Note',0x8000,'Test')]
    print('typed mappings',actual)
    f.close()
    seen=[]
    # DrvFS directory enumeration can stop at unrelated long UTF-8 leaf names.
    assert not (root/'limit-7.pst').exists()
    for n in range(1,7):
        volume=root/f'limit-{n}.pst'
        assert volume.stat().st_size<=300000
        f=pypff.file()
        f.open(str(volume))
        for folder in folders(f.root_folder):
            for m in folder.sub_messages:
                serial=int(m.subject.split()[-1])
                body=f'Synthetic archive message {serial:04}\r\n'+''.join(
                    f'Archive entry {serial:04} / {row:03}: sample record for checking the recovered message.\r\n'
                    for row in range(1,181))
                assert m.plain_text_body==body.encode(),serial
                assert m.get_attachment(0).read_buffer(20000)==bytes((i*31+serial)%256 for i in range(12000))
                seen.append(serial)
        f.close()
    assert sorted(seen)==list(range(1,31))
    print('size volumes verified',len(seen))
    for i,count in ((1,3),(2,1)):
        f=pypff.file()
        label=('Team A-Contracts' if i==1 else 'Team B-Contracts') if named else str(i)
        f.open(str(root/f'by-folder-{label}.pst'))
        all_folders=list(folders(f.root_folder))
        assert sum(d.number_of_sub_messages for d in all_folders if d.name=='Contracts')==count
        if i==1:
            assert any(d.name=='Empty' and not d.number_of_sub_messages for d in all_folders)
        f.close()
    print('nested folders verified')
    f=pypff.file()
    f.open(str(root/'partial.pst'))
    population=[]
    def check_partial(folder,path=()):
        here=path+(folder.name,)
        for m in folder.sub_messages:
            assert m.plain_text_body==b'A'*12000
            assert m.number_of_attachments==1 and m.get_attachment(0).read_buffer(20000)==b'Z'*12000
            if 'PST 1' in here:
                assert here[-1]=='Contracts' and m.subject.startswith('Recovery sample ')
                population.append((here[-2],m.subject[-1]))
            else:
                assert 'PST 2' in here and m.subject=='Synthetic GUI item'
                population.append(('second','ok'))
        for child in folder.sub_folders:
            check_partial(child,here)
    check_partial(f.root_folder)
    assert Counter(population)==Counter([('Team A',letter) for letter in 'ABC']+
                                        [('Team B','C')]+[('second','ok')]*2)
    print('partial output verified',len(population))
    f.close()
