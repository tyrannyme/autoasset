"""Make text-500, text-600, text-700 and text-large.ttf out of Instrument Sans.

    python pkg/look/fonts/fonts.py FOLDER_WITH_THE_SOURCES

The sources are fonts/ttf/InstrumentSans-{Medium,SemiBold,Bold}.ttf and
fonts/variable/InstrumentSans[wdth,wght].ttf of
github.com/Instrument/instrument-sans at commit 7fa22308a3d0c94ee2b3cd537a1196b65db34a3e.
Three things change: only the letters of Latin alphabets and a few signs stay, and every digit is
the font's own equally wide one, so numbers don't jump. Windows can't ask a font for those. And
the key Enter gets its sign, the font's left arrow with a stem.

text-large is for one large sentence on a page. Large letters look too far apart, and a window can't
set them closer, so the font does: by 33 thousandths of its size. Its digits keep their own widths.
"""
import hashlib, os, sys
from fontTools import subset
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

def enter(font):
    glyf, cmap = font["glyf"], font.getBestCmap(); left = cmap[0x2190]; g = glyf[left]
    ys = sorted(y for _, y in g.getCoordinates(glyf)[0]); xs = [x for x, _ in g.getCoordinates(glyf)[0]]; right = max(xs)
    end = sorted(y for x, y in g.getCoordinates(glyf)[0] if x == right); low, high = end[0], end[-1]; wide = high - low
    pen = TTGlyphPen(font.getGlyphSet()); font.getGlyphSet()[left].draw(pen)
    pen.moveTo((right - wide, low)); pen.lineTo((right - wide, low + 330)); pen.lineTo((right, low + 330)); pen.lineTo((right, low)); pen.closePath()
    name = "enter"; font.setGlyphOrder(font.getGlyphOrder() + [name]); glyf[name] = pen.glyph(); font["hmtx"][name] = font["hmtx"][left]
    for t in font["cmap"].tables:
        if t.isUnicode(): t.cmap[0x21B5] = name

FROM = {"500": ("Medium", "56ba599d12b7cf2fff4eebf46d29253231b6f49bc5b6ce7733dfbf3d7940bfae"),
        "600": ("SemiBold", "7151cf505f897e17b4e9b956293b5a60046ec39da3923a8feba29ce86fd14e12"),
        "700": ("Bold", "735badeb8b2046cee6f5e1226412ab6c29db04accbca413af03d70e991dce10d")}
KEEP = [*range(0x20, 0x7f), *range(0xa0, 0x180), *map(ord, "–—‘’‚“”„•…‰‹›€™←↑→↓−")]
for weight, (name, sha) in FROM.items():
    path = os.path.join(sys.argv[1], f"InstrumentSans-{name}.ttf")
    assert hashlib.sha256(open(path, "rb").read()).hexdigest() == sha, path
    font = TTFont(path)
    gsub = font["GSUB"].table
    wide = {}
    for f in gsub.FeatureList.FeatureRecord:
        if f.FeatureTag == "tnum":
            for i in f.Feature.LookupListIndex:
                for t in gsub.LookupList.Lookup[i].SubTable: wide.update(getattr(t, "ExtSubTable", t).mapping)
    for t in font["cmap"].tables:
        if t.isUnicode(): t.cmap = {c: wide.get(g, g) for c, g in t.cmap.items()}
    o = subset.Options(layout_features=["kern", "liga", "locl", "mark", "ccmp"], hinting=False, name_IDs=["*"])
    s = subset.Subsetter(o); s.populate(unicodes=KEEP); s.subset(font)
    enter(font)
    font.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), f"text-{weight}.ttf"))

CLOSER = 33
path = os.path.join(sys.argv[1], "InstrumentSans[wdth,wght].ttf")
assert hashlib.sha256(open(path, "rb").read()).hexdigest() == "b24f1812584816958afcf22e22d08e44318c5e51651e25d2438efdde389b33b1", path
font = instancer.instantiateVariableFont(TTFont(path), {"wdth": 100, "wght": 575}, inplace=True)
# without liga: a joined fi would stand closer than the letters round it
o = subset.Options(layout_features=["kern", "locl", "mark", "ccmp"], hinting=False, name_IDs=["*"])
s = subset.Subsetter(o); s.populate(unicodes=KEEP); s.subset(font)
for g, (wide, left) in list(font["hmtx"].metrics.items()):
    if wide: font["hmtx"][g] = (wide - CLOSER, left)
for n in font["name"].names:
    if n.nameID in (1, 4, 16): n.string = "Instrument Sans Large"
    if n.nameID == 6: n.string = "InstrumentSans-Large"
font["head"].modified = font["head"].created; font.recalcTimestamp = False
font.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "text-large.ttf"))
