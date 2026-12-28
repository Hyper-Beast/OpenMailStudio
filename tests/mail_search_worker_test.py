"""Synthetic-only browse search contract; no query/body/log persistence in the worker."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
from browse_worker_test import Worker

def run(args):
    with tempfile.TemporaryDirectory(prefix='openmailstudio-search-') as directory:
        source = Path(directory) / 'synthetic.ost'
        subprocess.run([args.fixture_builder, str(source), '--search'], check=True)
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        worker = Worker(args.worker)
        try:
            worker.call('hello')
            assert worker.call('open', path=str(source))['status'] == 'ok'
            folders = worker.call('folders', offset=0, count=64)['data']['folders']
            inbox = next(row['nid'] for row in folders if row['normal'] == 70)
            def search(query, folder=0, body=False, descendants=False, criteria=None):
                extra = {'subfolders':True} if descendants else {}
                if criteria is not None:
                    extra['criteria'] = criteria
                start = worker.call('search', query=query, nid=folder, include_body=body, **extra)
                assert start['status'] == 'ok'
                progress = start['data']
                token = progress['token']
                previous = dict(scanned=0, matches=0, incomplete=0)
                while not progress['finished']:
                    reply = worker.call('search_step', token=token)
                    assert reply['status'] == 'ok'
                    progress = reply['data']
                    assert all(progress[key] >= previous[key] for key in previous)
                    assert 0 <= progress['incomplete'] <= progress['scanned'] <= progress['total']
                    previous = progress
                ids = set()
                for offset in range(0, progress['matches'], 64):
                    page = worker.call('search_page', token=token, offset=offset, count=64)
                    assert page['status'] == 'ok'
                    assert page['data']['token'] == token
                    for item in page['data']['items']:
                        assert not item['associated'] and 'body' not in item
                        if criteria and 'attachment' in criteria:
                            assert item['attachment'] == criteria['attachment']
                        assert item['nid'] not in ids
                        ids.add(item['nid'])
                assert len(ids) == progress['matches']
                return ids, progress
            def expected(*indices):
                return {((65537+i)<<5)|4 for i in indices}
            def stats():
                return worker.call('stats')['data']
            for field,word,ids in [('subject','采购合同',expected(13,23)),('from','Alpha Buyer',expected(13))]:
                before=stats()
                assert search('',criteria={field:word})[0]==ids
                after=stats()
                assert not search('',criteria={field:'unused-new-keyword'})[0]
                warm=stats()
                assert warm['pc_reads']-after['pc_reads'] <= 2
                assert warm['header_cache_hits']-after['header_cache_hits'] >= 70
                for counter in ('recipient_table_reads','body_reads','parallel_bodies','attachment_payload_reads'):
                    assert warm[counter]==before[counter], (field,counter)
            # The three rows have the same display name. Only their typed SMTP search keys differ.
            for i,role in enumerate(('to','cc','bcc'),1):
                # First read the whole role, then answer all three addresses from the cached projection.
                search('',criteria={role:'nonexistent-person'})
                before=stats()
                for j in range(1,4):
                    ids,_=search('',criteria={role:f'person{j}@role.invalid'})
                    assert ids==(expected(42) if i==j else set())
                assert stats()['recipient_table_reads']==before['recipient_table_reads']
            assert search('person2@role.invalid',criteria={'bcc':'person3@role.invalid'})[0]==expected(42)
            before = worker.call('stats')['data']['pc_reads']
            _, cold = search('unmatched-header-one')
            after = worker.call('stats')['data']['pc_reads']
            _, warm = search('unmatched-header-two')
            warmed = worker.call('stats')['data']['pc_reads']
            assert cold['matches'] == warm['matches'] == 0 and cold['incomplete'] == warm['incomplete']
            assert warmed-after < after-before  # Damaged or oversized rows may still be read.
            # A running search exposes its very first hit. The frozen page remains
            # readable after the scan has advanced; sorting can move the selection.
            p = worker.call('search', query='Synthetic', nid=inbox, include_body=False)['data']
            while not p['matches'] and not p['finished']:
                p = worker.call('search_step', token=p['token'])['data']
            assert p['matches'] == 1 and not p['finished']
            def snapshot(through, anchor=0):
                extra = dict(anchor=anchor) if anchor else {}
                return worker.call('search_page', token=p['token'], offset=0, count=64, through=through,
                                   view=dict(filter='all', by='date', descending=True), **extra)['data']
            first = snapshot(1)['items'][0]['nid']
            assert worker.call('item', nid=first)['status'] == 'ok'
            reads_after_open = worker.call('stats')['data']['body_reads']
            while p['matches'] < 2 and not p['finished']:
                p = worker.call('search_step', token=p['token'])['data']
            more = snapshot(2, first)
            assert more['total'] > 1 and more['items'][more['anchor_index']]['nid'] == first
            assert [r['nid'] for r in snapshot(1)['items']] == [first]
            assert snapshot(p['total']+1)['code'] == 'search.page_range'
            assert search('采购合同', inbox)[0] == expected(13, 23)
            assert search('采购 合同', inbox)[0] == expected(13, 14, 15, 23)
            assert search('BUYER.ADDRESS@EXAMPLE.INVALID')[0] == expected(17)
            assert search('BeyondPageNeedle', inbox)[0] == expected(63)
            assert search('AcrossFolderNeedle', inbox)[0] == set()
            assert search('AcrossFolderNeedle')[0] == expected(70)
            parent = next(f['parent'] for f in folders if f['nid'] == inbox)
            assert not search('BeyondPageNeedle', parent)[0]
            assert search('BeyondPageNeedle', parent, descendants=True)[0] == expected(63)
            assert search('BeyondPageNeedle', inbox, descendants=True)[0] == expected(63)
            assert not search('AcrossFolderNeedle', inbox, descendants=True)[0]
            ids, progress = search('Synthetic', parent, descendants=True)
            assert len(ids)>64
            view = dict(filter='all', by='date', descending=False)
            def ordered(offset, view):
                return worker.call('search_page', token=progress['token'], offset=offset, count=64, view=view)['data']
            rows = ordered(0,view)['items'] + ordered(64,view)['items']
            assert {m['nid'] for m in rows} == ids
            assert rows == sorted(rows, key=lambda m:(m['date']==0,m['date'],m['nid']))
            unread = ordered(0,dict(view,filter='unread'))
            assert unread['total']==sum(m.get('read') is False for m in rows)
            assert search('needlebody42')[0] == set()
            assert search('', criteria={'subject':'采购 合同','from':'ALPHA'})[0] == expected(13)
            assert not search('', criteria={'subject':'Alpha Buyer'})[0]
            assert search('', criteria={'to':'recipientonly42'})[0] == expected(24)
            assert not search('', criteria={'bcc':'recipientonly42'})[0]
            assert search('case.sender', criteria={'cc':'buyer.address@'})[0] == expected(17)
            assert not search('', criteria={'to':'buyer.address@'})[0]
            assert search('', criteria={'attachment':True,'filename':'AttachmentOnly42.bin'})[0] == expected(18)
            for field,word,n in [('bcc','person3@role.invalid',42),('filename','AttachmentOnly42.bin',18)]:
                ids,p=search('',criteria={field:word})
                assert ids==expected(n)
                row=worker.call('search_page',token=p['token'],offset=0,count=1)['data']['items'][0]
                hit=row['match_excerpt']
                assert (hit['field'],hit['term'].lower(),hit['possible'])==(field,word.lower(),False)
            assert expected(25).issubset(search('',inbox,criteria={'attachment':False})[0])
            assert expected(25).isdisjoint(search('',inbox,criteria={'attachment':True})[0])
            assert not search('attachmentonly42.bin')[0]
            base_ms = 13300000000000
            # Regenerated MessageSize of fixture item 17, independently read with libpff.
            size = 13076
            advanced = dict(flagged=True, importance=2, sensitivity=3, read=True,
                            sentMin=base_ms+3000, sentEnd=base_ms+3001, dateMin=base_ms+3000,
                            modifiedEnd=base_ms+4001, expiresMin=base_ms+5000,
                            sizeMin=size, sizeEnd=size+1)
            assert search('', criteria=advanced)[0] == expected(17)
            for key, value in [('read',False), ('flagged',False), ('sentEnd',base_ms+3000),
                               ('sizeEnd',size), ('modifiedEnd',base_ms+4000)]:
                wrong = dict(advanced, **{key:value})
                if key == 'sentEnd': del wrong['sentMin']
                if key == 'sizeEnd': del wrong['sizeMin']
                assert not search('', criteria=wrong)[0], key
            assert not search('needlebody42',body=True,criteria={'subject':'no such subject'})[0]
            stats = worker.call('stats')['data']
            assert stats['body_reads'] == reads_after_open and stats['attachment_payload_reads'] == 0
            assert search('', criteria={'body':'needlebody42'})[0] == expected(18)
            assert not search('needlebody42',criteria={'body':'needlebody42'})[0]
            assert search('needlebody42', body=True)[0] == expected(18)
            assert search('HtmlOnlyNeedle 中文', body=True)[0] == expected(19)
            assert search('RtfOnlyNeedle', body=True)[0] == expected(20)
            assert search('LzfuOnlyNeedle', body=True)[0] == expected(35)
            assert search('WrappedHtmlNeedle', body=True)[0] == expected(37)
            assert not search('RtfDuplicateNeedle', body=True)[0]
            findings = worker.call('stats')['data']['search_findings']
            assert findings['search.rtf_html.complete'] and findings['search.body.body.property_type']
            assert findings['search.absent.class.contact'] and findings['search.absent.class.distribution_list']
            def item(i):
                return worker.call('item', nid=next(iter(expected(i))))['data']
            assert item(25)['body_state']=='absent' and item(25)['state']=='ok'
            assert all(item(i)['body_state']=='empty' for i in (3,38,39))
            assert item(40)['body_state']=='unavailable' and item(21)['body_state']=='rtf-only'
            assert item(37)['body'].strip()=='WrappedHtmlNeedle'
            rendered=worker.call('render', nid=next(iter(expected(37))),rtf_fonts=True)['data']
            assert rendered['kind']=='html'
            markup=bytes.fromhex(worker.call('render_resource',token=rendered['token'],url=rendered['url'],
                offset=0,count=65536)['data']['hex'])
            assert b'<strong>WrappedHtmlNeedle</strong>' in markup and b'RtfDuplicateNeedle' not in markup
            worker.call('render_close',token=rendered['token'])
            ids, unsupported = search('UnsupportedHiddenNeedle', body=True)
            assert ids==expected(36) and unsupported['incomplete'] > 0
            for word,kwargs,marked in [('条件命中',{'body':True},True),
                    ('',{'criteria':{'body':'VisibleTwice 条件命中'}},True),
                    ('VisibleTwice',{'body':True},False),('templateonlyword',{'body':True},True)]:
                ids,p=search(word,**kwargs)
                assert ids==expected(41)
                for request in ({},{'view':dict(filter='all',by='date',descending=True),'through':1}):
                    row=worker.call('search_page',token=p['token'],offset=0,count=1,**request)['data']['items'][0]
                    e=row.get('match_excerpt')
                    assert e and e['possible'] is marked
                    assert e['term'] in (('条件命中','templateOnlyWord') if marked else ('VisibleTwice',))
                    assert all('\0' not in e[k] for k in ('term','before','after'))
            assert not search('条件命中')[0] and not search('ignoreCode',body=True)[0]
            assert not search('ignoreSelector',body=True)[0]
            assert '条件命中' not in item(41)['body']
            assert search('LongBodyBoundaryNeedle', body=True)[0] == expected(22)
            ids, progress = search('nevermatches42', body=True)
            assert not ids and progress['incomplete'] >= 5
            old = progress['token']
            start = worker.call('search', query='AcrossFolderNeedle', nid=0, include_body=False)
            assert start['status'] == 'ok'
            assert worker.call('search_step', token=old)['data']['code'] == 'search.stale'
            scanning = worker.send('search_step', token=start['data']['token'])
            canceling = worker.send('cancel', target=scanning)
            replies = [worker.receive(), worker.receive()]
            assert {reply['id'] for reply in replies} == {scanning, canceling}
            assert next(row for row in replies if row['id'] == scanning)['status'] in ('ok', 'canceled')
            assert search('AcrossFolderNeedle')[0] == expected(70)
            assert worker.call('stats')['data']['attachment_payload_reads'] == 0
        finally:
            worker.close()
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest
        assert set(Path(directory).iterdir()) == {source}

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--worker', required=True)
    parser.add_argument('--fixture-builder', required=True)
    run(parser.parse_args())
