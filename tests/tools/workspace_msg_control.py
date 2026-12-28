"""Compare every stream of two controlled MSG exports except their generated timestamps."""
import struct
import sys
import olefile


with olefile.OleFileIO(sys.argv[1]) as a, olefile.OleFileIO(sys.argv[2]) as b:
    assert a.listdir(streams=True, storages=True) == b.listdir(streams=True, storages=True)
    for path in a.listdir():
        left, right = [bytearray(o.openstream(path).read()) for o in (a, b)]
        if path == ["__properties_version1.0"]:
            for buf in (left, right):
                for pos in range(32, len(buf), 16):
                    if struct.unpack_from("<I", buf, pos)[0] in (0x30070040, 0x30080040):
                        assert int.from_bytes(buf[pos+8:pos+16], "little") > 0
                        buf[pos+8:pos+16] = bytes(8)
        assert left == right, path
    if sys.argv[3:] != ["--streams-only"]:
        assert len(sys.argv) == 3
        assert a.openstream(["__attach_version1.0_#00000000", "__substg1.0_37010102"]).read() == b"Z"*12000
