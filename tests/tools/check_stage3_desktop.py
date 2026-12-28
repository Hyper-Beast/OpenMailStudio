"""Compare rendered desktop text against the bound, independent Outlook reference.
Writes private differences to a new receipt, prints counts only. No screenshot inputs.
"""
import collections, json, sys
from pathlib import Path

def compare(authority, desktop):
    ref=json.loads(authority.read_bytes());ui=json.loads(desktop.read_bytes())
    checks=[]; unsupported=[]; gaps=[]
    def check(n,k,a,b):checks.append(dict(nid=n,field=k,ok=a==b,expected=a,actual=b))
    check(0,'hash',ref['source'],ui['source']);check(0,'unchanged',ui['source'],ui['after'])
    check(0,'row identities',[r['nid'] for r in ref['rows']],[r['nid'] for r in ui['items']])
    check(0,'independent reader',True,ui.get('detached',False))
    check(0,'independent reader families',['calendar','people'],sorted(ui.get('detachedKinds',[])))
    check(0,'page errors',[],ui.get('errors',[]))
    norm=lambda v:v.replace('\r\n','\n') if isinstance(v,str) else v
    for r,x in zip(ref['rows'],ui['items']):
        n=r['nid'];fields=collections.defaultdict(list)
        for k,v in x.get('fields',[]):fields[k].append(v)
        def single(k,fields=fields):return fields.get(k,[None])[0]
        cls=r['cls'].lower()
        kind={'ipm.contact':'contact','ipm.distlist':'group','ipm.schedule.meeting.canceled':'cancel'}.get(cls)
        if cls=='ipm.appointment':
            status=r['meeting']
            kind='canceledMeeting' if status&4 else 'meeting' if status&1 else 'appointment'
        if cls=='ipm.schedule.meeting.request':kind='update' if r.get('meetingType') in (65536,131072) else 'request'
        check(n,'kind',kind,x.get('kind'))
        if kind=='contact':
            for k,v in r['fields'].items():
                if v:check(n,k,[norm(v)],[norm(z) for z in fields[k]])
                elif k!='FullName':check(n,'absent:'+k,[],fields.get(k,[]))
            if not r['fields']['FullName']:check(n,'missing-name indication',True,bool(single('FullName')))
            if not any(r['fields'].get('Email%dAddress'%i) for i in (1,2,3)):
                check(n,'missing-email indication',True,bool(single('missingEmail')))
            labels=dict(x.get('labels',[]))
            keys=[k for k in r['fields'] if k.startswith('Email') and k.endswith('Address') and r['fields'][k]]
            for k in keys:check(n,'numbered label:'+k,True,k[5] in labels.get(k,''))
            phones=[k for k in r['fields'] if 'TelephoneNumber' in k and r['fields'][k]]
            check(n,'distinct labeled phones',len(phones),len({labels.get(k) for k in phones if labels.get(k)}))
            continue
        if kind=='group':
            check(n,'group title',r.get('group',r.get('subject')),x['heading'])
            if 'memberReference' in r:check(n,'member rows verified in both readers',len(r['memberReference']),x.get('verifiedGroupMembers'))
            continue
        check(n,'title',r['subject'],x['heading'])
        for k,v in r.get('representing',{}).items():check(n,'stored:'+k,v or '',single(k) or '')
        if 'localWall' in r:
            check(n,'local clock keys',[] if r.get('allDay') else sorted(r['localWall']),sorted(k for k,_ in x.get('local',[])))
            check(n,'local clocks',x['localExpected'],x['local'])
        for k in ('start','end','wallStart','wallEnd','startZone','endZone','location','organizer'):
            if k not in r:continue
            actual=single('representedName' if k=='organizer' else k);v=r.get('storedClock',{}).get(k,r[k])
            if k in ('start','end'):v+='Z'
            if k in ('wallStart','wallEnd'):
                if r.get('allDay'):v=v[:10]
                actual=(actual or '').split(' ')[0]
            check(n,k,v,actual or '')
        if 'allDay' in r and x.get('labels'):
            label=dict(x['labels']).get('wallStart','')
            check(n,'all-day indication',r['allDay'],' · ' in label)
        if 'rule' in r:
            rule=r['rule']
            if rule['type']==1:
                for k,target in [('interval','weekInterval'),('count','ruleCount')]:check(n,k,str(rule[k]),single(target))
                if 'begin' in rule:
                    check(n,'rule first date',rule['begin'],single('ruleStart'))
                    check(n,'rule deadline',rule['until'],single('ruleEnd'))
                    check(n,'modified slots',str(rule['modified']),single('modifiedCount'))
                    deleted=rule['deleted']
                    if ref.get('modules'):
                        # This bounded fixture's entire five-slot series fits in March.
                        # Outlook exposes a cross-day move as a deletion plus a modified
                        # item. Its enumerated calendar retains four actual instances.
                        deleted=rule['count']-sum(o['subject'] in (r['subject'],'Moved Pacific') for o in ref['occurrences'])
                    check(n,'deleted slots',str(deleted),single('deletedCount'))
                days=['Sun','Mon','Tue','Wed','Thu','Fri','Sat']
                if ui.get('lang','zh-CN').lower().startswith('zh'):
                    days=['周日','周一','周二','周三','周四','周五','周六'] if 'TW' not in ui.get('lang','') else ['週日','週一','週二','週三','週四','週五','週六']
                check(n,'weekdays',', '.join(day for i,day in enumerate(days) if rule['mask']&(1<<i)),single('weekMask'))
                occs=r.get('occurrences')
                if occs is None:occs=[o for o in ref['occurrences'] if o['subject'] in (r['subject'],'Moved Pacific')]
                expected=sorted((o['start']+'Z',o['end']+'Z',o['wallStart'],o['wallEnd']) for o in occs)
                got=sorted((o['start'],o['end'],o['wallStart'],o['wallEnd']) for o in x['occurrences'])
                check(n,'window times',expected,got)
                for o in occs:
                    match=next((i for i in x['occurrences'] if i['start']==o['start']+'Z'),{})
                    for k in ('subject','location'):
                        check(n,'occurrence:'+k,True,o[k] in match.get('text',''))
            else:
                check(n,'unsupported: no invented dates',[],x['occurrences'])
                check(n,'unsupported: visible limit',True,bool(x.get('partial')))
                unsupported.append(n)
        if 'recipients' in r:
            shown='\n'.join(x.get('envelope',[]))
            for person in r['recipients']:
                check(n,'attendee',True,any(s and s in shown for s in [person['name'],person['address']]))
            if 'guestRows' in r:
                expected=sorted([role,name+' <'+address+'>' if name and address and name!=address else name or address]
                                for role,name,address in r['guestRows'])
                check(n,'guest roles, addresses and multiplicity',expected,sorted(x.get('guests',[])))
    if ref.get('modules'):
        check(0,'empty folder rows',0,ui.get('empty',{}).get('rows'))
        check(0,'module navigation and return to normal mail',True,ui.get('modules',False))
        if 'agenda' not in ui:
            calendar=next(r['folder'] for r in ref['rows'] if 'rule' in r)
            check(0,'calendar folder item identities',sorted(r['nid'] for r in ref['rows'] if r['folder']==calendar),
                  sorted(ui.get('calendarList',[])))
    if ref.get('modules') and 'agenda' in ui:  # Historical folder-agenda receipts.
        expected=ref['occurrences'];got=ui.get('agenda',[])
        check(0,'all agenda UTC spans',sorted((o['start']+'Z',o['end']+'Z') for o in expected),
              sorted((o['start'],o['end']) for o in got))
        for o in expected:
            match=next((a for a in got if a['start']==o['start']+'Z' and a['end']==o['end']+'Z'),{})
            lines=match.get('text','').splitlines()
            check(0,'agenda title',o['subject'],lines[0] if lines else None)
            check(0,'agenda location',o['location'],lines[-1].partition(' · ')[2] if lines else None)
            wall=[o['wallStart'],o['wallEnd']]
            check(0,'agenda source boundaries',' – '.join(v[:10] if o['allDay'] else v for v in wall),
                  lines[1] if len(lines)>1 else None)
    if ref.get('errors'):gaps=ref['errors']
    return dict(checks=checks,passed=sum(c['ok'] for c in checks),failed=sum(not c['ok'] for c in checks),
                unsupported=unsupported,gaps=gaps)

if __name__=='__main__':
    ref,ui,out=map(Path,sys.argv[1:])
    report=compare(ref,ui)
    with out.open('x',encoding='utf8') as f:json.dump(report,f,indent=2,ensure_ascii=False)
    print('passed',report['passed'],'failed',report['failed'],'unsupported patterns',len(report['unsupported']),'reference gaps',len(report['gaps']))
    sys.exit(bool(report['failed'] or report['gaps']))
