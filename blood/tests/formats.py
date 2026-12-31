"""Headless fixtures for the image, archive and waveform readers."""
import io
import json
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
import tempfile
import wave
import zipfile
import zlib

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
        with zipfile.ZipFile(folder/"legacy.zip", "w") as z:
            name = "Kit/notice.txt"
            payload = struct.pack("<BI", 1, zlib.crc32(name.encode())) + "Kit/注意.txt".encode()
            info = zipfile.ZipInfo(name)
            info.extra = struct.pack("<HH", 0x7075, len(payload)) + payload
            z.writestr(info, b"CC0")
            z.writestr("Kit/tall.png", png(8, 8, 32192))
        for width in (2, 3):
            with wave.open(str(folder/("bell.wav" if width == 2 else "whistle.wav")), "wb") as audio:
                audio.setparams((2, width, 22050, 0, "NONE", ""))
                # Out-of-phase channels must not cancel. Peaks alternate sides.
                scale = 1 << (8 * width - 2)
                audio.writeframes(b"".join(
                    v.to_bytes(width, "little", signed=True) for i in range(2048)
                    for v in ((scale, -scale) if i % 16 < 8 else (0, -scale // 2))))
        decoded = {}
        for i, binary in enumerate(binaries):
            home = base/str(i)
            cli = [binary, "--home", home]
            subprocess.check_output([*cli, "add", folder])
            report = json.loads(subprocess.check_output([*cli, "scan", "-j", "2"]))
            db = sqlite3.connect(home/"catalog.sqlite")
            assert db.execute("SELECT 1 FROM files WHERE path='legacy.zip!/Kit/注意.txt'").fetchone()
            assert db.execute("SELECT width,height,thumb FROM blobs WHERE height=32192").fetchone() == (8, 32192, 1)
            assert db.execute("SELECT count(*) FROM blobs WHERE ext='wav' AND thumb=1").fetchone() == (2,)
            rows = db.execute("""SELECT path,width,height,thumb FROM files JOIN blobs USING(hash)
                               WHERE blobs.kind='image' AND height<32192 ORDER BY path""").fetchall()
            if sys.platform != "win32":
                from PIL import Image
                db.execute("attach database ? as cache", (str(home/"thumbs.sqlite"),))
                for path, data in db.execute("select path, data from files join cache.thumbs using(hash)"):
                    im = Image.open(io.BytesIO(data)).convert("RGBA")
                    sizes = {"landscape.png": (256, 130), "legacy.zip!/Kit/tall.png": (1, 256)}
                    assert im.size == ((256, 128) if path.endswith(".wav") else sizes.get(path, (4, 4))), path
                    expected = decoded.setdefault(path, im.tobytes())
                    assert im.tobytes() == expected, path
            db.close()
            print(rows, flush=True)
            assert len(rows) == 6 and all(r[1:] == ((713, 361, 1) if r[0] == "landscape.png" else (4, 4, 1)) for r in rows), report


if __name__ == "__main__":
    test([Path(p).resolve() for p in sys.argv[1:]])
