"""Create the synthetic phase 5 benchmark inputs ONCE, in a fresh directory.

Usage: python workspace_baseline_inputs.py FIXTURE_BUILDER_DIRECTORY WORKER NEW_DIRECTORY
Use the same directory and SHA-256s for both sides of a comparison.
"""
import hashlib
import struct
import subprocess
import sys
import zlib
from pathlib import Path

builders, worker, out = [Path(s).resolve() for s in sys.argv[1:]]
out.mkdir()
run = lambda *args: subprocess.run(args, check=True, stdout=subprocess.DEVNULL)
run(builders/"browse_fixture_builder.exe", out/"scale.pst", "--scale", "8192")
run(builders/"cli_fixture_builder.exe", out/"convert.ost", "--complete", "800")
# Same Unicode 512-byte-page SO control as tests/eml_export_test.py. This is not a 4K OST.
with (out/"convert.ost").open("r+b") as f:
    header = bytearray(f.read(564))
    assert header[8:10] == b"SM"
    header[8:10] = b"SO"
    for offset, end in ((4, 479), (524, 524)):
        struct.pack_into("<I", header, offset, zlib.crc32(header[8:end], 0xffffffff) ^ 0xffffffff)
    f.seek(0)
    f.write(header)
mail = out/"mail.pst"
run(builders/"browse_fixture_builder.exe", mail, "--export")
identity = hashlib.sha256(mail.read_bytes()).hexdigest()
for ext in ("eml", "msg"):
    run(worker, "--export-"+ext, "2097220", "--snapshot", identity, mail, out/("single."+ext))
for path in sorted(out.iterdir()):
    print(path.name, path.stat().st_size, hashlib.sha256(path.read_bytes()).hexdigest())
