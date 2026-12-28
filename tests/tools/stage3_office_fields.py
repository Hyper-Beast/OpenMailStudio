"""Enrich a bound stage 3 reference on fresh copies. Requires classic Outlook.

Arguments: existing manifest, frozen PST or directory of hashed Outlook SaveAs
MSGs named by decimal NID, new private output directory. For MSGs also pass a
seed PST; writes are confined to disposable copies in the output directory.
"""
from datetime import datetime, timedelta, timezone
import gc, json, shutil, struct, sys
from pathlib import Path
from pywintypes import com_error
from stage3_outlook_reference import appointment, stamp, digest, exact_store
from stage3_outlook_fixture import com
import pythoncom
from win32com.mapi import mapi

def pattern(row,item):
    pat=item.GetRecurrencePattern()
    rule=row.setdefault('rule',{})
    rule.update(type=pat.RecurrenceType,interval=pat.Interval,count=pat.Occurrences,mask=pat.DayOfWeekMask,
                begin=stamp(pat.PatternStartDate)[:10],until=None if pat.NoEndDate else stamp(pat.PatternEndDate)[:10],
                deleted=sum(1 for e in pat.Exceptions if e.Deleted),modified=sum(1 for e in pat.Exceptions if not e.Deleted))

def schedule_reference(row,path,root,ns):
    """A MeetingItem has no occurrence collection. Copy only to our scratch store;
    Outlook enumerates the copied series as an appointment. Do not process the invitation."""
    storage=pythoncom.StgOpenStorage(str(path),None,0x10)
    donor=mapi.OpenIMsgOnIStg(0,None,storage,None,0,mapi.MAPI_UNICODE)
    guid=pythoncom.MakeIID('{00062002-0000-0000-C000-000000000046}')
    def get(lid,t,message=donor):
        tag,=message.GetIDsFromNames(((guid,lid),),0)
        if tag&0xffff==10:return None
        tag=tag&0xffff0000|t
        _,[(got,value)]=message.GetProps((tag,),0)
        return value if got==tag else None
    for k,lid in [('start',0x825e),('end',0x825f)]:
        data=get(lid,258)
        if data is not None:
            size=struct.unpack_from('<H',data,6)[0]
            zone=data[8:8+2*size].decode('utf-16le').rstrip('\0')
            zones=ns.Application.TimeZones
            wall=zones.ConvertTime(datetime.fromisoformat(row[k]).replace(tzinfo=timezone.utc),zones.Item('UTC'),zones.Item(zone))
            row[k+'Zone']=zone;row['wall'+k.title()]=stamp(wall)
    all_day=get(0x8215,11)
    if all_day is not None:row['allDay']=bool(all_day)
    data=get(0x8216,258)
    if not data:return
    folder=root.Folders.Add('Series '+str(row['nid']),9)
    sess=mapi.MAPILogonEx(0,'','',mapi.MAPI_USE_DEFAULT|mapi.MAPI_EXTENDED)
    store=sess.OpenMsgStore(0,bytes.fromhex(root.StoreID),None,mapi.MDB_WRITE|mapi.MDB_NO_DIALOG)
    dest=store.OpenEntry(bytes.fromhex(folder.EntryID),mapi.IID_IMAPIFolder,mapi.MAPI_MODIFY)
    copied=dest.CreateMessage(None,0)
    hr,issues=donor.CopyTo((),(),0,None,mapi.IID_IMessage,copied,0)
    assert not hr and not issues
    copied.SetProps(((0x001a001f,'IPM.Appointment'),))
    copied.SaveChanges(0)
    assert get(0x8216,258,copied)==data
    del copied,dest,store,sess
    item=folder.Items.Item(1)
    assert item.Class==26 and item.IsRecurring and item.Parent.EntryID==folder.EntryID
    pattern(row,item)
    if row['rule']['type']!=1:return
    row['window']=row['rule']['begin']
    end=(datetime.fromisoformat(row['window'])+timedelta(days=31)).isoformat()
    items=folder.Items;items.Sort('[Start]');items.IncludeRecurrences=True
    row['occurrences']=[]
    for i,occ in enumerate(items):
        assert i<256
        o=appointment(occ)
        if o['wallStart']>=end:break
        if o['wallEnd']>row['window']+'T00:00:00':row['occurrences'].append(o)

