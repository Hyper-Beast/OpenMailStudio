import hashlib, json, os, sqlite3, subprocess, sys, tempfile, time
from pathlib import Path
from mcp_test import Client,hold_queue,run

def history_failures(root,exe,sample,ui):
    # Faults only in the synthetic database. No need to fill the user's disk.
    with Client(exe) as client:
        hit=run(client,'search_messages',sources=[str(sample)])
        out=root/'manifest-retry'
        args=dict(resultId=hit['resultId'],directory=str(out),requestId='transient')
        db=sqlite3.connect(root/'state/activity.db')
        try:
            db.execute("""CREATE TRIGGER reject_start BEFORE INSERT ON activity
                          WHEN NEW.op='export_manifest'
                          BEGIN SELECT RAISE(ABORT,'simulated insert error'); END""")
            client.call('export_manifest',err='history_io',**args)
            assert not out.exists()
            db.execute('DROP TRIGGER reject_start')
            db.execute("""CREATE TRIGGER reject_end BEFORE UPDATE OF z ON activity
                          WHEN NEW.op='export_manifest' AND NEW.z>0
                          BEGIN SELECT RAISE(ABORT,'simulated completion error'); END""")
            with Client(exe) as peer:
                other=run(peer,'search_messages',sources=[str(sample)])
                with hold_queue():
                    first=client.call('export_manifest',**args)
                    assert first['status']=='queued'
                    assert client.call('export_manifest',**args)['jobId']==first['jobId']
                    client.call('export_manifest',err='idempotency_conflict',**dict(args,directory=str(root)))
                    peer.call('export_manifest',err='reconcile_output',**dict(args,resultId=other['resultId']))
                    assert not out.exists()
                result=client.wait(**first)
            assert result['status']=='succeeded'
            assert result['saved']==1 and result['historyError']
            assert client.call('export_manifest',**args)==result
            db.execute("""CREATE TRIGGER reject_second BEFORE UPDATE OF z ON activity
                          WHEN NEW.op='find_mailboxes' AND NEW.z>0
                          BEGIN SELECT RAISE(ABORT,'simulated second error'); END""")
            second=run(client,'find_mailboxes',path=str(root))
            assert second['historyError']
            db.execute('DROP TRIGGER reject_second')
            # A persistently failing row must not block later completions.
            deadline=time.monotonic()+6
            while True:
                rows=dict(db.execute('SELECT k,state FROM activity WHERE k IN (?,?)',
                                     (result['jobId'],second['jobId'])))
                assert rows[result['jobId']]!='succeeded'
                if rows[second['jobId']]=='succeeded':break
                assert time.monotonic()<deadline,rows
                time.sleep(.1)
            db.execute('DROP TRIGGER reject_end')
            deadline=time.monotonic()+6
            while True:
                rows=[r for r in ui()['rows'] if r['op']=='export_manifest']
                assert len(rows)==1 and rows[0]['jobId']==result['jobId']
                if rows[0]['status']=='succeeded':
                    assert rows[0]['saved']==1 and rows[0]['end']
                    break
                assert time.monotonic()<deadline,rows
                time.sleep(.1)
        finally:
            db.close()
    with Client(exe) as reopened:
        hit=run(reopened,'search_messages',sources=[str(sample)])
        args['resultId']=hit['resultId']
        for target in (str(out),str(out)+'\\',out.as_posix(),str(out).upper(),str(root)+'\\\\'+out.name):
            reopened.call('export_manifest',err='reconcile_output',**dict(args,directory=target))
        # An older installation recorded the exact spelling, including drive case.
        legacy=dict(args,requestId='legacy',directory=str(out).upper())
        entry=['export_manifest',legacy['requestId'],legacy['directory'],'']
        digest=hashlib.sha256(json.dumps(entry,separators=(',',':'),ensure_ascii=False).encode()).hexdigest()
        db=sqlite3.connect(root/'state/activity.db')
        try:
            with db:db.execute('INSERT INTO receipts VALUES(?)',(digest,))
        finally:
            db.close()
        reopened.call('export_manifest',err='reconcile_output',**legacy)
    assert len(list(out.iterdir()))==1
    assert [r['status'] for r in ui()['rows'] if r['op']=='export_manifest']==['succeeded']
    print('Failed enqueue rolled back, completion recovered, pending and restarted replays blocked')

