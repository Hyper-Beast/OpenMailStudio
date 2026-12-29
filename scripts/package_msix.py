"""Stage and verify the unsigned OpenMailStudio Store candidate; never sign or submit."""
import argparse
import ctypes
from hashlib import sha256
from pathlib import Path
import shutil
import struct
import subprocess
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PRODUCT = ROOT / "store/windows"
ENTRY = "OpenMailStudio.exe"
# Local package identity. Confirm the assigned identity before Store submission.
NAME = "KirinHuang.OpenMailStudio"
PUBLISHER = "CN=E39E8EA9-A803-49D1-9E53-804FC4721D8D"
FAMILY = NAME + "_jc6wphgy2m3am"
RETIRED = ("Windows.Services.Store.StoreContext",
           "quota.exhausted", "store_buy", "license_refresh")


def require_x64(exe):
    with exe.open("rb") as stream:
        if stream.read(2) != b"MZ":
            raise ValueError(f"Not an executable: {exe}")
        stream.seek(0x3C)
        offset = stream.read(4)
        if len(offset) != 4:
            raise ValueError(f"Truncated executable: {exe}")
        stream.seek(struct.unpack("<I", offset)[0])
        if stream.read(6) != b"PE\0\0\x64\x86":
            raise ValueError(f"Not an AMD64 executable: {exe}")


def identity(manifest):
    root = ET.parse(manifest).getroot()
    ident = root.find("{*}Identity").attrib
    apps = root.findall("./{*}Applications/{*}Application")
    if ((ident["Name"], ident["Publisher"], ident["ProcessorArchitecture"]) != (NAME, PUBLISHER, "x64")
            or len(apps) != 1 or apps[0].get("Executable") != ENTRY):
        raise ValueError("Wrong product identity, architecture or application entry")
    if root.find(".//{*}Extension[@Category='windows.fileTypeAssociation']") is not None:
        raise ValueError("OpenMailStudio must not register Windows file associations")
    aliases = apps[0].findall("./{*}Extensions/{*}Extension[@Category='windows.appExecutionAlias']")
    if (len(aliases) != 1 or aliases[0].get("Executable") != ENTRY or
            [a.get("Alias") for a in aliases[0].iter() if a.tag.endswith("}ExecutionAlias")] != ["OpenMailStudioMcp.exe"]):
        raise ValueError("Missing or unexpected MCP execution alias")
    return ident["Version"]


def release_version(exe, manifest):
    expected = identity(manifest)
    api = ctypes.WinDLL("version.dll")
    path = str(exe.resolve())
    size = api.GetFileVersionInfoSizeW(path, None)
    if size <= 0:
        raise ValueError(f"Missing executable version: {exe}")
    data = ctypes.create_string_buffer(size)
    fixed = ctypes.POINTER(ctypes.c_uint32)()
    length = ctypes.c_uint()
    # The VS_FIXEDFILEINFO root stores file and product versions independently of locale.
    if (not api.GetFileVersionInfoW(path, 0, size, data)
            or not api.VerQueryValueW(data, "\\", ctypes.byref(fixed), ctypes.byref(length))
            or length.value < 6 * 4 or not fixed or fixed[0] != 0xFEEF04BD):
        raise ValueError(f"Invalid executable version: {exe}")
    for label, offset in (("FileVersion", 2), ("ProductVersion", 4)):
        high, low = fixed[offset:offset + 2]
        actual = f"{high >> 16}.{high & 0xffff}.{low >> 16}.{low & 0xffff}"
        if actual != expected:
            raise ValueError(f"{exe} {label} {actual} does not match manifest {expected}. Rebuild the executable.")
    return expected


def inventory(folder):
    identity(folder / "AppxManifest.xml")
    files = {p.relative_to(folder).as_posix(): p for p in folder.rglob("*") if p.is_file()}
    if [key for key in files if key.lower().endswith((".exe", ".dll"))] != [ENTRY]:
        raise ValueError("OpenMailStudio requires exactly one EXE and no private DLLs")
    require_x64(files[ENTRY])
    pe = files[ENTRY].read_bytes()
    if FAMILY.encode("utf-16le") not in pe:
        raise ValueError("Missing production package identity")
    for value in RETIRED:
        if any(value.encode(enc) in pe for enc in ("utf-8", "utf-16le")):
            raise ValueError("Retired paid feature in executable: " + value)
    notes = files["OpenMailStudio-NOTICES.txt"].read_text(encoding="utf-8")
    if "GPL-3.0-only" not in notes or "Version 3, 29 June 2007" not in notes:
        raise ValueError("Missing project license in notices")
    return {key: sha256(path.read_bytes()).hexdigest() for key, path in files.items()}


