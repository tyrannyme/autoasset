#!/usr/bin/env python3
"""Turn the words of the view cube into outlines: letters.py FONT.ttf OUT.blood

Needs fonttools and hb-shape. The cube turns its words, which the window's own text can't do.
One em is 1000. A word is centred on 0, its line on 0, y down. Outlines follow each other, each
as a count and its points.
"""
import json, subprocess, sys
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont

WORDS = ["Front", "Side", "Top", "Back", "Left", "Bottom", "X", "Y", "Z"]
STEPS = 4

def outlines(font, name):
    pen, out, cur = DecomposingRecordingPen(font.getGlyphSet()), [], []
    font.getGlyphSet()[name].draw(pen)
    for op, a in pen.value:
        if op == "moveTo": cur = [a[0]]
        elif op == "lineTo": cur.append(a[0])
        elif op == "qCurveTo":
            pts = list(a)
            if pts[-1] is None: raise SystemExit("a glyph without a corner: " + name)
            off, end, at = pts[:-1], pts[-1], cur[-1]
            for i, c in enumerate(off):
                to = end if i + 1 == len(off) else tuple((c[k] + off[i + 1][k]) / 2 for k in (0, 1))
                for s in range(1, STEPS + 1):
                    t = s / STEPS; u = 1 - t
                    cur.append(tuple(u*u*at[k] + 2*u*t*c[k] + t*t*to[k] for k in (0, 1)))
                at = to
        elif op == "closePath": out.append(cur)
    return out

def main(path, to):
    font = TTFont(path); em = font["head"].unitsPerEm; h = font["hhea"]
    middle = (h.ascent + h.descent) / 2
    rows = []
    for w in WORDS:
        shaped = json.loads(subprocess.run(["hb-shape", "--output-format=json", "--no-glyph-names", path, w], capture_output=True, text=True, check=True).stdout)
        wide = sum(g["ax"] for g in shaped); x = -wide / 2; nums = []
        for g in shaped:
            for l in outlines(font, font.getGlyphName(g["g"])):
                nums.append(len(l))
                for px, py in l: nums += [round((px + x + g["dx"]) * 1000 / em), round((middle - py) * 1000 / em)]
            x += g["ax"]
        rows.append(nums)
    starts, flat = [0], []
    for r in rows: flat += r; starts.append(len(flat))
    text = ",\n    ".join(",".join(map(str, flat[i:i + 40])) for i in range(0, len(flat), 40))
    open(to, "w").write(f"""// Made by letters/letters.py from the family's font. Don't edit.
namespace auto.space
const LETTERS_FROM: [u64; {len(starts)}] = [{",".join(f"{n}u64" if i == 0 else str(n) for i, n in enumerate(starts))}]
const LETTERS: [i32; {len(flat)}] = [
    {text}
]
""")

main(*sys.argv[1:])
