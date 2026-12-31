"""Build input once, before registering it as a read-only source."""
import io
import math
from pathlib import Path
import struct
import wave
import zipfile
import zlib


def png(seed, width=48, height=32):
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data +
                struct.pack(">I", zlib.crc32(name + data)))

    pixels = b"".join(b"\0" + b"".join(
        bytes(((x + seed) % 256, (y + seed // 256) % 256, 64, 255))
        for x in range(width)) for y in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def tone():
    buf = io.BytesIO()
    with wave.open(buf, "wb") as wav:
        wav.setparams((1, 2, 22050, 0, "NONE", ""))
        wav.writeframes(b"".join(struct.pack("<h", int(12000 * math.sin(i * 0.13))) for i in range(4410)))
    return buf.getvalue()


def fixture(folder: Path, large=False):
    folder.mkdir()
    entries = {
        "İmage Pack/License.txt": b"CC0 public domain dedication",
        "İmage Pack/PNG/torchBlue02.png": png(1),
        "İmage Pack/PNG/torchBlue10.png": png(2),
        "İmage Pack/PNG/torchBlue01.png": png(0),
        "İmage Pack/Preview.png": png(3),
        "ΚΟΣ/coin_1.wav": tone(),
        "ΚΟΣ/README.md": b"Creative Commons Attribution",
        "ΚΟΣ/site.url": b"[InternetShortcut]\nURL=https://example.org/\n",
        "Ship Kit/OBJ/ship.obj": (b"mtllib ship.mtl\no Ship\nv 0 0 0\nv 1 0 0\nv 0 1 0\n"
                                  b"usemtl Sail\nf 1 2 3\n"),
        "Ship Kit/OBJ/ship.mtl": b"newmtl Sail\nKd 0.7 0.8 0.9\nmap_Kd ../Textures/sail.png\n",
        "Ship Kit/Textures/sail.png": png(4),
        "Ship Kit/License.md": b"MIT: Permission is hereby granted, free of charge",
        "Other Pack/coin-copy.wav": tone(),
        "Other Pack/.hidden/junk.jpg": b"hidden",
        "Other Pack/skip.png.meta": b"engine",
        "Excluded/dummy.png": b"excluded",
    }
    if large:
        for i in range(128):
            entries[f"Video Pack/Clip{i:04}x.mp4"] = struct.pack("<I", i) * 262144
        for i in range(256):
            entries[f"Pixel Kit/stoneWall{i:04}a.png"] = png(i + 10)
    for name, data in entries.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    with zipfile.ZipFile(folder / "fonts.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Font Kit/Font-Bold.ttf", b"bold")
        z.writestr("Font Kit/Font-Regular.ttf", b"regular")
        z.writestr("Font Kit/License.txt", b"Open Font License")
        z.writestr("Font Kit/__MACOSX/old.png", b"junk")
