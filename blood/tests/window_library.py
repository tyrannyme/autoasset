"""Make a small library of made-up packs to try the window with: python3 window_library.py FOLDER [--font FILE] [--big N] [--many N]

--font copies a font in as a pack. --big N adds N things in packs of 100, and five times as many files that are none, to feel how a big library is. --many N makes one pack of N pictures instead, to copy.
"""
import argparse
import math
from pathlib import Path
import random
import struct
import wave
import zipfile

from PIL import Image, ImageDraw

CC0 = "CC0 1.0 Universal\nTo the extent possible under law, the author has waived all copyright and related rights to this work.\nhttps://creativecommons.org/publicdomain/zero/1.0/\n"
MIT = "MIT License\n\nPermission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the \"Software\"), to deal in the Software without restriction.\n"


WORDS = """knight wizard archer thief baker miner sailor smith monk ranger witch farmer
red blue green gold grey play stop save load next back small wide round
hit knock drop scrape tap slam roll""".split()


class Shape:
    """Coloured solids, written as OBJ."""

    def __init__(self):
        self.v, self.f, self.colors = [], [], {}

    def add(self, points, faces, color):
        base = len(self.v) + 1
        self.v += points
        self.f += [(color, [base + i for i in f]) for f in faces]
        self.colors.setdefault(color, None)

    def box(self, x, y, z, w, h, d, color):
        p = [(x + (i & 1) * w - w / 2, y + (i >> 1 & 1) * h, z + (i >> 2 & 1) * d - d / 2) for i in range(8)]
        self.add(p, [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)], color)

    def tube(self, x, y, z, low, high, h, color, n=14):
        p = [(x + math.cos(i * math.tau / n) * r, y + dy, z + math.sin(i * math.tau / n) * r) for r, dy in ((low, 0), (high, h)) for i in range(n)]
        self.add(p, [(i, n + i, n + (i + 1) % n, (i + 1) % n) for i in range(n)] + [tuple(range(n)), tuple(reversed(range(n, 2 * n)))], color)

    def save(self, path):
        names = {c: f"m{i}" for i, c in enumerate(self.colors)}
        out = [f"mtllib {path.stem}.mtl"] + ["v %.4f %.4f %.4f" % p for p in self.v]
        last = None
        for color, face in self.f:
            if color != last:
                out.append("usemtl " + names[color])
                last = color
            out.append("f " + " ".join(map(str, face)))
        path.write_text("\n".join(out) + "\n")
        path.with_suffix(".mtl").write_text("".join("newmtl %s\nKd %.3f %.3f %.3f\n" % (n, *c) for c, n in names.items()))


WOOD, DARK, IRON, RED, SEA, SAND, LEAF, STONE = (.62, .42, .25), (.36, .23, .14), (.35, .37, .4), (.76, .24, .2), (.2, .5, .62), (.85, .74, .52), (.33, .55, .27), (.56, .55, .52)


def crate(r):
    s = Shape(); w = r.uniform(.8, 1.4)
    s.box(0, .05, 0, w, w * .9, w, WOOD)
    for x in (-1, 1):
        for z in (-1, 1):
            s.box(x * w * .47, 0, z * w * .47, .14, w, .14, DARK)
    return s


def barrel(r):
    s = Shape(); c = r.choice([WOOD, RED, SEA])
    s.tube(0, 0, 0, .38, .5, .6, c); s.tube(0, .6, 0, .5, .38, .6, c); s.tube(0, .3, 0, .47, .49, .08, IRON); s.tube(0, .84, 0, .49, .46, .08, IRON)
    return s


def lamp(r):
    s = Shape(); h = r.uniform(2, 3)
    s.tube(0, 0, 0, .3, .2, .25, IRON); s.tube(0, .25, 0, .07, .05, h, IRON); s.tube(0, h + .25, 0, .14, .24, .35, SAND); s.tube(0, h + .6, 0, .3, .03, .22, IRON)
    return s


