"""Verify the package version against the built desktop executable without running it."""
from pathlib import Path
import sys
import tempfile
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from package_msix import PRODUCT, identity, release_version


def verify(exe):
    manifest = PRODUCT / "AppxManifest.xml"
    version = identity(manifest)
    assert release_version(exe, manifest) == version
    # A change only to the fourth component must still invalidate the old executable.
    prefix, revision = version.rsplit(".", 1)
    changed = f"{prefix}.{int(revision) ^ 1}"
    with tempfile.TemporaryDirectory() as temp:
        copy = Path(temp) / manifest.name
        tree = ET.parse(manifest)
        tree.find("{*}Identity").set("Version", changed)
        tree.write(copy, encoding="utf-8")
        try:
            release_version(exe, copy)
        except ValueError as error:
            assert f"FileVersion {version} does not match manifest {changed}" in str(error), error
        else:
            raise AssertionError("Packaging accepted a stale executable")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
