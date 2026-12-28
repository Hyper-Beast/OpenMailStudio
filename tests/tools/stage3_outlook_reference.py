"""Read a byte-identical disposable copy with classic Outlook. Private output only."""
from datetime import datetime
import gc, json, shutil, sys
from pathlib import Path
from stage3_outlook_fixture import com, digest, exact_store

def stamp(v):
    return v.replace(tzinfo=None).isoformat(timespec='seconds')

def appointment(x):
    return dict(subject=x.Subject, location=x.Location, start=stamp(x.StartUTC), end=stamp(x.EndUTC),
        wallStart=stamp(x.StartInStartTimeZone), wallEnd=stamp(x.EndInEndTimeZone),
        startZone=x.StartTimeZone.ID, endZone=x.EndTimeZone.ID, allDay=x.AllDayEvent,
        organizer=x.Organizer, meeting=x.MeetingStatus,
        recipients=[dict(name=r.Name,address=r.Address,role=r.Type) for r in x.Recipients])

def capture(store):
    root=store.GetRootFolder()
    rows=[]
    for folder in [root.Folders.Item('S3-Cards'), root.Folders.Item('S3-Events')]:
        for x in folder.Items:
            eid=x.EntryID
            row=dict(entry=eid,nid=int.from_bytes(bytes.fromhex(eid)[-4:],'little'),
                folder=folder.Name,cls=x.MessageClass,modified=stamp(x.LastModificationTime))
            assert store.Session.GetItemFromID(eid,store.StoreID).EntryID==eid
            if x.Class==40:
                row['fields']={k:getattr(x,k) for k in (
                    'FullName FirstName LastName CompanyName JobTitle Email1Address Email2Address '
                    'Email3Address BusinessTelephoneNumber HomeTelephoneNumber MobileTelephoneNumber '
                    'BusinessAddressStreet BusinessAddressCity HomeAddressStreet Body').split()}
            elif x.Class==26:
                row.update(appointment(x))
                if x.IsRecurring:
                    p=x.GetRecurrencePattern()
                    row['rule']=dict(interval=p.Interval,mask=p.DayOfWeekMask,count=p.Occurrences,
                                     type=p.RecurrenceType,exceptions=p.Exceptions.Count)
                    for ex in p.Exceptions:
                        row.setdefault('exceptions',[]).append(dict(original=stamp(ex.OriginalDate),
                            deleted=ex.Deleted,actual=None if ex.Deleted else appointment(ex.AppointmentItem)))
            else: row['group']=x.Subject
            assert eid==x.EntryID and row['modified']==stamp(x.LastModificationTime)
            rows.append(row)
    items=root.Folders.Item('S3-Events').Items
    items.Sort('[Start]')
    items.IncludeRecurrences=True
    # Bounded collection independent of the reader's recurrence algorithm.
    occurrences=[]
    for i,x in enumerate(items):
        if i>=128: raise ValueError('unbounded fixture calendar')
        if datetime(2026,3,1)<=x.Start.replace(tzinfo=None)<datetime(2026,4,1):
            occurrences.append(appointment(x))
    return dict(rows=rows,occurrences=occurrences)

if __name__=='__main__':
    frozen,out=map(lambda x:Path(x).resolve(),sys.argv[1:])
    out.mkdir()
    before=digest(frozen)
    path=out/'reference.pst'
    shutil.copyfile(frozen,path)
    assert digest(path)==before
    app=com.Dispatch('Outlook.Application')
    ns=app.Session
    ns.AddStoreEx(str(path),2)
    store=exact_store(ns,path)
    root=store.GetRootFolder()
    try:
        report=capture(store)
        report.update(source=before,store=store.StoreID,version=app.Version)
        (out/'reference.json').write_text(json.dumps(report,indent=2,ensure_ascii=False),'utf8')
        print(len(report['rows']),len(report['occurrences']))
    finally:
        gc.collect()
        ns.RemoveStore(root)
    assert digest(frozen)==before