def prop(obj, tag):
    try:
        return obj.PropertyAccessor.GetProperty('http://schemas.microsoft.com/mapi/proptag/0x'+tag)
    except com_error as err:
        if not err.excepinfo or err.excepinfo[-1] != -2147221233:  # MAPI_E_NOT_FOUND
            raise

def extend(row, item, zones):
    assert item.MessageClass==row['cls']
    if 'entry' in row:
        assert item.EntryID==row['entry'] and stamp(item.LastModificationTime)==row['modified']
    if row['cls'].lower()=='ipm.distlist':
        row['memberReference']=[]
        for i in range(1,item.MemberCount+1):
            member=item.GetMember(i)
            row['memberReference'].append(dict(name=member.Name,address=member.Address))
        return
    if 'fields' in row:
        for i in (1,2,3):
            row['fields'][f'Email{i}Type']=getattr(item,f'Email{i}AddressType')
        for key in ('BusinessAddress','HomeAddress','OtherAddress','PostalAddress'):
            row['fields'][key]=getattr(item,'MailingAddress' if key=='PostalAddress' else key)
        return
    if item.Class==26 and item.IsRecurring:pattern(row,item)
    if item.Class!=26 and not row['cls'].startswith('IPM.Schedule.'):return
    row['representing']={k:prop(item,tag) for k,tag in [('representedName','0042001F'),
        ('representedAddress','0065001F'),('representedSmtp','5D02001F')]}
    for k in ('start','end'):
        if row.get(k):
            v=datetime.fromisoformat(row[k]).replace(tzinfo=timezone.utc)
            row.setdefault('localWall',{})[k]=stamp(zones.ConvertTime(v,zones.Item('UTC'),zones.CurrentTimeZone))
    if 'recipients' not in row:return
    people=[]
    for r in item.Recipients:
        flags=prop(r,'5FFD0003') or 0
        role='organizer' if flags & 2 else {0:'organizer',1:'to',2:'cc',3:'bcc'}.get(r.Type,'other')
        name=prop(r,'3001001F') or prop(r,'5FF6001F') or ''
        addr=prop(r,'39FE001F')
        if not addr:
            search=prop(r,'300B0102')
            if search and bytes(search).startswith(b'SMTP:'):
                addr=bytes(search)[5:].rstrip(b'\0').decode('ascii')
        addr=addr or prop(r,'3003001F') or ''
        people.append([role,name,addr])
    assert len(people)==len(row['recipients'])
    row['guestRows']=people

if __name__=='__main__':
    manifest,authority,out=(Path(v).resolve() for v in sys.argv[1:4])
    out.mkdir()
    document=json.loads(manifest.read_bytes());app=com.Dispatch('Outlook.Application')
    ns=app.Session;folder=None;scratch=None
    try:
        if authority.is_file():
            local=out/'reference.pst'
            assert digest(authority)==document['source'];shutil.copyfile(authority,local)
            assert digest(local)==document['source']
            ns.AddStoreEx(str(local),2);store=exact_store(ns,local);folder=store.GetRootFolder()
        else:
            mapi.MAPIInitialize(None)
            seed=Path(sys.argv[4]).resolve();local=out/'calendar.pst';shutil.copyfile(seed,local);assert digest(seed)==digest(local)
            ns.AddStoreEx(str(local),2);scratch=exact_store(ns,local).GetRootFolder()
        for r in document['rows']:
            if folder is not None:
                x=ns.GetItemFromID(r['entry'],store.StoreID)
            else:
                source=authority/(str(r['nid'])+'.msg');local=out/source.name
                assert digest(source)==r['referenceSha'];shutil.copyfile(source,local);assert digest(local)==r['referenceSha']
                if r['cls'].startswith('IPM.Schedule.'):schedule_reference(r,local,scratch,ns)
                x=ns.OpenSharedItem(str(local))
            extend(r,x,app.TimeZones);del x
            gc.collect()
        document['localZone']=app.TimeZones.CurrentTimeZone.ID
        (out/'manifest.json').write_text(json.dumps(document,ensure_ascii=False,indent=2),'utf8')
    finally:
        if folder is not None:ns.RemoveStore(folder)
        if scratch is not None:ns.RemoveStore(scratch)
    if authority.is_file():assert digest(authority)==document['source']
    print('Office items',len(document['rows']))
