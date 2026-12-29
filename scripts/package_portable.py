"""Create and verify Windows x64 portable ZIPs from a Release build."""
import argparse
import hashlib
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from package_msix import PRODUCT, ROOT, release_version, require_x64


def write_archive(output, files):
    prefix = output.stem + "/"
    with ZipFile(output, "x", compression=ZIP_DEFLATED, compresslevel=6) as archive:
        for name, path in files.items():
            archive.write(path, prefix + name)
    with ZipFile(output) as archive:
        if archive.namelist() != [prefix + name for name in files]:
            raise ValueError("Unexpected ZIP contents")
        for name, path in files.items():
            with archive.open(prefix + name) as saved, path.open("rb") as source:
                if hashlib.file_digest(saved, "sha256").digest() != hashlib.file_digest(source, "sha256").digest():
                    raise ValueError(f"ZIP verification failed for {name}")
    print(output, output.stat().st_size, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    parser.add_argument("--webview2", type=Path, help="Extracted Microsoft x64 Fixed Version Runtime directory")
    args = parser.parse_args()
    release = args.build_dir / "Release"
    files = {
        "OpenMailStudio.exe": release / "OpenMailStudio.exe",
        "LICENSE": ROOT / "LICENSE",
        "THIRD_PARTY_NOTICES.txt": ROOT / "THIRD_PARTY_NOTICES.txt",
        "PRIVACY.md": PRODUCT / "privacy.md",
        "OpenMailStudio-NOTICES.txt": release / "OpenMailStudio-NOTICES.txt",
    }
    require_x64(files["OpenMailStudio.exe"])
    version = release_version(files["OpenMailStudio.exe"], PRODUCT / "AppxManifest.xml").removesuffix(".0")
    base = f"OpenMailStudio-{version}-x64"
    args.output_dir.mkdir(parents=True, exist_ok=True)
    write_archive(args.output_dir / (base + ".zip"), files)
    if args.webview2:
        runtime = args.webview2
        for name in ("msedgewebview2.exe", "msedge.dll"):
            require_x64(runtime / name)
        files["WebView2-README.md"] = ROOT / "docs" / "WebView2-README.md"
        for path in sorted(runtime.rglob("*")):
            if path.is_file():
                files["WebView2/" + path.relative_to(runtime).as_posix()] = path
        write_archive(args.output_dir / (base + "-with-WebView2.zip"), files)


if __name__ == "__main__":
    main()
