"""Synthetic stdio budgets. Always check UTF-8 sizes; opt in to exact offline token counts."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from mcp_test import Client, invoice, source


def compact(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':'))


def measure(exe, root, baseline=False, capture=None):
    codec = None
    if os.environ.get('OPENMAILSTUDIO_COUNT_TOKENS') == '1':
        import tiktoken
        codec = tiktoken.get_encoding('o200k_base')

    def record(label, texts, max_bytes, max_tokens):
        size = sum(len(text.encode()) for text in texts)
        tokens = sum(len(codec.encode_ordinary(text)) for text in texts) if codec else None
        if capture is not None:
            capture[label] = texts
        print(f'{label:20} {size:6} bytes   {tokens if codec else "-"} tokens')
        if not baseline:
            assert size <= max_bytes, (label, size)
            if codec:
                assert tokens <= max_tokens, (label, tokens)

    with Client(exe) as client:
        if capture is not None:
            capture['instructions'] = client.instructions
        record('tools/list', [compact(client.rpc('tools/list'))], 13000, 2650)
        pending = ('queued', 'running', 'cancelling')

        def job(name, /, **args):
            texts = []
            for _ in range(60):
                call = dict(name=name, arguments=args)
                reply = client.rpc('tools/call', call)
                text = reply['content'][0]['text']
                texts.extend((compact(call), text))
                data = json.loads(text)
                assert not reply['isError'], (name, data.get('error'))
                if data['status'] not in pending:
                    return data, texts
                name, args = 'get_job_report', dict(jobId=data['jobId'])
                time.sleep(.05)
            raise TimeoutError(name)

        search = dict(sources=[source(root, 'A')])
        mail, texts = job('search_messages', **search)
        assert mail['total'] == 150 and 'body' not in mail['rows'][0]
        record('mail', texts, 3200, 850)
        if not baseline:
            assert len(mail['rows']) == 5 and mail['nextCursor']
            assert 'mailbox' not in mail['rows'][0]
            assert client.call('get_job_report', jobId=mail['jobId']) == mail

        body, texts = job('get_message', message=mail['rows'][0]['message'], fields=['body'])
        assert body['truncated'] and body['nextOffset'] == len(body['body'])
        if not baseline:
            assert body['nextOffset'] == 512
        record('body', texts, 2000, 650)

        files, texts = job('search_attachments', **invoice(root))
        assert files['total'] == 128
        record('attachments', texts, 4400, 1250)
        if not baseline:
            counts, brief = job('search_attachments', view='count', **invoice(root))
            assert counts['total'] == 128 and counts['rows'] == [] and counts['coverage'] == 'partial'
            record('counts', brief, 2300, 650)

        def save(key, result, search_texts):
            dest = root / key
            report, export_texts = job('export_attachments', resultId=result['resultId'],
                                       directory=str(dest), groupBy='month', deduplicate=True,
                                       requestId=key, **({} if baseline else {'allowPartial': True}))
            assert report['status'] == 'partial' and report['failures']
            assert [report[k] for k in ('saved','duplicates','readFailed','remaining')] == [123,4,1,0]
            assert len(list(dest.rglob('*.pdf'))) == 123
            record('export-' + key, export_texts, 3100, 850)
            record('combined-' + key, search_texts + export_texts, 7500, 2100 if key == 'default' else 1500)

        save('default', files, texts)
        if not baseline:
            save('counted', counts, brief)


if __name__ == '__main__':
    exe, builder, *old = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix='MailTokenQA-') as tmp:
        root = Path(tmp)
        os.environ.update(LOCALAPPDATA=tmp, APPDATA=tmp, CODEX_HOME=tmp)
        for case in ('A', 'invoice0', 'invoice1', 'invoice2'):
            path = Path(source(root, case))
            path.parent.mkdir()
            subprocess.run([builder, path, '--center', case], check=True, stdout=subprocess.DEVNULL)
        for name, target in [('after', exe)] + ([('before', old[0])] if old else []):
            print(name)
            os.environ['OPENMAILSTUDIO_MCP_TEST_HOME'] = str(root / name)
            measure(target, root, name == 'before')
            if name == 'after' and old:
                (root / 'default').rename(root / 'checked')
