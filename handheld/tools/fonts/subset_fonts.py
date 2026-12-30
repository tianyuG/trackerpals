#!/usr/bin/env python3
"""Unpack .ttc collections to .ttf, then subset them.
Usage: python3 subset_fonts.py OUTDIR FONT.ttc [FONT.ttc ...] [--family NAME]
Keeps only the upright and italic styles of one family (default: Iosevka)."""
import argparse
from pathlib import Path
from fontTools.ttLib import TTCollection, TTFont
from fontTools import subset

CODEPAGES = """cp437 cp737 cp775 cp850 cp852 cp855 cp857 cp858 cp860 cp861
cp862 cp863 cp865 cp866 cp869 cp1250 cp1251 cp1252 cp1253 cp1254 cp1257 cp1258
koi8_r koi8_u mac_roman iso8859_15""".split()
RANGES = [
    (0x0020, 0x007E), (0x00A0, 0x024F),  # Latin, Latin-1, Extended-A/B
    (0x02B0, 0x036F),                    # modifiers, combining accents
    (0x0370, 0x03FF), (0x0400, 0x052F),  # Greek, Cyrillic
    (0x1E00, 0x1EFF),                    # Latin Extended Additional
    (0x2000, 0x206F), (0x2070, 0x209F),  # punctuation, super/subscripts
    (0x20A0, 0x20BF), (0x2100, 0x218F),  # currency, letterlike, fractions
    (0x2190, 0x21FF), (0x2200, 0x22FF),  # arrows, maths
    (0x2300, 0x23FF),                    # technical, media symbols
    (0x2400, 0x243F),                    # control pictures: the space key's sign
    (0x2460, 0x24FF),                    # circled letters and digits: buttons to press
    (0x2500, 0x25FF),                    # box drawing, blocks, shapes
    (0x2600, 0x266F),                    # stars, card suits, music notes
    (0x1F150, 0x1F169),                  # negative circled letters: buttons to hold
    (0xFFFD, 0xFFFD),                    # replacement character
]

def wanted():
    chars = {c for a, b in RANGES for c in range(a, b + 1)}
    for cp in CODEPAGES:
        chars |= {ord(c) for c in bytes(range(256)).decode(cp, "ignore") if ord(c) >= 32}
    return chars

def shrink(font, name, out):
    before = len(font.getBestCmap())
    opts = subset.Options()
    opts.layout_features = ["ccmp", "locl", "mark", "mkmk"]  # no ligatures
    opts.hinting = False
    opts.name_IDs = ["*"]        # keeps the copyright and licence text
    opts.notdef_outline = True
    s = subset.Subsetter(opts)
    s.populate(unicodes=wanted())
    s.subset(font)
    path = out / "subset" / f"{name}-subset.ttf"
    font.save(path)
    print(f"{path.name}: {before} -> {len(font.getBestCmap())} characters, {path.stat().st_size // 1024} KB")

ap = argparse.ArgumentParser()
ap.add_argument("outdir", type=Path)
ap.add_argument("fonts", nargs="+", type=Path)
ap.add_argument("--family", default="Iosevka", help="exact family name, e.g. 'Iosevka Term'")
a = ap.parse_args()
done = 0
for d in ("full", "subset"):
    (a.outdir / d).mkdir(parents=True, exist_ok=True)
for src in a.fonts:
    faces = TTCollection(src).fonts if src.suffix.lower() == ".ttc" else [TTFont(src)]
    for i, f in enumerate(faces):
        name = f["name"].getDebugName(6) or f"{src.stem}-{i}"
        family = f["name"].getDebugName(16) or f["name"].getDebugName(1) or ""
        style = f["name"].getDebugName(17) or f["name"].getDebugName(2) or ""
        if family.lower() != a.family.lower():
            continue
        if any(w in style.lower() for w in ("oblique", "extended")):
            continue
        full = a.outdir / "full" / f"{name}.ttf"
        f.save(full)
        shrink(TTFont(full), name, a.outdir)
        done += 1
if not done:
    raise SystemExit(f"No upright or italic styles of '{a.family}' found in those files.")
