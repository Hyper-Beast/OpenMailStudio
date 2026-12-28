"""Keep the OpenMailStudio client contract when replacing the server behind a stable entry.

The alias is a local stand-in, not an installed package. Pass a known previous
developer executable as the optional fourth argument for a cross-build run.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import uuid
import xml.etree.ElementTree as ET

from mcp_test import Client, run

here = Path(__file__).resolve().parent
manifest = ET.parse(here.parent / 'store/windows/AppxManifest.xml')
version = manifest.find('{*}Identity').get('Version').removesuffix('.0')
baseline = json.loads((here / 'mcp_contract.json').read_text())
protocols = ('2024-11-05', '2025-03-26', '2025-06-18', '2025-11-25')


def verify_contract(client):
    tools = {t['name']: t for t in client.rpc('tools/list')['tools']}
    for name, old in baseline.items():
        tool = tools[name]
        assert tool['annotations']['readOnlyHint'] == old['readOnly'], name
        schema = tool['inputSchema']
        assert set(schema['required']) <= set(old['required']), name
        for key, kind in old['parameters'].items():
            field = schema['properties'][key]
            assert field['type'] == kind, (name, key)
            if kind == 'array':
                assert field['items']['type'] == 'string' and field['maxItems'] >= 1024
            if kind == 'integer':
                assert field['minimum'] <= (1 if key == 'pageSize' else 0)
                assert field['maximum'] >= (100 if key == 'pageSize' else 9007199254740991)


def stage_test_runtime(binary, destination):
    # The isolated alias has its own application directory. Instrumented
    # workers also need their app-local runtime there when they restart.
    asan = 'clang_rt.asan_dynamic-x86_64.dll'
    if (binary.parent / asan).is_file():
        for name in (asan, 'vcruntime140.dll', 'vcruntime140_1.dll'):
            library = binary.parent / name
            if library.is_file():
                shutil.copyfile(library, destination / name)


def exercise(root, current, driver, builder, previous):
    state = root / 'OpenMailStudio/Mcp'
    state.mkdir(parents=True)
    os.environ.update(LOCALAPPDATA=str(root), APPDATA=str(root / 'roaming'),
                      CODEX_HOME=str(root / 'codex'), OPENMAILSTUDIO_MCP_TEST_HOME=str(state))
    alias = root / 'Microsoft/WindowsApps/OpenMailStudioMcp.exe'
    alias.parent.mkdir(parents=True)
    assert [a.get('Alias') for a in manifest.findall('.//{*}ExecutionAlias')] == [alias.name]
    sample = root / 'mail.pst'
    subprocess.run([builder, sample, '--center', '21'], check=True, stdout=subprocess.DEVNULL)
    # Freeze the original storage format independently of today's config writer.
    keys = {name: str(uuid.uuid4()) for name in ('codex', 'claude', 'deepseek')}
    for name, key in keys.items():
        (state / (name + '.registration')).write_text(key)
    command = str(root) + '\\Microsoft/WindowsApps/OpenMailStudioMcp.exe'
    codex = root / 'codex/config.toml'
    claude = root / 'roaming/Claude/claude_desktop_config.json'
    codex.parent.mkdir()
    claude.parent.mkdir(parents=True)
    codex.write_bytes(('[mcp_servers.openmailstudio]\ncommand = ' + json.dumps(command, ensure_ascii=False)
                       + '\nargs = ["--mcp", "' + keys['codex'] + '"]\n').encode())
    claude.write_text(json.dumps({'mcpServers': {'openmailstudio': {
        'command': command, 'args': ['--mcp', keys['claude']]}}}))
    original = {f: f.read_bytes() for f in (codex, claude, *state.glob('*.registration'))}
    stage_test_runtime(previous, alias.parent)
    shutil.copyfile(previous, alias)
    old_results = {}
    for name, key in keys.items():
        with Client(alias, key, label=name) as old:
            result = run(old, 'search_messages', sources=[str(sample)], pageSize=1)
            assert result['total'] == 21 and result['nextCursor']
            old_results[name] = result['resultId']
    replacement = root / 'next.exe'
    stage_test_runtime(current, alias.parent)
    shutil.copyfile(current, replacement)
    replacement.replace(alias)
    for index, protocol in enumerate(protocols):
        name = list(keys)[index % len(keys)]
        status = json.loads(subprocess.check_output([driver, root, name, 'store-entry']))
        assert status.get('state') == ('guide' if name == 'deepseek' else 'restart'), (name, status)
        with Client(alias, keys[name], label=name, protocol=protocol) as upgraded:
            assert upgraded.version == version
            verify_contract(upgraded)
            run(upgraded, 'get_results', 'failed', resultId=old_results[name])
            result = run(upgraded, 'search_messages', sources=[str(sample)], pageSize=1)
            assert result['total'] == 21
            page = run(upgraded, 'get_results', resultId=result['resultId'],
                       cursor=result['nextCursor'], pageSize=1)
            assert page['rows'][0]['message'] != result['rows'][0]['message']
            print(name, protocol, upgraded.version, 'reconnect, 2.0 schema and paging OK')
    assert all(f.read_bytes() == data for f, data in original.items())


if __name__ == '__main__':
    current, driver, builder, *old = map(Path, sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix='MCP upgrade 测试 ') as tmp:
        exercise(Path(tmp), current, driver, builder, old[0] if old else current)
