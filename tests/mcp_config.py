import json, subprocess, sys, tempfile, tomllib
from pathlib import Path
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    (root/'launcher.exe').touch()
    def call(client,op):
        result=json.loads(subprocess.check_output([sys.argv[1],tmp,client,op]))
        print(client,op,result.get('state',result.get('error')))
        return result
    for client,name,table,parse,seed in [
        ('codex','config.toml','mcp_servers',tomllib.loads,'[mcp_servers.other]\ncommand="SECRET_MARK"\n'),
        ('claude','claude_desktop_config.json','mcpServers',json.loads,'{"mcpServers":{"other":{"command":"SECRET_MARK"}}}')]:
        path=root/client/name
        assert call(client,'inspect')['state']=='ready' and not path.exists()
        assert call(client,'add')['state']=='restart'
        assert call(client,'remove')['state']=='ready'
        path.write_text('{broken')
        assert call(client,'add')['error']=='invalid_config'
        assert path.read_text()=='{broken'
        path.write_text(seed.replace('other','openmailstudio'))
        assert call(client,'add')['error']=='conflict'
        path.write_text(seed)
        if client=='codex':
            assert call(client,'race')['error']=='conflict'
            assert path.read_text()==seed
            result=call(client,'cli')
            if result.get('state')!='unavailable':
                assert result['state']=='restart'
                assert call(client,'remove')['state']=='ready'
        path.chmod(0o444)
        try:
            assert call(client,'add')['error']=='access_denied'
            assert path.read_text()==seed
        finally:path.chmod(0o666)
        assert call(client,'add')['state']=='restart'
        data=path.read_bytes()
        assert call(client,'add')['state']=='restart' and path.read_bytes()==data
        t=parse(data.decode())[table]
        assert t['other']['command']=='SECRET_MARK'
        assert t['openmailstudio']['args'][0]=='--mcp'
        path.write_bytes(data.replace(b'launcher',b'modified'))
        assert call(client,'remove')['error']=='conflict'
        path.write_bytes(data)
        assert call(client,'remove')['state']=='ready'
        assert parse(path.read_text())==parse(seed)
        assert not any(b'SECRET_MARK' in f.read_bytes() for f in (root/'state').glob('*') if f.is_file())
        # The two builds share one client entry but have independent registration records.
        dev=root/'openmailstudio-workspace.exe'
        store=root/'Microsoft/WindowsApps/OpenMailStudioMcp.exe'
        store.parent.mkdir(parents=True,exist_ok=True)
        for launcher in (dev,store):
            launcher.touch()
        assert call(client,'dev-add')['state']=='restart'
        original=path.read_bytes()
        record=root/'OpenMailStudio/McpDev'/(client+'.registration')
        old=record.read_bytes()
        assert call(client,'store-inspect')['state']=='other_build'
        for op in ('store-add','store-remove'):
            assert call(client,op)['error']=='conflict'
        assert path.read_bytes()==original and record.read_bytes()==old
        path.write_bytes(original.replace(old,b'x'*36))
        assert call(client,'store-switch')['error']=='conflict'
        for unsupported in (b'Unknown.exe', b'OpenMailStudio-1.0.0.0-Preview-x64.exe'):
            modified=original.replace(dev.name.encode(),unsupported)
            assert modified!=original
            path.write_bytes(modified)
            assert call(client,'store-switch')['error']=='conflict'
            assert path.read_bytes()==modified and record.read_bytes()==old
        path.write_bytes(original)
        record.chmod(0o444)
        try:
            assert call(client,'store-switch')['error']=='access_denied'
            assert path.read_bytes()==original and record.read_bytes()==old
        finally:record.chmod(0o666)
        assert call(client,'store-switch')['state']=='restart'
        assert call(client,'store-switch')['error']=='conflict'
        assert not record.read_bytes()
        servers=parse(path.read_text())[table]
        assert set(servers)=={'other','openmailstudio'}
        assert Path(servers['openmailstudio']['command'])==store
        assert call(client,'store-inspect')['state']=='restart'
        assert call(client,'dev-inspect')['state']=='other_build'
        assert call(client,'dev-switch')['state']=='restart'
        assert Path(parse(path.read_text())[table]['openmailstudio']['command'])==dev
        assert call(client,'dev-remove')['state']=='ready'
        assert parse(path.read_text())==parse(seed)
    assert call('deepseek','add')['state']=='guide'
    assert call('deepseek','remove')['state']=='ready'
    print('config transactions OK')