def check_build_paths(binary, build):
    # C++/WinRT can embed the full paths of both sources and generated headers.
    image = binary.lower()
    for root in (ROOT, build):
        for path in (str(root), root.as_posix()):
            for encoding in ("utf-8", "utf-16le"):
                if path.encode(encoding).lower() in image:
                    raise ValueError("Local build path in Store executable. Rebuild the Release target.")


def check_source(config):
    if f"CMAKE_HOME_DIRECTORY:INTERNAL={ROOT.as_posix()}" not in config:
        raise ValueError("Build belongs to a different source tree")
    if not (ROOT / "engine/CMakeLists.txt").is_file():
        raise ValueError("Missing integrated engine")
    license_text = (ROOT / "LICENSE").read_text(encoding="utf-8")
    notices = (ROOT / "THIRD_PARTY_NOTICES.txt").read_text(encoding="utf-8")
    if "Version 3, 29 June 2007" not in license_text or "GPL-3.0-only" not in notices:
        raise ValueError("Expected GPLv3 license and project notices")
    if "OST2PST contributors" not in notices or "libpff-export-member-read.patch" not in notices:
        raise ValueError("Missing integrated engine acknowledgements")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    parser.add_argument("--makeappx", default="makeappx.exe")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    config = set((build/"CMakeCache.txt").read_text(encoding="utf-8").splitlines())
    for flag in ("OPENMAILSTUDIO_STATIC_RUNTIME:BOOL=ON", "OPENMAILSTUDIO_BUILD_GUI:BOOL=ON",
                 "OPENMAILSTUDIO_WORKSPACE_PREVIEW:BOOL=ON", "OPENMAILSTUDIO_EXPERIMENTAL_PREVIEW:BOOL=OFF"):
        if flag not in config:
            parser.error("Unsupported release configuration: " + flag)
    check_source(config)
    check_build_paths((build/"Release"/ENTRY).read_bytes(), build)
    version = release_version(build/"Release"/ENTRY, PRODUCT/"AppxManifest.xml")
    out = args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=False)
    stage, unpack = out/"stage", out/"unpacked"
    stage.mkdir()
    for name, src in {
        ENTRY: build/"Release"/ENTRY, "AppxManifest.xml": PRODUCT/"AppxManifest.xml",
        "LICENSE": ROOT/"LICENSE", "PRIVACY.md": PRODUCT/"privacy.md",
        "THIRD_PARTY_NOTICES.txt": ROOT/"THIRD_PARTY_NOTICES.txt",
        "OpenMailStudio-NOTICES.txt": build/"workspace-ui/OpenMailStudio-NOTICES.txt",
        **{"Assets/"+n+".png": PRODUCT/"Assets"/(n+".png") for n in ("StoreLogo","Square44","Square150")}
    }.items():
        target=stage/name
        target.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(src,target)
    expected = inventory(stage)
    # Check the selected Store target, independently of the preview toggle.
    # A stale build can otherwise silently package the wrong OCR provider.
    oneocr = "OPENMAILSTUDIO_ONEOCR_STORE:BOOL=ON" in config
    binary = (stage / ENTRY).read_bytes()
    for marker in ("--picture-worker", "SnippingTool.Vision.dll", "oneocr.onemodel"):
        if (marker.encode("utf-16le") in binary) != oneocr:
            raise ValueError("Rebuild OpenMailStudio to match OPENMAILSTUDIO_ONEOCR_STORE")
    print("Store OCR:", "local OneOCR with Windows fallback" if oneocr else "Windows only")
    display_version = version.removesuffix(".0")
    candidate = out/("OpenMailStudio-"+display_version+"-x64.msix")
    subprocess.run([args.makeappx,"pack","/d",stage,"/p",candidate],check=True)
    subprocess.run([args.makeappx,"unpack","/p",candidate,"/d",unpack],check=True)
    actual = inventory(unpack)
    for key in ("AppxBlockMap.xml","[Content_Types].xml"):
        actual.pop(key,None)
    if actual != expected:
        raise ValueError("Unpacked payload differs from staging")
    # Check the archive as well: MakeAppx unpack may omit OPC metadata.
    import zipfile
    with zipfile.ZipFile(candidate) as archive:
        if sorted(archive.namelist()) != sorted([*expected,"AppxBlockMap.xml","[Content_Types].xml"]):
            raise ValueError("Unexpected member in MSIX")
    print("Verified payload:", expected)
    print(candidate, sha256(candidate.read_bytes()).hexdigest())


if __name__=="__main__":
    main()