def boat(r):
    s = Shape(); c = r.choice([RED, SEA, SAND]); n = 6
    for i in range(n):
        w = .5 + .5 * math.sin((i + .7) / n * math.pi)
        s.box(i * .5 - 1.25, .15 * abs(i - 2.5) * .5, 0, .5, .3, w * 1.1, c); s.box(i * .5 - 1.25, .3 + .15 * abs(i - 2.5) * .5, 0, .5, .06, w * 1.2, DARK)
    s.tube(0, .3, 0, .05, .04, 2, WOOD); s.box(.35, .9, 0, .7, 1.2, .03, (.92, .9, .84))
    return s


def tree(r):
    s = Shape(); h = r.uniform(.5, 1); s.tube(0, 0, 0, .16, .12, h, DARK, 8)
    for i in range(r.randint(2, 4)):
        g = r.uniform(-.06, .06); s.tube(0, h + i * .55, 0, 1 - i * .22, .08, .9, (LEAF[0] + g, LEAF[1] + g, LEAF[2]), 9)
    return s


def rock(r):
    s = Shape()
    for _ in range(r.randint(2, 4)):
        a = r.uniform(.4, .9); g = r.uniform(-.06, .06); s.tube(r.uniform(-.5, .5), 0, r.uniform(-.5, .5), a, a * r.uniform(.4, .8), a * r.uniform(.6, 1.2), tuple(c + g for c in STONE), 6)
    return s


def wall(r):
    s = Shape()
    for y in range(4):
        for x in range(4):
            g = r.uniform(-.07, .07); s.box(x * .62 - .93 + (y % 2) * .2, y * .33, 0, .58, .3, .4, tuple(c + g for c in STONE))
    return s


