"""Headless fixtures for the less common image codecs."""
import io
import json
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
import tempfile

from fixtures import png


def exr(w, h):
    def attr(name, kind, data):
        return name+b"\0"+kind+b"\0"+struct.pack("<I", len(data))+data

    bounds = struct.pack("<4I", 0, 0, w-1, h-1)
    channels = b"".join(name+b"\0"+struct.pack("<4I", 2, 0, 1, 1) for name in (b"B", b"G", b"R"))
    head = (struct.pack("<II", 20000630, 2) + attr(b"channels", b"chlist", channels+b"\0")
            + attr(b"compression", b"compression", b"\0")
            + attr(b"dataWindow", b"box2i", bounds) + attr(b"displayWindow", b"box2i", bounds)
            + attr(b"lineOrder", b"lineOrder", b"\0") + attr(b"pixelAspectRatio", b"float", struct.pack("<f", 1))
            + attr(b"screenWindowCenter", b"v2f", bytes(8)) + attr(b"screenWindowWidth", b"float", struct.pack("<f", 1))
            + b"\0")
    row = b"".join(struct.pack("<f", val)*w for val in (0, 0, 1))
    start = len(head)+h*8
    offsets = b"".join(struct.pack("<Q", start+i*(8+len(row))) for i in range(h))
    return head+offsets+b"".join(struct.pack("<II", i, len(row))+row for i in range(h))


def ico(data):
    return struct.pack("<HHHBBBBHHII", 0, 1, 1, 4, 4, 0, 0, 1, 32, len(data), 22)+data


def test(binaries):
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp)
        folder = base/"images"
        folder.mkdir()
        dib = struct.pack("<IiiHH6I", 40, 4, 8, 1, 32, 0, 64, 0, 0, 0, 0)
        for file, data in {
            "landscape.png": png(10, 713, 361),
            "sky.hdr": b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 4\n"+bytes([128,0,0,129])*16,
            "skybox.exr": exr(4, 4),
            "pixel.ico": ico(png(0, 4, 4)),
            "tile.ico": ico(dib+bytes([0,0,255,255])*16+bytes(16)),
            "map.tga": struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 4, 4, 24, 32)+bytes([0,0,255])*16,
        }.items():
            (folder/file).write_bytes(data)
        decoded = {}
        for i, binary in enumerate(binaries):
            home = base/str(i)
            cli = [binary, "--home", home]
            subprocess.check_output([*cli, "add", folder])
            report = json.loads(subprocess.check_output([*cli, "scan", "-j", "2"]))
            db = sqlite3.connect(home/"catalog.sqlite")
            rows = db.execute("SELECT path,width,height,thumb FROM files JOIN blobs USING(hash) ORDER BY path").fetchall()
            if sys.platform != "win32":
                from PIL import Image
                db.execute("attach database ? as cache", (str(home/"thumbs.sqlite"),))
                for path, data in db.execute("select path, data from files join cache.thumbs using(hash)"):
                    im = Image.open(io.BytesIO(data)).convert("RGBA")
                    assert im.size == ((256, 130) if path == "landscape.png" else (4, 4)), im.size
                    expected = decoded.setdefault(path, im.tobytes())
                    assert im.tobytes() == expected, path
            db.close()
            print(rows, flush=True)
            assert len(rows) == 6 and all(r[1:] == ((713, 361, 1) if r[0] == "landscape.png" else (4, 4, 1)) for r in rows), report


if __name__ == "__main__":
    test([Path(p).resolve() for p in sys.argv[1:]])
