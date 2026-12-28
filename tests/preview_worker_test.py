"""Bounded formatted-preview contexts; synthetic HTML/RTF and message-local raster CID data."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile
from browse_worker_test import Worker


def run(args):
    with tempfile.TemporaryDirectory(prefix='openmailstudio-preview-') as directory:
        source = Path(directory) / 'synthetic.ost'
        subprocess.run([args.fixture_builder, str(source), '--render'], check=True)
        digest = hashlib.sha256(source.read_bytes()).hexdigest()
        worker = Worker(args.worker)
        message = lambda i: ((65537 + i) << 5) | 4
        try:
            assert worker.call('hello')['data']['formatted']
            assert worker.call('open', path=str(source))['status'] == 'ok'
            folders=worker.call('folders',offset=0,count=64)['data']['folders']
            assert next(f for f in folders if f['normal']==70)['mail_visible']
            assert not next(f for f in folders if f['normal']==2)['mail_visible']  # Same name as inbox, contact class.
            assert not next(f for f in folders if f['name']=='Empty folder')['mail_visible']  # AttributeHidden.
            inbox=next(f['nid'] for f in folders if f['normal']==70)
            # An unflagged PNG/BMP referenced by HTML counts as inline. A duplicate CID
            # without a unique binding stays visible. Use the same decision for sorting.
            rows=[]
            for offset in (0,64):
                rows+=worker.call('page',nid=inbox,associated=False,offset=offset,count=64,
                                  view={'filter':'all','by':'attachment','descending':True})['data']['items']
            clips={r['nid']:r['attachment'] for r in rows}
            assert [clips[message(i)] for i in (25,26,27,28,62)]==[False,False,False,True,True]
            assert [r['attachment'] for r in rows]==sorted(clips.values(),reverse=True)
            stats=worker.call('stats')['data']
            assert stats['attachment_payload_reads']==0  # no duplicate check needed for the paperclip
            classified=worker.call('item',nid=message(62))['data']['attachments']
            assert {f['name']:f['hidden'] for f in classified}=={'inline.bmp':True,'copy.bmp':True,
                'different.bmp':False,'attached.bmp':False,'standalone.bmp':False,'keep.pdf':False}
            after_classification=worker.call('stats')['data']['attachment_payload_reads']

            def begin(i):
                response = worker.call('render', nid=message(i))
                assert response['status'] == 'ok', response
                data = response['data']
                assert data['token'] == response['id'] and data['nid'] == message(i)
                return data

            def resource(context, url=None, count=65536):
                content = bytearray()
                total = None
                mime = None
                while total is None or len(content) < total:
                    response = worker.call('render_resource', token=context['token'],
                                           url=url or context['url'], offset=len(content), count=count)
                    assert response['status'] == 'ok', response
                    data = response['data']
                    assert data['offset'] == len(content) and data['token'] == context['token']
                    assert data['url'] == (url or context['url'])
                    assert total is None or total == data['total']
                    total, mime = data['total'], data['mime']
                    block = bytes.fromhex(data['hex'])
                    assert len(block) == min(count, total-len(content))
                    content.extend(block)
                    assert data['more'] == (len(content) < total)
                return bytes(content), mime

            # The workspace must prefer the original HTML even when the text extractor
            # found a complete plain-text alternative. Plain-only mail needs no renderer.
            mixed = worker.call('item', nid=message(26))['data']
            assert mixed['attachments'][0].get('method') == 1
            reference=worker.call('item',nid=message(29))['data']['attachments'][0]
            assert reference.get('method')==2 and not reference['by_value'] and reference['state']=='ok'
            embedded=worker.call('item',nid=message(63))['data']['attachments'][0]
            assert embedded['method']==5 and not embedded['by_value'] and not embedded['hidden']
            assert embedded['state']=='ok' and embedded['name']=='Synthetic embedded mail'
            assert mixed['body_state'] == 'plain' and mixed['html_available'] is True
            assert worker.call('item', nid=message(0))['data']['html_available'] is False
            first, second = begin(26), begin(27)
            html, mime = resource(first)
            assert mime == 'text/html' and '采购合同'.encode() in html and b'<table>' in html
            # This is raw mail HTML, not a sanitizer. The actual renderer must hide CSS-hidden
            # text and prevent this script from appending its visible sentinel.
            assert b'HIDDEN_SHOULD_NOT_SELECT' in html and b'SCRIPT_SHOULD_NOT_RUN' in html
            image_url = re.search(rb"src='([^']+)'", html).group(1).decode()
            assert image_url == f"https://mail.invalid/{first['token']}/image/0"
            assert worker.call('stats')['data']['attachment_payload_reads'] == after_classification
            image, mime = resource(first, image_url, count=7)
            assert mime == 'image/bmp' and image[18] == 1
            assert worker.call('stats')['data']['attachment_payload_reads'] == after_classification+1
            other_url = f"https://mail.invalid/{second['token']}/image/0"
            other, _ = resource(second, other_url)
            assert other[18] == 2 and other != image
            for forbidden in (image_url, 'file:///C:/Windows/win.ini',
                              'https://example.invalid/image', 'cid:shared@example.invalid'):
                assert worker.call('render_resource', token=second['token'], url=forbidden,
                                   offset=0, count=64)['data']['code'] == 'preview.resource_denied'
            before = worker.call('stats')['data']['attachment_payload_reads']
            duplicate = begin(28)
            assert worker.call('render_resource', token=duplicate['token'],
                               url=f"https://mail.invalid/{duplicate['token']}/image/0",
                               offset=0, count=64)['status'] == 'error'
            reference = begin(29)
            assert worker.call('render_resource', token=reference['token'],
                               url=f"https://mail.invalid/{reference['token']}/image/0",
                               offset=0, count=64)['status'] == 'error'
            assert worker.call('stats')['data']['attachment_payload_reads'] == before
            rtf = begin(11)
            raw, mime = resource(rtf)
            assert rtf['kind'] == 'rtf' and mime == 'application/rtf' and raw.startswith(b'{\\rtf1')
            assert worker.call('render', nid=message(26))['data']['code'] == 'preview.context_limit'
            assert worker.call('render_close', token=duplicate['token'])['status'] == 'ok'
            replacement = begin(31)
            assert worker.call('render_resource', token=replacement['token'],
                               url=f"https://mail.invalid/{replacement['token']}/image/0",
                               offset=0, count=64)['data']['code'] == 'preview.image_format'
            assert worker.call('render_close', token=first['token'])['status'] == 'ok'
            assert worker.call('render_resource', token=first['token'], url=image_url,
                               offset=0, count=64)['data']['code'] == 'preview.stale'
            assert worker.call('render_resource', token=second['token'], url=second['url'],
                               offset=4*1024*1024, count=64)['data']['code'] == 'preview.resource_range'
            assert worker.call('render_close', token=replacement['token'])['status'] == 'ok'
            larger_image=begin(30)
            response=worker.call('render_resource',token=larger_image['token'],
                                url=f"https://mail.invalid/{larger_image['token']}/image/0",offset=0,count=65536)
            assert response['status']=='ok', response
            assert response['data']['total']==2*1024*1024+1
            assert worker.call('render_close',token=larger_image['token'])['status']=='ok'
            assert worker.call('item', nid=message(11))['data']['rtf_available']
            styled = worker.call('render', nid=message(11), rtf_fonts=True)['data']
            html, mime = resource(styled)
            assert styled['kind'] == 'html' and mime == 'text/html'
            assert b"font-family:'SimSun';font-size:14pt;" in html and '采购'.encode() in html
            assert b"font-family:'Arial';" in html and b' contract' in html
            assert worker.call('render_close', token=styled['token'])['status'] == 'ok'
            before = worker.call('stats')['data']['attachment_payload_reads']
            for index in (33, 34):
                unresolved = begin(index)
                response = worker.call('render_resource', token=unresolved['token'],
                                       url=f"https://mail.invalid/{unresolved['token']}/image/0",
                                       offset=0, count=64)
                assert response['data']['code'] == 'preview.image_metadata', response
                assert worker.call('render_close', token=unresolved['token'])['status'] == 'ok'
            assert worker.call('stats')['data']['attachment_payload_reads'] == before
            for index in (35, 36):
                compressed = begin(index)
                original, mime = resource(compressed)
                assert compressed['kind'] == 'rtf' and mime == 'application/rtf'
                assert (b'LzfuOnlyNeedle' if index == 35 else b'\\v UnsupportedHiddenNeedle') in original
                assert worker.call('render_close', token=compressed['token'])['status'] == 'ok'
            fallback = worker.call('item', nid=message(36))
            assert fallback['status'] == 'ok' and fallback['data']['body_state'] == 'rtf-only'
            assert fallback['data']['subject'] and not fallback['data']['body']
            assert worker.call('resource', nid=message(26), property=0x3701,
                               offset=0, count=64)['status'] == 'error'
            # A reopen releases all contexts, including those for the identical snapshot.
            assert worker.call('open', path=str(source))['status'] == 'ok'
            assert worker.call('render_resource', token=second['token'], url=second['url'],
                               offset=0, count=64)['data']['code'] == 'preview.stale'
            assert worker.call('render', nid=message(0))['data']['code'] == 'preview.no_rich_body'
            plain=worker.call('render',nid=message(4),allow_plain=True)['data']
            rendered,mime=resource(plain)
            assert mime=='text/html' and ('Synthetic body 4'+'文'*100000).encode() in rendered
            assert worker.call('render_close',token=plain['token'])['status']=='ok'
            assert worker.call('stats')['data']['index_builds'] == 1
            # Hidden inline data stays available to its CID renderer but not to Save As.
            hidden = worker.call('item', nid=message(26))['data']['attachments'][0]
            assert hidden['hidden'] and hidden['by_value']
            def chunk(i, child, offset=0):
                return worker.call('attachment_chunk', nid=message(i), attachment=child, offset=offset)
            child=chunk(63,embedded['nid'])
            assert child['status']=='ok' and child['data']['hex'].startswith('d0cf11e0a1b11ae1')
            duplicate=worker.call('item',nid=message(45))['data']['attachments']
            assert len(duplicate)==2 and all(f['name']=='synthetic.bin' and not f['hidden'] for f in duplicate)
            assert {chunk(45,f['nid'])['data']['hex'] for f in duplicate}=={'010203','040506'}
            assert chunk(26,hidden['nid'])['status']=='error'
            referenced=worker.call('item', nid=message(27))['data']['attachments'][0]
            assert referenced['hidden'] and chunk(27,referenced['nid'])['status']=='error'
            ordinary=next(f for f in classified if f['name']=='attached.bmp')
            assert not ordinary['hidden'] and ordinary['by_value']  # explicit attachment with a CID
            assert bytes.fromhex(chunk(62,ordinary['nid'])['data']['hex']) == image
            assert chunk(62,ordinary['nid']+0x400000)['status']=='error'
            linked=worker.call('item', nid=message(29))['data']['attachments'][0]
            denied=chunk(29,linked['nid'])
            assert not linked['by_value'] and denied['status']=='error' and denied['data']['code']=='browse.not_attachment'
            large=worker.call('item', nid=message(30))['data']['attachments'][0]
            output=bytearray()
            while True:
                part=chunk(30,large['nid'],len(output))['data']
                assert part['offset']==len(output) and part['total']==2*1024*1024+1
                output.extend(bytes.fromhex(part['hex']))
                if not part['more']: break
                if len(output)==32768:
                    assert chunk(30,large['nid'],1)['status']=='error'
                    # Background list scrolling must not release the active file transfer.
                    page=worker.call('page',nid=inbox,associated=False,offset=50,count=50)['data']
                    assert page['total']==70 and len(page['items'])==20
            assert output==image+bytes(2*1024*1024+1-len(image))
        finally:
            worker.close()
        assert hashlib.sha256(source.read_bytes()).hexdigest() == digest
        assert set(Path(directory).iterdir()) == {source}


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--worker', required=True)
    parser.add_argument('--fixture-builder', required=True)
    run(parser.parse_args())