def sprite(r, side=16):
    im = Image.new("RGBA", (side, side)); c = tuple(r.randint(90, 240) for _ in range(3)); d = tuple(x * 6 // 10 for x in c)
    for y in range(2, side - 2):
        for x in range(side // 2):
            if r.random() < .62 - abs(y - side / 2) / side:
                for q in (x, side - 1 - x):
                    im.putpixel((q, y), (*(c if y < side * .6 else d), 255))
    return im


def button(r, w=380, h=120):
    im = Image.new("RGBA", (w, h)); d = ImageDraw.Draw(im); c = tuple(r.randint(70, 220) for _ in range(3))
    d.rounded_rectangle((4, 10, w - 5, h - 3), 28, tuple(x // 2 for x in c)); d.rounded_rectangle((4, 4, w - 5, h - 14), 28, c); d.rounded_rectangle((16, 12, w - 17, h // 2 - 4), 18, tuple(min(255, x + 34) for x in c))
    return im


def sound(path, r, seconds, rate=22050, music=False):
    n = int(seconds * rate); f = r.uniform(180, 900); out = bytearray(); noise = 0.0
    for i in range(n):
        t = i / rate
        if music:
            beat = t * 2 % 1; note = [1, 1.25, 1.5, 2, 1.5, 1.25][int(t * 2) % 6] * 165
            v = math.sin(t * note * math.tau) * math.exp(-beat * 3) * .5 + math.sin(t * note / 2 * math.tau) * .2
        else:
            noise = noise * .7 + r.uniform(-1, 1) * .3
            v = (math.sin(t * f * (1 - t * .4) * math.tau) * .6 + noise) * math.exp(-t * 7 / seconds) * min(1, t * 200)
        out += struct.pack("<h", int(max(-1, min(1, v)) * 30000))
    with wave.open(str(path), "wb") as w:
        w.setparams((1, 2, rate, n, "NONE", "")); w.writeframes(bytes(out))


def make(root, font=None, big=0):
    r = random.Random(7)

    def pack(name, license=CC0, readme=""):
        p = root / name; p.mkdir(parents=True, exist_ok=True)
        if license:
            (p / "LICENSE.txt").write_text(license)
        if readme:
            (p / "README.md").write_text(readme)
        return p

    p = pack("Harbor Props", readme="# Harbor Props\n\nCrates, barrels, lamps and boats for a small harbor town. One unit is one metre.\n")
    for name, make_one, n in (("crate", crate, 6), ("barrel", barrel, 6), ("lamp", lamp, 5), ("boat", boat, 5)):
        for i in range(n):
            make_one(r).save(p / f"{name}_{i + 1:02}.obj")
    p = pack("Meadow Nature", MIT)
    for i in range(12):
        tree(r).save(p / f"tree_{i + 1:02}.obj"); rock(r).save(p / f"rock_{i + 1:02}.obj")
    q = root / "Stone Walls"; q.mkdir(); (q / "License.txt").write_text(CC0)
    for i in range(9):
        wall(r).save(q / f"wall_{i + 1:02}.obj")
    with zipfile.ZipFile(root / "Stone Walls.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(q.iterdir()):
            z.write(f, f.name); f.unlink()
    q.rmdir()
    p = pack("Tiny Heroes")
    for i in range(60):
        sprite(r).save(p / f"{WORDS[i % 12]} {WORDS[12 + i // 12]}.png")
    p = pack("Round Buttons", license="")
    for i in range(18):
        button(r).save(p / f"{WORDS[17 + i % 6]} button {WORDS[23 + i // 6]}.png")
    p = pack("Tiny Heroes Big", MIT)
    for i in range(24):
        sprite(r, 24).save(p / f"{WORDS[i % 12]} giant {WORDS[12 + i // 12]}.png")
    p = pack("Wood and Metal Hits")
    for i in range(26):
        sound(p / f"{['wood', 'metal', 'door', 'coin'][i % 4]} {WORDS[26 + i // 4]}.wav", r, r.uniform(.2, 1.6))
    p = pack("Evening Loops", MIT)
    for i in range(4):
        sound(p / f"{['Harbor at dusk', 'Lanterns', 'Last boat home', 'Rain on the roof'][i]}.wav", r, 32 + i * 6, 11025, True)
    (root / "Harbor Props" / "broken_boat.glb").write_bytes(b"glTF\2\0\0\0 this is no model")
    (root / "Round Buttons" / "broken_button.png").write_bytes(b"\x89PNG\r\n\x1a\nnothing here")
    if font:
        p = pack("Plain Letters", "SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007\n"); (p / Path(font).name).write_bytes(Path(font).read_bytes())
    # a name for each, without a number: numbered pictures count as one moving picture
    for i in range(big):
        d = root / f"{WORDS[i // 100 % 12]} {WORDS[12 + i // 1200 % 11]} set {i // 100 + 1:03}"; d.mkdir(exist_ok=True)
        code = "".join("bdfgklmnprst"[i // 12 ** k % 12] + "aeio"[i // 7 ** k % 4] for k in range(4))
        name = f"{r.choice(['stone', 'grass', 'water', 'metal', 'cloth', 'tree', 'chest', 'door'])} {code}"
        if i % 20 == 0: crate(r).save(d / f"{name}.obj")
        elif i % 20 == 1: sound(d / f"{name}.wav", r, .3, 8000)
        else: sprite(r).save(d / f"{name}.png")
    for i in range(big // 4000):
        with zipfile.ZipFile(root / f"Papers {WORDS[i % 12]}.zip", "w") as z:
            for k in range(20000):
                z.writestr(f"notes/{k // 200:03}/{k:05}.txt", str(i * 20000 + k))


if __name__ == "__main__":
    a = argparse.ArgumentParser(description=__doc__); a.add_argument("folder"); a.add_argument("--font"); a.add_argument("--big", type=int, default=0); a.add_argument("--many", type=int, default=0); a = a.parse_args()
    if a.many:
        d = Path(a.folder) / "Many Stones"; d.mkdir(parents=True)
        for i in range(a.many): Image.new("RGB", (16, 16), (i >> 8, i & 255, 90)).save(d / f"stone{chr(97 + i % 26)}{chr(97 + i // 26 % 26)}{chr(97 + i // 676)}.png")
        raise SystemExit
    make(Path(a.folder), a.font, a.big)
