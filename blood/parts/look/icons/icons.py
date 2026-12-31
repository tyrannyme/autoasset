#!/usr/bin/env python3
"""Turn drawings into an icon font: icons.py DRAWINGS.json OUT.ttf OUT.blood NAMESPACE FACE

Needs fonttools and shapely. A drawing sits on 20 x 20, y down:
  s  line, 1.4 wide unless w says otherwise, square ends, round corners. dash: "on off"
  f  solid
  x  a second line, 1.6 wide
  d  solid at 45%, as a glyph of its own, drawn under the other
A mark sits on 48 x 48: the sheet, then the fold, each a glyph of its own.

Larger drawings say their own size and line once: "grid" and "line", as in instruments.json.

A tool's own icons are face 20: icons.py mine.json mine.ttf icon.blood mytool.icon 20
"""
import json, sys
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.recordingPen import RecordingPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path
from shapely import unary_union
from shapely.geometry import LineString, LinearRing, Polygon
from shapely.geometry.polygon import orient
from shapely.ops import substring

EM = 1000
STEPS = 24

def lines(path):
    """The path as lists of points, and whether each is closed."""
    pen, out, cur = RecordingPen(), [], []
    parse_path(path, pen)
    for op, a in pen.value:
        if op == "moveTo": cur = [a[0]]
        elif op == "lineTo": cur.append(a[0])
        elif op == "curveTo":
            p0, (p1, p2, p3) = cur[-1], a
            for i in range(1, STEPS + 1):
                t = i / STEPS; u = 1 - t
                cur.append(tuple(u**3*p0[k] + 3*u*u*t*p1[k] + 3*u*t*t*p2[k] + t**3*p3[k] for k in (0, 1)))
        elif op in ("closePath", "endPath"):
            shut = op == "closePath"
            if shut and len(cur) > 1 and cur[0] == cur[-1]: cur.pop()
            out.append((cur, shut)); cur = []
    return out

def stroke(path, width, dash=None):
    out = []
    for pts, shut in lines(path):
        ring = pts + pts[:1] if shut else pts
        if dash:
            on, off = map(float, dash.split()); line = LineString(ring); at = 0.0
            while at < line.length:
                out.append(substring(line, at, min(at + on, line.length)).buffer(width / 2, quad_segs=12, cap_style="flat", join_style="round")); at += on + off
        elif shut: out.append(LinearRing(pts).buffer(width / 2, quad_segs=12, join_style="round"))
        else: out.append(LineString(pts).buffer(width / 2, quad_segs=12, cap_style="flat", join_style="round"))
    return unary_union(out)

def solid(path):
    """Even-odd, like the drawings."""
    out = Polygon()
    for pts, _ in lines(path): out = out.symmetric_difference(Polygon(pts))
    return out

def glyph(shape, grid):
    pen, k = TTGlyphPen(None), EM / grid
    for poly in getattr(shape, "geoms", [shape]):
        if poly.is_empty or poly.geom_type != "Polygon": continue
        poly = orient(poly, 1)  # y turns over below, so outer rings end up clockwise
        for ring in [poly.exterior, *poly.interiors]:
            pts = []
            for x, y in list(ring.coords)[:-1]:
                p = (round(x * k), round(EM - y * k))
                if not pts or pts[-1] != p: pts.append(p)
            if len(pts) < 3: continue
            pen.moveTo(pts[0]); [pen.lineTo(p) for p in pts[1:]]; pen.closePath()
    return pen.glyph()

def main(src, ttf, blood, namespace, face):
    data, glyphs, consts, code = json.load(open(src)), {".notdef": TTGlyphPen(None).glyph()}, [], 0xE000
    cmap = {}
    def add(name, shape, grid):
        nonlocal code
        glyphs[name] = glyph(shape, grid); cmap[code] = name; code += 1
        return f"0x{code - 1:x}"
    grid, line = data.get("grid", 20), data.get("line", 1.4)
    for n, p in data.get("icons", {}).items():
        parts = [solid(p["f"])] if "f" in p else []
        if "s" in p: parts.append(stroke(p["s"], p.get("w", line), p.get("dash")))
        if "x" in p: parts.append(stroke(p["x"], 1.6))
        ink = add(n, unary_union(parts), grid)
        under = add(n + ".under", solid(p["d"]), grid) if "d" in p else "0"
        consts.append((n, ink, under))
    marks = [(n, add(n + ".sheet", solid(p), 48), add(n + ".fold", solid("M48 31.5L31.5 48V31.5Z"), 48)) for n, p in data.get("marks", {}).items()]
    fb = FontBuilder(EM, isTTF=True)
    fb.setupGlyphOrder(list(glyphs)); fb.setupCharacterMap(cmap); fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics({n: (EM, getattr(g, "xMin", 0) if g.numberOfContours else 0) for n, g in glyphs.items()})
    fb.setupHorizontalHeader(ascent=EM, descent=0); fb.setupOS2(sTypoAscender=EM, sTypoDescender=0, sTypoLineGap=0, usWinAscent=EM, usWinDescent=0)
    fb.setupNameTable({"familyName": namespace + " icons", "styleName": "Regular"}); fb.setupPost()
    fb.font["head"].created = fb.font["head"].modified = 0; fb.font.recalcTimestamp = False
    fb.save(ttf)
    up = lambda n: n.upper().replace("-", "_").replace(".", "_")
    with open(blood, "w") as f:
        f.write(f"/// Made by icons.py from {src.split('/')[-1]}. Change the drawing, then run it again.\nnamespace {namespace}\n")
        kind = "" if namespace == "auto.look.icon" else "auto.look.icon."
        if not kind: f.write("pub const NONE: Icon = Icon { face: 0, ink: 0, under: 0 }\n")
        else:   # a tool's own: the font goes into the program as numbers, for `w.icons(FONT)`
            raw = open(ttf, "rb").read()
            f.write(f"pub const FONT: [u8; {len(raw)}] = [{','.join(str(b) if i else f'{b}u8' for i, b in enumerate(raw))}]\n")
        for n, ink, under in consts: f.write(f"pub const {up(n)}: {kind}Icon = {kind}Icon {{ face: {face}, ink: {ink}, under: {under} }}\n")
        for n, sheet, fold in marks: f.write(f"pub const MARK_{up(n)}: {kind}Mark = {kind}Mark {{ face: {face}, sheet: {sheet}, fold: {fold} }}\n")

main(*sys.argv[1:])
