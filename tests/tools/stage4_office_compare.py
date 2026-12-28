"""Classic Outlook QA on disposable copies (pywin32, olefile; never the product).

Arguments: worker.exe fresh-output-dir file ... . EML needs the installed Microsoft
MIME converter. For Click-to-Run, launch the interpreter inside Office AppVLP.
Only the local receipt contains hashes; do not publish it or any working files.
"""
import gc, hashlib, json, shutil, sys, tempfile,re
from collections import Counter
from pathlib import Path
from email import policy
from email.parser import BytesParser
import win32com.client
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from browse_worker_test import Worker

def sha(b):return hashlib.sha256(b).hexdigest()
def norm(s):return (s or '').replace('\r\n','\n').rstrip('\n')
def load(w, p):
    r=w.call('open',path=str(p));assert r['status']=='ok',r['data']
    d=w.call('item',nid=1)['data'];rows=w.call('recipients',nid=1,offset=0,count=64)['data']
    env=list(rows['rows'])
    while len(env)<rows['total']:env+=w.call('recipients',nid=1,offset=len(env),count=64)['data']['rows']
    payloads=[]
    for a in d['attachments']:
        if not a['by_value']:continue
        buf=bytearray()
        while True:
            b=w.call('attachment_chunk',nid=1,attachment=a['nid'],offset=len(buf))['data'];buf+=bytes.fromhex(b['hex'])
            if not b['more']:break
        payloads.append((a['name'],sha(buf),a['method'],bytes(buf)))
    return d,env,payloads
