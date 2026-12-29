"""Free desktop and MCP regression tests. All client state and mail are synthetic."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import uuid
import xml.etree.ElementTree as ET

from center_fixture import Worker, ok
from mcp_test import Client, fixtures, run, source


def verify(root, worker, builder, release):
    for key in ("APPDATA", "LOCALAPPDATA", "CODEX_HOME", "USERPROFILE"):
        os.environ[key] = str(root / key)
        Path(os.environ[key]).mkdir()
    os.environ.pop("OPENMAILSTUDIO_MCP_TEST_HOME", None)
    fixtures(root, builder)
    record = Path(os.environ["LOCALAPPDATA"]) / "OpenMailStudio/McpDev/codex.registration"
    token = str(uuid.uuid4())
    for args in (["--mcp"], ["--mcp", token], ["--browse-worker"]):
        process = subprocess.run([release, *args], input=b"", capture_output=True, timeout=10)
        assert process.returncode == 5, (args[0], process.returncode)
    record.parent.mkdir(parents=True, exist_ok=True)
    record.write_text(token, encoding="ascii")

    desktop = Worker(worker)
    try:
        ok(desktop, "hello")
        ok(desktop, "open", path=source(root, 21))
        folder = next(f for f in ok(desktop, "folders", offset=0, count=64)["folders"] if f["normal"])
        messages = ok(desktop, "page", nid=folder["nid"], offset=0, count=64, associated=False)["items"]
        assert len(messages) == 21
        for i, message in enumerate(messages):
            for fmt in ("msg", "eml"):
                target = root / f"desktop-{i}.{fmt}"
                prepared = ok(desktop, "export_prepare", nid=message["nid"], path=str(target), format=fmt)
                ok(desktop, "export_commit", token=prepared["token"])
                assert target.stat().st_size == prepared["bytes"] > 0
    finally:
        desktop.close()

    with Client(release, token) as app:
        manifest = Path(__file__).resolve().parents[1] / "store/windows/AppxManifest.xml"
        expected = ET.parse(manifest).find("{*}Identity").get("Version").removesuffix(".0")
        assert app.version == expected, app.version
        for _ in range(51):
            count = run(app, "search_messages", sources=[source(root, 21)], view="count")
            assert count["total"] == 21 and count["coverage"] == "complete"
        results = run(app, "search_messages", sources=[source(root, n) for n in (19, 20, 21)])
        assert results["total"] == 60
        mail = run(app, "export_messages", resultId=results["resultId"], format="eml",
                   directory=str(root / "mail"), requestId="mail")
        assert mail["saved"] == 60
        assert len(list((root / "mail").rglob("*.eml"))) == 60
    with Client(release, token) as app:
        results = run(app, "search_attachments", sources=[source(root, "many")], pageSize=100)
        assert results["total"] == 21 and all(row["supported"] for row in results["rows"])
        files = run(app, "export_attachments", resultId=results["resultId"],
                    directory=str(root / "files"), requestId="files")
        assert files["saved"] == 21
        assert len([p for p in (root / "files").rglob("*") if p.is_file()]) == 21
        record.unlink()
        app.call("find_mailboxes", err="revoked", path=str(root))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="OpenMailStudio-test-") as folder:
        verify(Path(folder), *sys.argv[1:])
