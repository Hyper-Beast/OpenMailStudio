from center_fixture import *
from hashlib import sha256

def request(w,action,**fields):
    return w.call("center",args=dict(action=action,**fields))

def center(w,action,**fields):
    r=request(w,action,**fields)
    assert r["status"]=="ok",r
    return r["data"]

def scan(w):
    r=center(w,"start")
    while r["state"]=="running":
        r=center(w,"step",job=r["job"])
    assert r["state"]=="complete",r
    return r

def run(root,builder,exe):
    w=Worker(exe)
    try:
        ok(w,'hello')
        ok(w,'open',path=str(make(root,builder,'rtf-bitmap')))
        folder=next(f for f in ok(w,'folders',offset=0,count=64)['folders'] if f['normal'])
        items=ok(w,'page',nid=folder['nid'],offset=0,count=64,associated=False)['items']
        assert len(items)==5
        for i,row in enumerate(sorted(items,key=lambda x:x['subject'])):
            doc=ok(w,'render',nid=row['nid'],rtf_fonts=True,mark_links=True)
            token=doc['token']
            html=bytes.fromhex(ok(w,'render_resource',token=token,url=doc['url'],offset=0,count=4096)['hex'])
            assert b'Before' in html and b'After' in html and b'SECRET' not in html
            url=f'https://mail.invalid/{token}/image/0'
            img=w.call('render_resource',token=token,url=url,offset=0,count=4096)
            if not i:
                assert url.encode() in html and img['status']=='ok',img
                assert img['data']['mime']=='image/bmp' and img['data']['total']==58
                assert bytes.fromhex(img['data']['hex'])[-4:]==bytes([0,0,255,255])
                assert all(a['hidden'] for a in ok(w,'item',nid=row['nid'])['attachments'])
            else:
                assert img['status']=='error',i
            ok(w,'render_close',token=token)
        assert ok(w,'stats')['image_cache_bytes']==0
        before=ok(w,'stats')['attachment_payload_reads']
        assert scan(w)['matches']==1
        assert ok(w,'stats')['attachment_payload_reads']==before
        ok(w,'open',path=str(make(root,builder,'locations')))
        folder=next(f for f in ok(w,'folders',offset=0,count=64)['folders'] if f['normal'])
        rows=ok(w,'page',nid=folder['nid'],offset=0,count=64,associated=False)['items']
        assert len(rows)==7
        for i,row in enumerate(sorted(rows,key=lambda x:x['subject'])):
            token=ok(w,'render',nid=row['nid'],rtf_fonts=True)['token']
            image=w.call('render_resource',token=token,url=f'https://mail.invalid/{token}/image/0',offset=0,count=4096)
            expected=i in (0,1,4)
            assert (image['status']=='ok')==expected,(i,image['data'].get('code'))
            if expected:assert image['data']['mime']=='image/png'
            ok(w,'render_close',token=token)
        for case,expected in [('outgoing', [False]*3+[True]*3), ('mixed', [False]*5+[True])]:
            ok(w,'open',path=str(make(root,builder,case)))
            folder=next(f for f in ok(w,'folders',offset=0,count=64)['folders'] if f['normal'])
            items=ok(w,'page',nid=folder['nid'],offset=0,count=64,associated=False)['items']
            assert [r.get('from_me',False) for r in sorted(items,key=lambda r:r['subject'])]==expected,items
            assert all(r['sender']=='Synthetic sender' and r['recipients']=='Alex Lee; Bob Chen' for r in items)
            stats=ok(w,'stats')
            assert stats['body_reads']==stats['attachment_payload_reads']==0
        ok(w,'open',path=str(make(root,builder,'bullet')))
        bullet=scan(w)
        assert bullet['matches']==1 and bullet['rows'][0]['type']=='pdf'
        assert ok(w,'stats')['attachment_payload_reads']==0
        nid=center(w,'locate',job=bullet['job'],key=1)['nid']
        render=ok(w,'render',nid=nid,rtf_fonts=True,mark_links=True)
        token=render['token']
        img=ok(w,'render_resource',token=token,url=f'https://mail.invalid/{token}/image/0',offset=0,count=4096)
        assert img['mime']=='image/png' and img['total']==68
        html=ok(w,'render_resource',token=token,url=render['url'],offset=0,count=4096)
        assert '>•</span> Due date' in bytes.fromhex(html['hex']).decode()
        ok(w,'render_close',token=token)
        ok(w,'open',path=str(make(root,builder,'exchange')))
        exchange=scan(w)
        assert exchange['matches']==6 and ok(w,'stats')['attachment_payload_reads']==0
        for i,row in enumerate(exchange['rows'][:3]):
            nid=center(w,'locate',job=exchange['job'],key=row['key'])['nid']
            token=ok(w,'render',nid=nid,rtf_fonts=True)['token']
            img=w.call('render_resource',token=token,url=f'https://mail.invalid/{token}/image/0',offset=0,count=64)
            assert (img['status']=='ok')==(i==0),img['data'].get('code')
            if i==0:assert img['data']['mime']=='image/png'
            ok(w,'render_close',token=token)
        assert [v['address'] for v in exchange['rows']]==['one@example.invalid','two@example.invalid','','','','']
        found=center(w,'query',job=exchange['job'],filter={'sender':'ONE@EXAMPLE.INVALID'})
        assert found['matches']==1
        nid=center(w,'locate',job=exchange['job'],key=found['rows'][0]['key'])['nid']
        assert ok(w,'item',nid=nid)['sender_address']=='one@example.invalid'
        ok(w,'open',path=str(make(root,builder,'titles')))
        initial=center(w,'start',filter={'custom':{'@docs':['pdf','xlsx'],'@pdf':['pdf']}})
        while initial['state']=='running':
            assert initial['counts'].get('@docs',0)==initial['found']
            initial=center(w,'step',job=initial['job'])
        assert initial['state']=='complete' and initial['counts']['@docs']==4 and initial['counts']['@pdf']==2
        titled=center(w,'query',job=initial['job'],filter={'subject':'报价: a/b','custom':{'@docs':['pdf']}})
        assert titled['matches']==titled['counts']['@docs']==1
        assert ok(w,'stats')['attachment_payload_reads']==0
        assert request(w,'query',job=initial['job'],filter={'subject':'x'*513})['status']=='error'
        assert request(w,'start',filter={'subject':'x'*513})['status']=='error'
        assert center(w,'page',job=initial['job'],revision=titled['revision'])['matches']==1
        ok(w,'open',path=str(make(root,builder,'embedded')))
        folder=next(f for f in ok(w,'folders',offset=0,count=64)['folders'] if f['normal'])
        items=ok(w,'page',nid=folder['nid'],offset=0,count=64,associated=False)['items']
        embedded=[a for row in items if row['subject']=='Outer private'
                  for a in ok(w,'item',nid=row['nid'])['attachments'] if a['method']==5]
        assert sorted(a['name'] for a in embedded)==['Attached note.msg']*2+['答复: Inside only.msg']
        assert all(not a['by_value'] and a['state']=='ok' for a in embedded)
        nested=scan(w)
        assert nested['eligible']==21 and nested['matches']==21
        assert nested['rows'][0]['name']=='答复: Inside only.msg'
        assert nested['rows'][1]['name']=='Attached note.msg'
        assert nested['rows'][0]['subject']=='Outer private'
        assert all('body' not in r and 'recipients' not in r for r in nested['rows'])
        job=nested['job']
        assert ok(w,'stats')['attachment_payload_reads']==0
        for key in (1,21):
            row=nested['rows'][key-1]
            assert row['type']=='msg' and row['name'].endswith('.msg') and row['supported']
            assert row['supported']
        assert request(w,'open_chunk',job=job,key=21)['status']=='ok'
        assert request(w,'save_as',job=job,key=21)['status']=='ok'
        assert center(w,'save_as',job=job,key=1)['name'].endswith('.msg')
        first=center(w,'open_chunk',job=job,key=1)
        assert first['hex'].startswith('d0cf11e0a1b11ae1')
        opened=bytearray.fromhex(first['hex'])
        while len(opened)<first['total']:
            part=center(w,'open_chunk',job=job,key=1,offset=len(opened))
            assert part['offset']==len(opened) and part['total']==first['total'] and part['hex']
            opened.extend(bytes.fromhex(part['hex']))
        assert len(opened)==first['total']
        outer=next(row['nid'] for row in items if row['subject']=='Outer private')
        reader=bytearray()
        while True:
            part=ok(w,'attachment_chunk',nid=outer,attachment=embedded[0]['nid'],offset=len(reader))
            reader.extend(bytes.fromhex(part['hex']))
            if not part['more']:break
        assert reader==opened
        assert request(w,'open_chunk',job=job,key=1,offset=len(opened))['status']=='error'
        chosen=center(w,'select',job=job,mode='all',revision=nested['revision'])
        out=root/'nested'
        out.mkdir()
        batch=center(w,'begin',job=job,mode='extract',selection=chosen['selection'],directory=str(out))
        while not batch['finished']:batch=center(w,'advance',job=job,batch=batch['batch'])
        assert batch['saved']==21 and not batch['remaining'],batch
        files=list(out.glob('*.msg'))
        assert len(files)==3
        content=files[0].read_bytes()
        assert files[1].read_bytes()==content
        assert 'Inside only'.encode('utf-16le') in content
        assert 'Outer private'.encode('utf-16le') not in content
        assert content==opened
        filtered=center(w,'query',job=job,filter={'name':'*.msg -draft'})
        assert filtered['matches']==3
        chosen=center(w,'select',job=job,mode='all',revision=filtered['revision'])
        batch=center(w,'begin',job=job,mode='extract',dedup=True,selection=chosen['selection'],directory=str(out))
        while not batch['finished']:batch=center(w,'advance',job=job,batch=batch['batch'])
        assert (batch['saved'],batch['duplicates'])==(1,2),batch
        ok(w,'open',path=str(make(root,builder,'oversize')))
        large=scan(w)
        assert large['matches']==1 and large['eligible']==0 and large['rows'][0]['oversize']
        assert not large['rows'][0]['supported']
        assert large['rows'][0]['issue']=='oversize'
        assert request(w,'open_chunk',job=large['job'],key=1)['status']=='error'
        assert ok(w,'stats')['attachment_payload_reads']==0
        ok(w,'open',path=str(make(root,builder,'preview')))
        job=scan(w)['job']
        assert request(w,'preview',job=job,key=1,render=True)['status']=='error'
        pdf=center(w,'open_chunk',job=job,key=1)
        assert pdf['name']=='one.pdf' and pdf['hex'].startswith('255044462d')
        assert center(w,'open_chunk',job=job,key=2)['name'].endswith('.txt')
        assert center(w,'open_chunk',job=job,key=3)['hex'].startswith('89504e47')
        assert request(w,'open_chunk',job=job,key=4,offset=1)['status']=='error'
        ok(w,'open',path=str(make(root,builder,'inline')))
        visible=scan(w)
        assert visible['found']==visible['eligible']==visible['matches']==2
        assert [x['name'] for x in visible['rows']]==['attached.png','photo.png']
        assert visible['rows'][0]['address']=='anonymous@example.invalid'
        assert visible['rows'][1]['address']=='sender@example.invalid'
        assert center(w,'query',job=visible['job'],filter={'inline':True})['matches']==2
        assert ok(w,'stats')['attachment_payload_reads']==0
        assert request(w,'open_chunk',job=job,key=3,offset=1)['status']=='error'
    finally:w.close()
    for case in ['19','20','21','many','late','special','150']:
        path=make(root,builder,case)
        digest=sha256(path.read_bytes()).digest()
        w=Worker(exe)
        try:
            assert ok(w,"hello")["center"]
            ok(w,"open",path=str(path))
            assert ok(w,"stats")["center_scanned"]==0
            if case=="150":
                first=center(w,"start")
                assert first["state"]=="running"
                folder=next(f for f in ok(w,"folders",offset=0,count=64)["folders"] if f["normal"])
                assert ok(w,"page",nid=folder["nid"],offset=0,count=1,associated=False)["items"]
                for _ in range(2):
                    assert center(w,"cancel",job=first["job"])["state"]=="canceled"
                center(w,"release",job=first["job"])
                assert ok(w,"stats")["center_scanned"]==0
            data=scan(w)
            job=data["job"]
            if case=='150':
                assert all(r['subject'].startswith('Recovery sample') for r in data['rows'])
                sorted_page=center(w,'sort',job=job,sort='subject',descending=True)
                subjects=[r['subject'] for r in sorted_page['rows']]
                assert subjects==sorted(subjects,reverse=True)
                by_name=center(w,'sort',job=job,sort='name',descending=True)
                tail=center(w,'page',job=job,revision=by_name['revision'],offset=120)
                first,last=by_name['rows'][3]['key'],tail['rows'][6]['key']
                one=center(w,'select',job=job,revision=by_name['revision'],mode='only',key=last)
                assert one['single']==last and one['selected']==1
                ranged=center(w,'select',job=job,revision=by_name['revision'],mode='range',anchor=last,key=first)
                assert ranged['selected']==124 and not ranged['single']
                assert not ranged['rows'][2]['selected'] and all(x['selected'] for x in ranged['rows'][3:])
                assert request(w,'select',job=job,revision=by_name['revision'],mode='range',anchor=9999,key=first)['status']=='error'
                for pattern,n in [('采购 合同 *.pdf',75),('合同-采购#+',150),('#+',0),
                                  ('合同-采购### -合同-采购00*',130),('*.PDF；；*.xlsx',150)]:
                    assert center(w,'query',job=job,filter={'name':pattern})['matches']==n
                assert center(w,'query',job=job,filter={'name':'*.pdf','sensitive':True})['matches']==0
                for pattern in ['"unterminated','x'*257,'word '*17]:
                    assert request(w,'query',job=job,filter={'name':pattern})['data']['code']=='center.filter'
                page=center(w,'query',job=job,filter={'name':'合同*','types':['pdf'],'custom':{'invoice':['pdf','ofd']}})
                assert page['matches']==75 and page['counts']['excel']==page['counts']['invoice']==75
                sel=center(w,'select',job=job,revision=page['revision'],mode='all')
                assert sel['selected']==75 and sel['supported']==75
                last=center(w,'page',job=job,revision=page['revision'],offset=64)
                assert len(last['rows'])==11 and last['rows'][-1]['selected']
                both=center(w,'query',job=job,filter={'types':['pdf','invoice','excel'],'custom':{'invoice':['pdf','ofd']}})
                assert both['matches']==150 and both['selected']==0
                assert request(w,'page',job=job,revision=page['revision'])['status']=='error'
            assert data["eligible"]==manifest(case)[1], data
            assert ok(w,'stats')['attachment_payload_reads']==0
            for i in [1,19,20,21]:
                if i>data["eligible"]:continue
                r=request(w,"open_chunk",job=job,key=i)
                assert r["status"]=="ok",r
                opened=request(w,'open',job=job,key=i)
                assert opened['status']=='ok'
                assert 'hex' not in opened['data']
            assert request(w,"open_chunk",job=job,key=99999)["status"]=="error"
            if case=="late":
                assert request(w,"locate",job=job,key=1)["status"]=="ok"
                assert center(w,'query',job=job,filter={'subject':'Recovery'})['matches']==1
                restored=center(w,'query',job=job,filter={})
                chosen=center(w,'select',job=job,mode='all',revision=restored['revision'])
                assert chosen['sample']['subjectName'].endswith(restored['rows'][0]['name'])
            if case=="many":
                again=scan(w)
                assert request(w,"open_chunk",job=job,key=1)["status"]=="error"
                assert request(w,"open_chunk",job=again["job"],key=21)["status"]=="ok"
                selected=center(w,"select",job=again["job"],revision=again["revision"],mode="all")
                assert selected['supported']==21
                restored=center(w,"page",job=again["job"],revision=again["revision"])
                assert restored['supported']==21
                assert center(w,"open_chunk",job=again["job"],key=21)["hex"]=="4130"
        finally:
            w.close()
        assert sha256(path.read_bytes()).digest()==digest

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp),*sys.argv[1:])