def verify(w, ns, p, copy, ordinal):
    raw=p.read_bytes();d,env,payloads=load(w,p)
    if p.suffix.lower()=='.eml':
        from stage4_mime_reference import converter, import_mime_file
        from win32com.mapi import mapi
        mapi.MAPIInitialize(None)
        try:
            cv,dll=converter();import_mime_file(cv,p,copy);del cv;gc.collect()
        finally:mapi.MAPIUninitialize()
    else:shutil.copyfile(p,copy)
    it=ns.OpenSharedItem(str(copy));a=it.Attachments;office=[]
    for i in range(1,a.Count+1):
        att=a.Item(i);target=copy.with_suffix('.att'+str(i))
        att.SaveAsFile(str(target));office.append((att.FileName,sha(target.read_bytes()),att.Type,target))
    checks=dict(subject=d['subject']==it.Subject)
    if d['plain_available']:checks['plain']=norm(d['body'])==norm(it.Body)
    if d.get('rtf_available') and not d.get('plain_available'):
        checks['rtf_text']=norm(d['body'])==norm(it.Body)
    fields={x['key']:x['value'] for x in d.get('fields',[])}
    if it.Class==40:
        checks['contact']=d.get('item_kind')=='contact' and all(str(getattr(it,k) or '')==fields.get(k,'') for k in
          ('CompanyName','FirstName','LastName','Email1Address','BusinessTelephoneNumber','MobileTelephoneNumber'))
    if it.Class==69:
        checks['members']=Counter((i['name'],i['address']) for i in d.get('group_members',[]))==Counter(
            (it.GetMember(i).Name,it.GetMember(i).Address) for i in range(1,it.MemberCount+1))
    if it.Class==26:
        checks['appointment']=d.get('item_kind') in ('appointment','meeting','canceledMeeting') and fields.get('start')==it.StartUTC.strftime('%Y-%m-%dT%H:%M:%SZ') and fields.get('end')==it.EndUTC.strftime('%Y-%m-%dT%H:%M:%SZ') and (it.Location or '')==fields.get('location','')
    if hasattr(it,'Recipients'):
        roles={1:'to',2:'cc',3:'bcc'}
        expected=[(roles.get(r.Type,'other'),(r.Address or '').lower()) for r in it.Recipients]
        checks['recipients']=Counter((r['role'],r['address'].lower()) for r in env)==Counter(expected)
    # The Outlook MIME importer can consume TNEF/RTF and transform RFC822
    # messages into MSG storage. Those bytes have a different authority.
    checks['outlook_payloads']=Counter(x[1] for x in payloads)==Counter(x[1] for x in office)
    checks['outlook_attachment_count']=len(office)==len(payloads)
    def child_values(path):
        x=ns.OpenSharedItem(str(path))
        values=[]
        for j in range(1,x.Attachments.Count+1):
            child=x.Attachments.Item(j);target=path.with_suffix('.child'+str(j))
            child.SaveAsFile(str(target));values.append((child.FileName,sha(target.read_bytes())))
        return (x.Subject,norm(x.Body),Counter((v.Type,v.Address) for v in x.Recipients),Counter(values))
    for k,(actual,ref) in enumerate(zip(payloads,office)):
        if actual[2]==5 and ref[2]==5:
            child=copy.with_suffix('.reader-child.msg');child.write_bytes(actual[3])
            off=copy.with_suffix('.office-child.msg');shutil.copyfile(ref[3],off)
            checks['nested_fields_and_payloads']=child_values(child)==child_values(off)
    # OOM can derive Body from HTML/RTF. Compare independently to the physical
    # property too, without normalizing a mismatch away.
    if p.suffix.lower()=='.msg':
        import olefile
        with olefile.OleFileIO(p) as o:
            name='__substg1.0_1000001F'
            if o.exists(name):checks['stored_plain']=o.openstream(name).read().decode('utf-16le').rstrip('\0')==d['body']
    if p.suffix.lower()=='.eml':
        m=BytesParser(policy=policy.default).parsebytes(raw)
        def leaves(m):
            if m.get_content_type()=='message/rfc822':return
            if m.is_multipart():
                for part in m.iter_parts():yield from leaves(part)
            elif (m.get_filename() or m.get_content_disposition()=='attachment' or
                  m.get_content_type() not in ('text/plain','text/html')):yield sha(m.get_payload(decode=True) or b'')
        # Compare multiplicity too. Treat encapsulated messages as separate
        # entities; do not add their children's attachments to the outer count.
        def containers(part):
            if part.get_content_type()=='message/rfc822':return 1
            return sum(containers(x) for x in part.iter_parts()) if part.is_multipart() else 0
        ordinary=Counter(leaves(m));nested_count=containers(m)
        checks['mime_leaf_payloads']=not (ordinary-Counter(x[1] for x in payloads))
        checks['mime_attachment_count']=len(payloads)==ordinary.total()+nested_count+(m.get_content_type()=='multipart/signed')
        plain=m.get_body(preferencelist=('plain',))
        if plain is not None:checks['stored_plain']=norm(plain.get_content())==norm(d['body'])
        if m.get_content_type()=='multipart/signed':
            checks['signature_and_original']=d.get('security')=='unverified' and any(x[3]==raw for x in payloads)
        calendar=m.get_body(preferencelist=('calendar',))
        if calendar is not None:
            from icalendar import Calendar
            model=Calendar.from_ical(calendar.get_payload(decode=True))
            events=model.walk('VEVENT');event=events[0]
            checks['calendar_type']=d.get('item_kind')=={'REQUEST':'request','CANCEL':'cancel'}.get(str(model.get('METHOD','')).upper(),'appointment')
            checks['calendar_location']=fields.get('location','')==str(event.get('LOCATION',''))
            guests=[];offset=0
            while True:
                page=w.call('recipients',nid=1,calendar_guests=True,offset=offset,count=64)['data']
                guests+=page['rows'];offset=len(guests)
                if offset==page['total']:break
            expected=[]
            for k in ('ORGANIZER','ATTENDEE'):
                values=event.get(k,[])
                for g in values if isinstance(values,list) else [values]:
                    addr=str(g);role=str(g.params.get('ROLE','REQ-PARTICIPANT')).upper()
                    kind=str(g.params.get('CUTYPE','')).upper()
                    expected.append((str(g.params.get('CN','')),addr[7:] if addr.lower().startswith('mailto:') else addr,
                        'bcc' if kind in ('RESOURCE','ROOM') else 'cc' if role=='OPT-PARTICIPANT' else 'to' if role=='REQ-PARTICIPANT' else 'other',k=='ORGANIZER'))
            checks['calendar_roster']=Counter(expected)==Counter((g['name'],g['address'],g['role'],g.get('organizer',False)) for g in guests)
            for key,field,wall in [('DTSTART','start','wallStart'),('DTEND','end','wallEnd')]:
                if key not in event:continue
                value=event[key].dt
                checks['calendar_'+field]=(fields.get(wall)==value.replace(tzinfo=None).isoformat() if wall in fields and hasattr(value,'tzinfo')
                    else fields.get(field)==value.isoformat().replace('+00:00','Z') if hasattr(value,'tzinfo') else fields.get(wall)==value.isoformat())
        elif any(x.get_content_type()=='text/calendar' and x.is_attachment() for x in m.walk()):
            checks['calendar_attachment_only']=not d.get('item_kind')
        if m.get_content_type()!='multipart/signed':
            for nested in (x for x in m.walk() if x.get_content_type()=='message/rfc822'):
                src=next((x[3] for x in payloads if x[0].lower().endswith('.eml')),None)
                if src:
                    n=BytesParser(policy=policy.default).parsebytes(src);r=nested.get_payload()[0]
                    checks['nested_rfc822']=str(n['Subject'])==str(r['Subject']) and Counter(leaves(n))==Counter(leaves(r))
        html=m.get_body(preferencelist=('html',))
        if html is not None:checks['html_selected']=d['html_available']
    if d['html_available']:
        ctx=w.call('render',nid=1)['data']
        def resource(url):
            buf=bytearray()
            while True:
                r=w.call('render_resource',token=ctx['token'],url=url,offset=len(buf),count=65536)
                if r['status']!='ok':return None
                v=r['data'];buf+=bytes.fromhex(v['hex'])
                if not v['more']:return bytes(buf)
        html=resource(ctx['url']);checks['offline_html']=bool(html)
        urls=set(re.findall(rb'https://mail\.invalid/\d+/image/\d+',html or b''))
        if urls:checks['inline_payloads']=all((b:=resource(u.decode())) and sha(b) in [x[1] for x in payloads] for u in urls)
        w.call('render_close',token=ctx['token'])
    ret=dict(id=ordinal,sha=sha(raw),kind=d.get('item_kind','mail'),class_id=it.Class,
       files=len(payloads),office_files=len(office),checks=checks,reader_state=d['state'])
    del it,a;gc.collect()
    assert sha(p.read_bytes())==ret['sha']
    return ret
def main():
    exe,out,*paths=map(lambda s:Path(s).resolve(),sys.argv[1:]);out.mkdir()
    app=win32com.client.Dispatch('Outlook.Application');ns=app.Session;result={'office':app.Version,'worker':sha(exe.read_bytes()),'rows':[]}
    w=Worker(str(exe));w.call('hello')
    with tempfile.TemporaryDirectory() as tmp:
        for i,p in enumerate(paths):
            try:r=verify(w,ns,p,Path(tmp)/f'{i}.msg',i)
            except Exception as e:r={'id':i,'error':type(e).__name__,'message':str(e)}
            result['rows'].append(r);(out/'receipt.json').write_text(json.dumps(result,indent=2),'utf8')
    w.close()
    for row in result['rows']:print(row['id'],row.get('checks',row.get('error')))
if __name__=='__main__':main()
