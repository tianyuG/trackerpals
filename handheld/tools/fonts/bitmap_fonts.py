"""Turns pictures of old demo fonts into fonts for the visualizer's scrollers.

    python handheld/tools/fonts/bitmap_fonts.py OUT SHEET.png...
    python handheld/tools/fonts/bitmap_fonts.py OUT new.png --cell 16x16 --chars ' !"#'

Needs Pillow. The pictures this knows are in SHEETS. For others, give the size
of a cell and the characters, row by row; ~ is a cell to leave out. Each font
becomes two files, which go next to the effects or into data/shaders/:

    name.bmp  24 bits, the characters side by side. (255, 0, 255) is see-through.
              The top row isn't part of them: it is white where one starts.
    name.txt  the characters in the same order, UTF-8
"""

import argparse
import re
import sys
from pathlib import Path

from PIL import Image

KEY = (255, 0, 255)
ASCII = "".join(map(chr, range(32, 128)))

# Parts of file names: (cell width, cell height, characters); "start" is for
# sheets whose characters have no fixed width: where each one begins, about.
SHEETS = {
    "bb_font": (32, 26, "ABCDEFGHIJKLMNOPQRSTUVWXYZ!~~;0123456789\"(),-.'?:"),
    "dns_xenon2": (16, 16, " !\"~~~~'()~~,-.~0123456789:;~~~~~" + ASCII[33:59]),
    "xmfc": (32, 32, " !\"~~~~'()~~,-.~0123456789~~~~~?~" + ASCII[33:59]),
    "afterburner": (8, 8, " ~\"#~~~'()~+,-.~0123456789~~~=~?~" + ASCII[33:59]),
    "fasttracker2": (12, 12, ASCII[:95]),
    "kromagrad": (16, 16, " !\"\u00a9\u2665%\u2190'()\u2605+" + ASCII[12:59]),
    "nuskool_krome": (64, 64, " !\"#~~~'~~~+,~.~0123456789:;~~~?~" + ASCII[33:60] + "~]"),
    "ohlemfnt": (32, 33, " !\"~~~~'()~~,-.~0123456789:;~=~?~" + ASCII[33:59]),
    "steel_v8": (32, 26, "ABCDEFGHIJKLMNOPQRSTUVWXYZ123456789.,:!'?()"),
    "ocean": {"!": 48, "~": 66, "'": 195, "(": 212, ")": 235, ",": 263, "-": 281, ".": 301, "0": 324, "1": 373, "2": 397,
              "3": 435, "4": 475, "5": 516, "6": 557, "7": 604, "8": 648, "9": 684, ":": 725, "?": 745, "A": 778, "B": 819,
              "C": 863, "D": 905, "E": 947, "F": 990, "G": 1032, "H": 1072, "I": 1126, "J": 1138, "K": 1176, "L": 1227,
              "M": 1247, "N": 1286, "O": 1327, "P": 1368, "Q": 1409, "R": 1452, "S": 1495, "T": 1539, "U": 1579, "V": 1623,
              "W": 1661, "X": 1705, "Y": 1750, "Z": 1794},
    "xenon2": ".0123456789:\u2190\u2192" + ASCII[33:59],  # apart from each other, under a row of marks
}


def solid(im, x, y):
    r, g, b, a = im.getpixel((x, y))
    return a >= 128 and (im.info["alpha"] or r + g + b > 0)


def trim(im, x0, y0, x1, y1):
    """The columns with ink, over the whole height; None when empty."""
    cols = [x for x in range(x0, min(x1, im.width)) if any(solid(im, x, y) for y in range(y0, min(y1, im.height)))]
    return (cols[0], y0, cols[-1] + 1, min(y1, im.height)) if cols else None


def cells(im, layout):
    if isinstance(layout, tuple):
        w, h, chars = layout
        across = im.width // w
        for i, ch in enumerate(chars):
            x, y = i % across * w, i // across * h
            if ch not in "~ ":
                yield ch, trim(im, x, y, x + w, y + h)
    elif isinstance(layout, dict):
        # Glows overlap a little: cut where it is darkest.
        def light(x):
            return sum(sum(im.getpixel((x, y))[:3]) for y in range(im.height))
        cuts = [min(range(max(0, x - 5), min(im.width, x + 6)), key=light) for x in layout.values()] + [im.width]
        for i, ch in enumerate(layout):
            if ch != "~":
                yield ch, trim(im, cuts[i], 0, cuts[i + 1], im.height)
    else:
        x, found = 0, []
        while x < im.width:
            end = x
            while end < im.width and any(solid(im, end, y) for y in range(1, im.height)):
                end += 1
            if end > x:
                found.append((x, 1, end, im.height))
            x = end + 1
        assert len(found) == len(layout), f"{len(found)} characters found, {len(layout)} expected"
        yield from zip(layout, found)


def convert(path: Path, layout, out: Path) -> None:
    source = Image.open(path)
    im = source.convert("RGBA")
    im.info["alpha"] = im.getextrema()[3][0] < 255  # else black is the background
    glyphs = [(ch, box) for ch, box in cells(im, layout) if box]
    # The rows that any character uses.
    rows = [y - b[1] for _, b in glyphs for y in range(b[1], b[3]) if any(solid(im, x, y) for x in range(b[0], b[2]))]
    top, bottom = min(rows), max(rows) + 1
    strip = Image.new("RGB", (sum(b[2] - b[0] for _, b in glyphs), bottom - top + 1), KEY)
    at = 0
    for _, (x0, y0, x1, y1) in glyphs:
        strip.putpixel((at, 0), (255, 255, 255))
        for y in range(y0 + top, min(y1, y0 + bottom)):
            for x in range(x0, x1):
                if solid(im, x, y):
                    strip.putpixel((at + x - x0, y - y0 - top + 1), im.getpixel((x, y))[:3])
        at += x1 - x0
    name = re.sub(r"[^a-z0-9]+", "-", path.stem.lower()).strip("-")
    strip.save(out / f"{name}.bmp")
    (out / f"{name}.txt").write_text("".join(ch for ch, _ in glyphs), encoding="utf-8")
    print(f"{name}: {len(glyphs)} characters, {bottom - top} pixels high")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", type=Path)
    ap.add_argument("sheets", type=Path, nargs="+")
    ap.add_argument("--cell", help="such as 16x16")
    ap.add_argument("--chars")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for path in args.sheets:
        if args.cell and args.chars:
            w, h = map(int, args.cell.split("x"))
            layout = (w, h, args.chars)
        else:
            name = re.sub(r"[ _-]+", "_", path.stem.lower())
            layout = next((v for k, v in SHEETS.items() if k in name), None)
            if layout is None:
                sys.exit(f"{path}: unknown picture, give --cell and --chars")
        convert(path, layout, args.out)


if __name__ == "__main__":
    main()
