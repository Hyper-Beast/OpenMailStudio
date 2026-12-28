"""Populate only a new PST working copy, without sending invitations or opening the seed."""
from pathlib import Path
from datetime import datetime as DateTime, timedelta, timezone
import gc, hashlib, json, shutil, sys
import win32com.client as com

# pywin32 converts naive input through the machine's UTC offset before dispatch.
# A COM DATE has no timezone: preserve the supplied wall clock explicitly.
def datetime(*args):
    return DateTime(*args, tzinfo=timezone.utc)


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def exact_store(ns, path):
    stores = [s for s in ns.Stores if s.FilePath and Path(s.FilePath).resolve() == path]
    if len(stores) != 1:
        raise ValueError('expected one store with the exact working path')
    return stores[0]


def populate(app, root):
    people = root.Folders.Add('S3-Cards', 10)
    diary = root.Folders.Add('S3-Events', 9)
    empty = root.Folders.Add('S3-Empty', 10)
    assert empty.Items.Count == 0
    card = people.Items.Add('IPM.Contact')
    for field, value in {
        'FirstName':'Jun', 'LastName':'Store', 'CompanyName':'Example Lab',
        'JobTitle':'Analyst', 'Email1Address':'one@example.invalid',
        'Email2Address':'two@example.invalid', 'Email3Address':'three@example.invalid',
        'BusinessTelephoneNumber':'+1 555 0101', 'HomeTelephoneNumber':'+1 555 0101',
        'MobileTelephoneNumber':'+1 555 0102', 'BusinessAddressStreet':'10 Archive Road',
        'BusinessAddressCity':'Taipei', 'HomeAddressStreet':'20 Test Lane',
        'Body':'A note.\r\nSecond line.'
    }.items():
        setattr(card, field, value)
    card.Save()
    card = people.Items.Add('IPM.Contact')
    card.CompanyName = 'Organization only'
    card.Save()
    group = people.Items.Add('IPM.DistList')
    group.DLName = 'Read-only group'
    group.Save()
    for title, start, end, all_day in [
        ('Cross midnight', datetime(2026,3,2,23), datetime(2026,3,3,1),False),
        ('Date boundaries',datetime(2026,3,4),datetime(2026,3,6),True)
    ]:
        a = diary.Items.Add('IPM.Appointment')
        a.Subject, a.Location = title, 'Room A'
        a.AllDayEvent = all_day
        a.Start, a.End = start, end
        a.Save()
    a = diary.Items.Add('IPM.Appointment')
    a.Subject, a.Location = 'Weekly Pacific', 'Room B'
    pacific = app.TimeZones.Item('Pacific Standard Time')
    a.StartTimeZone, a.EndTimeZone = pacific, pacific
    a.StartInStartTimeZone = datetime(2026,3,2,9)
    a.EndInEndTimeZone = datetime(2026,3,2,10)
    p = a.GetRecurrencePattern()
    p.RecurrenceType, p.Interval, p.DayOfWeekMask = 1, 1, 2
    p.PatternStartDate, p.Occurrences = datetime(2026,3,2), 5
    a.Save()
    eid = a.EntryID
    del a,p
    # GetOccurrence uses Outlook's local wall time; ask Outlook to convert each date.
    for day, moved in [(16,True),(23,False)]:
        master = app.Session.GetItemFromID(eid, root.StoreID)
        pattern = master.GetRecurrencePattern()
        wall = app.TimeZones.ConvertTime(datetime(2026,3,day,9), pacific, app.TimeZones.CurrentTimeZone)
        instance = pattern.GetOccurrence(wall)
        if moved:
            start = instance.Start.replace(tzinfo=timezone.utc) + timedelta(days=1,hours=2)
            instance.Start, instance.Duration = start, 45
            instance.Subject, instance.Location = 'Moved Pacific', 'Room C'
            instance.Save()
        else:
            instance.Delete()
        del master,pattern,instance
        gc.collect()
    a = diary.Items.Add('IPM.Appointment')
    a.Subject, a.MeetingStatus = 'Meeting on calendar', 1
    a.Start, a.Duration = datetime(2026,3,18,13), 45
    a.Recipients.Add('guest@example.invalid').Type = 1
    a.Save()


if __name__ == '__main__':
    seed, out = map(lambda x:Path(x).resolve(), sys.argv[1:])
    out.mkdir(parents=True,exist_ok=False)
    path = out/'working.pst'
    before = digest(seed)
    shutil.copyfile(seed,path)
    assert digest(path) == before
    app = com.Dispatch('Outlook.Application')
    ns = app.Session
    ns.AddStoreEx(str(path),2)
    store = exact_store(ns,path)
    root = store.GetRootFolder()
    try:
        populate(app, root)
    finally:
        gc.collect()
        ns.RemoveStore(root)
        del root,store,ns,app
        gc.collect()
    assert digest(seed) == before
    (out/'seed.json').write_text(json.dumps({'seed_sha256':before}),encoding='utf8')