def cancel_queued(exe,root,ui):
    with Client(exe) as client, hold_queue():
        first=client.call('find_mailboxes',path=str(root))
        for via in ('rpc','ui','notification'):
            job=client.call('find_mailboxes',path=str(root))
            assert job['status']=='queued'
            if via=='ui':
                ui('cancel',job['jobId'])
            elif via=='notification':
                client.rpc('notifications/cancelled',dict(requestId=client.i),notify=True)
            else:
                client.call('cancel_job',jobId=job['jobId'])
            report=client.call('get_job_report',jobId=job['jobId'],waitMs=2000)
            assert report['status']=='cancelled' and report['processed']==0,(via,report)
            row=next(r for r in ui()['rows'] if r['jobId']==job['jobId'])
            assert row['status']=='cancelled' and row['end']
            assert client.call('get_job_status',jobId=first['jobId'])['status']=='queued'
        client.call('cancel_job',jobId=first['jobId'])
        assert client.wait(**first)['status']=='cancelled'
    print('Queued cancellation completes while an earlier job is still blocked')

if __name__=='__main__':
    exe,driver,builder=sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix='SECRET_MARK_') as tmp:
        root=Path(tmp)
        os.environ['OPENMAILSTUDIO_MCP_TEST_HOME']=str(root/'state')
        def ui(op='history',key=''):
            return json.loads(subprocess.check_output([driver,tmp,op,key]))
        with Client(exe) as probe:
            probe.rpc('ping')
            display=ui('display')
            assert display['online']=={'codex':1} and display['rows']==[]
        assert ui('display')['history']==0 and ui()['history']==2
        with Client(exe) as active:
            run(active,'find_mailboxes',path=tmp)
            assert ui('display')['history']==2
        assert ui('display')['history']==3
        ui('clear')
        # Old entries can straddle the 50-row page boundary. Activity elsewhere
        # during the short connection must not be attributed to its session.
        db=sqlite3.connect(root/'state/activity.db')
        def event(session,op,state,stamp):
            db.execute("INSERT INTO activity(k,s,c,op,t,z,state) VALUES(?,?,'codex',?,?,?,?)",
                       (session+op+str(stamp),session,op,stamp,stamp,state))
        for i in range(51):
            event('other','search_messages','succeeded',1000+10*i)
        for session,duration,ending in [('short',187,'disconnected'),('edge',2000,'disconnected'),
                                        ('long',2001,'disconnected'),('crash',10,'interrupted')]:
            event(session,'connect','connected',1005)
            event(session,'disconnect',ending,1005+duration)
        db.commit()
        db.close()
        first,second=ui('display'),ui('display','50')
        assert first['history']==second['history']==55 and len(first['rows'])==50
        visible=first['rows']+second['rows']
        assert len({r['jobId'] for r in visible})==55
        assert {r['session'] for r in visible}=={'other','long','crash'}
        assert ui()['history']==59
        ui('clear')
        sample=root/'mailbox.pst'
        subprocess.run([builder,sample,'--center','21'],check=True,stdout=-3)
        history_failures(root,exe,sample,ui)
        cancel_queued(exe,root,ui)
        ui('clear')
        with Client(exe) as reader:
            hit=run(reader,'search_messages',sources=[str(sample)],sender='Synthetic')
            read=run(reader,'get_message',message=hit['rows'][0]['message'],fields=['body'])
            job=reader.call('search_messages',sources=[str(sample),str(root/'missing.pst')],
                            query='SECRET_MARK',subject='invoice',recipient='Alex',includeBody=True,
                            **{'from':'2026-11-01','until':'2026-11-30'})
            assert reader.wait(**job)['status']=='partial'
            rows={r['jobId']:r for r in ui('display')['rows']}
            info=rows[job['jobId']]['detail']
            assert info['query']=='SECRET_MARK' and info['includeBody'] and info['recipient']=='Alex'
            assert info['mailboxes']==['mailbox.pst'] and info['failedSources']==1
            assert rows[read['jobId']]['detail']=={'fields':['body'],'mailboxes':['mailbox.pst']}
            other=root/'other.pst'
            subprocess.run([builder,other,'--center','19'],check=True,stdout=-3)
            frozen=run(reader,'search_messages',sources=[str(sample),str(other)],view='count')
            other.unlink()
            exported=run(reader,'export_messages','partial',resultId=frozen['resultId'],
                         directory=str(root/'out'),format='eml',requestId='missing-source')
            row=next(r for r in ui('display')['rows'] if r['jobId']==exported['jobId'])
            assert (row['saved'],row['failed'],row['detail']['failedSources'])==(21,19,1),row
            parts=run(reader,'export_attachments','partial',resultId=frozen['resultId'],
                      directory=str(root/'parts'),requestId='unscanned')
            detail=next(r['detail'] for r in ui('display')['rows'] if r['jobId']==parts['jobId'])
            assert detail['failedSources']==1 and detail['unknown']==19,detail
            damaged=root/'damaged.pst'
            subprocess.run([builder,damaged,'--recovery-bad','4'],check=True,stdout=-3)
            scan=run(reader,'search_attachments','partial',sources=[str(damaged)])
            detail=next(r['detail'] for r in ui('display')['rows'] if r['jobId']==scan['jobId'])
            assert detail['unknown']==scan['perSource'][0]['unreadable']==1,detail
            assert 'SECRET_MARK' not in json.dumps(ui())
            assert 'mailbox.pst' not in json.dumps(ui())
        assert 'SECRET_MARK' not in json.dumps(ui('display'))
        assert 'mailbox.pst' not in json.dumps(ui('display'))
        assert ui('details',job['jobId'])['error']=='expired_reference'
        ui('clear')
        with Client(exe) as a,Client(exe) as b,Client(exe,label='Claude') as c,Client(exe,label='DeepSeek') as d:
            d.rpc('ping')
            assert ui()['online']=={'codex':2,'claude':1,'deepseek':1}
            for _ in range(5):
                jobs=[(s,s.call('find_mailboxes',path=tmp)) for s in [a,b,c,d]]
                for s,j in jobs:
                    assert s.wait(**j)['status']=='succeeded'
            for i in range(501):
                job=a.call('find_mailboxes',path=tmp)
                while a.call('get_job_status',jobId=job['jobId'])['status'] in ['running','queued']:time.sleep(.001)
            hist=ui()['rows']
            assert len(hist)==500 and hist[0]['jobId']==job['jobId']
            with hold_queue():
                jobs=[client.call('find_mailboxes',path=tmp)['jobId'] for client in [a,b]]
                assert len(ui()['rows'])==502
                ui('clear')
                assert len(ui()['rows'])==2
                ui('cancel',jobs[0])
                assert a.wait(jobs[0])['status']=='cancelled'
            assert b.wait(jobs[1])['status']=='succeeded'
            with hold_queue():
                cancel=a.call('find_mailboxes',path=tmp)
                a.rpc('notifications/cancelled',dict(requestId=a.i),notify=True)
                assert a.wait(**cancel)['status']=='cancelled'
            crash=Client(exe)
            crash.rpc('ping')
            assert ui()['online']['codex']==3
            crash.p.kill();crash.p.wait()
            snap=ui()
            assert snap['online']['codex']==2 and any(x['status']=='interrupted' for x in snap['rows'])
            assert any(x['status']=='interrupted' for x in ui('display')['rows'])
            assert 'SECRET_MARK' not in json.dumps(ui())
        assert not ui()['online']
        for p in (root/'state').glob('*'):
            if p.is_file():assert b'SECRET_MARK' not in p.read_bytes()
        print('4 sessions, 501 + 2, UI cancel, clear, crash, privacy OK')
