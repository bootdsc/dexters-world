#!/usr/bin/env python3
"""Generate src/font5x7.h and src/font5x14.h from the glyph art below.

The renderer writes into a raw pre-swapped RGB565 framebuffer, so it cannot use
M5GFX's text drawing without paying a byte-swap on every frame. It carries its
own 5x7 font instead. Keeping the glyphs as ASCII art here (rather than as hand-
written hex) is the whole point of this script: the art is reviewable, and the
packing is done once by a machine that does not make bit-order mistakes.

    ./tools/make-font.py            # rewrite src/font5x7.h and src/font5x14.h
    ./tools/make-font.py --png DIR  # also write a preview of the 5x14
    ./tools/make-font.py --show     # unpack the result and print it back

Encoding: 5 bytes per glyph, one per column, bit N = row N counting from the top.
"""

import argparse
import sys
from pathlib import Path

GLYPHS = {
# Arrows live below space, in the C0 range the ASCII table leaves free. The
# Cardputer prints arrows on its ; . , / keys, so the on-screen hints have to
# be able to draw them or they cannot name the controls the player is looking at.
"\x18": "..#.. .###. #.#.# ..#.. ..#.. ..#.. ..#..",   # up
"\x19": "..#.. ..#.. ..#.. ..#.. #.#.# .###. ..#..",   # down
"\x1a": "..... ..#.. ...#. ##### ...#. ..#.. .....",   # right
"\x1b": "..... ..#.. .#... ##### .#... ..#.. .....",   # left
"0": ".###. #...# #..## #.#.# ##..# #...# .###.",
"1": "..#.. .##.. ..#.. ..#.. ..#.. ..#.. .###.",
"2": ".###. #...# ....# ...#. ..#.. .#... #####",
"3": "##### ...#. ..#.. ...#. ....# #...# .###.",
"4": "...#. ..##. .#.#. #..#. ##### ...#. ...#.",
"5": "##### #.... ####. ....# ....# #...# .###.",
"6": "..##. .#... #.... ####. #...# #...# .###.",
"7": "##### ....# ...#. ..#.. .#... .#... .#...",
"8": ".###. #...# #...# .###. #...# #...# .###.",
"9": ".###. #...# #...# .#### ....# ...#. .##..",
"A": ".###. #...# #...# ##### #...# #...# #...#",
"B": "####. #...# #...# ####. #...# #...# ####.",
"C": ".###. #...# #.... #.... #.... #...# .###.",
"D": "###.. #..#. #...# #...# #...# #..#. ###..",
"E": "##### #.... #.... ####. #.... #.... #####",
"F": "##### #.... #.... ####. #.... #.... #....",
"G": ".###. #...# #.... #.### #...# #...# .###.",
"H": "#...# #...# #...# ##### #...# #...# #...#",
"I": ".###. ..#.. ..#.. ..#.. ..#.. ..#.. .###.",
"J": "..### ...#. ...#. ...#. ...#. #..#. .##..",
"K": "#...# #..#. #.#.. ##... #.#.. #..#. #...#",
"L": "#.... #.... #.... #.... #.... #.... #####",
"M": "#...# ##.## #.#.# #.#.# #...# #...# #...#",
"N": "#...# ##..# #.#.# #..## #...# #...# #...#",
"O": ".###. #...# #...# #...# #...# #...# .###.",
"P": "####. #...# #...# ####. #.... #.... #....",
"Q": ".###. #...# #...# #...# #.#.# #..#. .##.#",
"R": "####. #...# #...# ####. #.#.. #..#. #...#",
"S": ".###. #...# #.... .###. ....# #...# .###.",
"T": "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
"U": "#...# #...# #...# #...# #...# #...# .###.",
"V": "#...# #...# #...# #...# #...# .#.#. ..#..",
"W": "#...# #...# #...# #.#.# #.#.# ##.## #...#",
"X": "#...# #...# .#.#. ..#.. .#.#. #...# #...#",
"Y": "#...# #...# .#.#. ..#.. ..#.. ..#.. ..#..",
"Z": "##### ....# ...#. ..#.. .#... #.... #####",
" ": "..... ..... ..... ..... ..... ..... .....",
".": "..... ..... ..... ..... ..... .##.. .##..",
":": "..... .##.. .##.. ..... .##.. .##.. .....",
"+": "..... ..#.. ..#.. ##### ..#.. ..#.. .....",
"-": "..... ..... ..... ##### ..... ..... .....",
"/": "....# ....# ...#. ..#.. .#... #.... #....",
"!": "..#.. ..#.. ..#.. ..#.. ..#.. ..... ..#..",
"%": "#...# #...# ...#. ..#.. .#... #...# #...#",
"'": "..##. ..##. ..#.. .#... ..... ..... .....",
",": "..... ..... ..... ..... .##.. ..#.. .#...",
"?": ".###. #...# ....# ...#. ..#.. ..... ..#..",
"(": "...#. ..#.. .#... .#... .#... ..#.. ...#.",
")": ".#... ..#.. ...#. ...#. ...#. ..#.. .#...",
}

FIRST, LAST = 0x18, 0x5A          # arrows .. 'Z', one contiguous run
W, H = 5, 7


def pack(art):
    rows = art.split()
    if len(rows) != H or any(len(r) != W for r in rows):
        raise ValueError(f"glyph must be {W}x{H}, got {[len(r) for r in rows]}")
    cols = []
    for x in range(W):
        bits = 0
        for y in range(H):
            if rows[y][x] == "#":
                bits |= 1 << y
        cols.append(bits)
    return cols


def unpack(cols):
    return [
        "".join("#" if cols[x] & (1 << y) else "." for x in range(W))
        for y in range(H)
    ]


# ---- the 5x14 font ----------------------------------------------------------------
#
# Five columns by fourteen rows. On the board each column is one stored pixel,
# two panel pixels wide, and each row one panel row: a glyph is 10 x 14 on the
# glass, and the doubled rows are what buy the curves and diagonals the 5x7 has
# to fake. Row 0 is clear (room above capitals), capitals and ascenders stand on
# rows 1..10 with the baseline at row 10, the x-height is rows 4..10, and
# descenders take rows 11..13.
#
# Art is written from row 1 down, rows separated by spaces; rows not written
# are clear. Letters and marks are stored LEFT-aligned and carry their own
# advance (ink width plus a one-column gap), so text sets proportionally; the
# digits keep one width so numbers line up in the HUD.

GLYPHS14 = {
"\x18": "..#.. ..#.. .###. .###. #.#.# ..#.. ..#.. ..#.. ..#.. ..#..",
"\x19": "..#.. ..#.. ..#.. ..#.. ..#.. #.#.# .###. .###. ..#.. ..#..",
"\x1a": "..... ..... ...#. ...#. ....# ##### ....# ...#. ...#. .....",
"\x1b": "..... ..... .#... .#... #.... ##### #.... .#... .#... .....",
" ": "",
"!": "# # # # # # # . # #",
'"': "#.# #.# #.#",
"#": "..... .#.#. .#.#. ##### .#.#. .#.#. ##### .#.#. .#.#. .....",
"$": "..#.. .###. #.#.# #.#.. .###. ..#.# ..#.# #.#.# .###. ..#..",
"%": "##..# ##..# ...#. ...#. ..#.. ..#.. .#... .#... #..## #..##",
"&": ".##.. #..#. #..#. .##.. .#... #.#.# #..#. #..#. #..#. .##.#",
"'": "# # #",
"(": "..# .#. .#. #.. #.. #.. #.. .#. .#. ..#",
")": "#.. .#. .#. ..# ..# ..# ..# .#. .#. #..",
"*": "..... ..... ..#.. #.#.# .###. ..#.. .###. #.#.# ..#.. .....",
"+": "..... ..... ..#.. ..#.. ..#.. ##### ..#.. ..#.. ..#.. .....",
",": ".. .. .. .. .. .. .. .. .# .# #.",
"-": ".... .... .... .... .... #### .... .... .... ....",
".": ". . . . . . . . # #",
"/": "....# ....# ...#. ...#. ..#.. ..#.. .#... .#... #.... #....",
"0": ".###. #...# #..## #..## #.#.# #.#.# ##..# ##..# #...# .###.",
"1": "..#.. .##.. #.#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#.. #####",
"2": ".###. #...# ....# ....# ...#. ..#.. .#... #.... #.... #####",
"3": ".###. #...# ....# ....# ..##. ....# ....# ....# #...# .###.",
"4": "...#. ..##. ..##. .#.#. .#.#. #..#. ##### ...#. ...#. ...#.",
"5": "##### #.... #.... ####. ....# ....# ....# ....# #...# .###.",
"6": "..##. .#... #.... #.... ####. #...# #...# #...# #...# .###.",
"7": "##### ....# ....# ...#. ...#. ..#.. ..#.. ..#.. ..#.. ..#..",
"8": ".###. #...# #...# #...# .###. #...# #...# #...# #...# .###.",
"9": ".###. #...# #...# #...# #...# .#### ....# ....# ...#. .##..",
":": ". . . # # . . . # #",
";": ".. .. .. .# .# .. .. .. .# .# #.",
"<": ".... ...# ..#. .#.. #... #... .#.. ..#. ...# ....",
"=": ".... .... .... .... #### .... #### .... .... ....",
">": ".... #... .#.. ..#. ...# ...# ..#. .#.. #... ....",
"?": ".###. #...# ....# ....# ...#. ..#.. ..#.. ..... ..#.. ..#..",
"@": ".###. #...# #...# #.### #.#.# #.#.# #.### #.... #...# .###.",
"A": "..#.. ..#.. .#.#. .#.#. #...# #...# ##### #...# #...# #...#",
"B": "####. #...# #...# #...# ####. #...# #...# #...# #...# ####.",
"C": ".###. #...# #.... #.... #.... #.... #.... #.... #...# .###.",
"D": "###.. #..#. #...# #...# #...# #...# #...# #...# #..#. ###..",
"E": "##### #.... #.... #.... ####. #.... #.... #.... #.... #####",
"F": "##### #.... #.... #.... ####. #.... #.... #.... #.... #....",
"G": ".###. #...# #.... #.... #.... #.### #...# #...# #...# .####",
"H": "#...# #...# #...# #...# ##### #...# #...# #...# #...# #...#",
"I": "### .#. .#. .#. .#. .#. .#. .#. .#. ###",
"J": "..### ...#. ...#. ...#. ...#. ...#. ...#. #..#. #..#. .##..",
"K": "#...# #..#. #..#. #.#.. ##... #.#.. #..#. #..#. #...# #...#",
"L": "#.... #.... #.... #.... #.... #.... #.... #.... #.... #####",
"M": "#...# ##.## ##.## #.#.# #.#.# #...# #...# #...# #...# #...#",
"N": "#...# ##..# ##..# #.#.# #.#.# #.#.# #..## #..## #...# #...#",
"O": ".###. #...# #...# #...# #...# #...# #...# #...# #...# .###.",
"P": "####. #...# #...# #...# ####. #.... #.... #.... #.... #....",
"Q": ".###. #...# #...# #...# #...# #...# #...# #.#.# #..#. .##.# ....#",
"R": "####. #...# #...# #...# ####. #.#.. #..#. #..#. #...# #...#",
"S": ".###. #...# #.... #.... .###. ....# ....# ....# #...# .###.",
"T": "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
"U": "#...# #...# #...# #...# #...# #...# #...# #...# #...# .###.",
"V": "#...# #...# #...# #...# .#.#. .#.#. .#.#. .#.#. ..#.. ..#..",
"W": "#...# #...# #...# #...# #.#.# #.#.# #.#.# ##.## ##.## #...#",
"X": "#...# #...# .#.#. .#.#. ..#.. ..#.. .#.#. .#.#. #...# #...#",
"Y": "#...# #...# .#.#. .#.#. ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
"Z": "##### ....# ...#. ...#. ..#.. ..#.. .#... .#... #.... #####",
"[": "### #.. #.. #.. #.. #.. #.. #.. #.. ###",
"\\": "#.... #.... .#... .#... ..#.. ..#.. ...#. ...#. ....# ....#",
"]": "### ..# ..# ..# ..# ..# ..# ..# ..# ###",
"^": "..#.. .#.#. #...#",
"_": "..... ..... ..... ..... ..... ..... ..... ..... ..... ..... #####",
"`": "#. .#",
"a": "..... ..... ..... .###. ....# ....# .#### #...# #...# .####",
"b": "#.... #.... #.... ####. #...# #...# #...# #...# #...# ####.",
"c": "..... ..... ..... .###. #...# #.... #.... #.... #...# .###.",
"d": "....# ....# ....# .#### #...# #...# #...# #...# #...# .####",
"e": "..... ..... ..... .###. #...# #...# ##### #.... #...# .###.",
"f": "..## .#.. .#.. #### .#.. .#.. .#.. .#.. .#.. .#..",
"g": "..... ..... ..... .#### #...# #...# #...# #...# #...# .#### ....# ....# .###.",
"h": "#.... #.... #.... ####. #...# #...# #...# #...# #...# #...#",
"i": "... .#. ... ##. .#. .#. .#. .#. .#. ###",
"j": "... ..# ... .## ..# ..# ..# ..# ..# ..# ..# #.# .#.",
"k": "#.... #.... #.... #...# #..#. #.#.. ##... #.#.. #..#. #...#",
"l": "##. .#. .#. .#. .#. .#. .#. .#. .#. ###",
"m": "..... ..... ..... ##.#. #.#.# #.#.# #.#.# #.#.# #.#.# #.#.#",
"n": "..... ..... ..... ####. #...# #...# #...# #...# #...# #...#",
"o": "..... ..... ..... .###. #...# #...# #...# #...# #...# .###.",
"p": "..... ..... ..... ####. #...# #...# #...# #...# #...# ####. #.... #.... #....",
"q": "..... ..... ..... .#### #...# #...# #...# #...# #...# .#### ....# ....# ....#",
"r": "..... ..... ..... #.##. ##..# #.... #.... #.... #.... #....",
"s": "..... ..... ..... .###. #...# #.... .###. ....# #...# .###.",
"t": ".#.. .#.. .#.. #### .#.. .#.. .#.. .#.. .#.. ..##",
"u": "..... ..... ..... #...# #...# #...# #...# #...# #...# .####",
"v": "..... ..... ..... #...# #...# #...# .#.#. .#.#. ..#.. ..#..",
"w": "..... ..... ..... #...# #...# #.#.# #.#.# #.#.# #.#.# .#.#.",
"x": "..... ..... ..... #...# .#.#. .#.#. ..#.. .#.#. .#.#. #...#",
"y": "..... ..... ..... #...# #...# #...# #...# #...# #...# .#### ....# ....# .###.",
"z": "..... ..... ..... ##### ....# ...#. ..#.. .#... #.... #####",
"{": "..## .#.. .#.. .#.. #... .#.. .#.. .#.. .#.. ..##",
"|": "# # # # # # # # # # # #",
"}": "##.. ..#. ..#. ..#. ...# ..#. ..#. ..#. ..#. ##..",
"~": "..... ..... ..... ..... .##.# #.##.",
}

FIRST14, LAST14 = 0x18, 0x7E
W14, H14 = 5, 14
SPACE_ADV = 4


def grid14(ch):
    """The glyph as 14 rows of 5, left-aligned unless it is a digit."""
    art = GLYPHS14.get(ch)
    if art is None:
        return None
    rows = art.split()
    if len(rows) > H14 - 1:
        raise ValueError(f"{ch!r}: {len(rows)} rows, at most {H14 - 1}")
    w = max((len(r) for r in rows), default=0)
    if w > W14:
        raise ValueError(f"{ch!r}: {w} wide, at most {W14}")
    g = [["."] * W14 for _ in range(H14)]
    for y, r in enumerate(rows):
        for x, c in enumerate(r):
            if c not in ".#":
                raise ValueError(f"{ch!r}: row {y + 1} has {c!r}")
            g[y + 1][x] = c
    return g


def advance14(ch, g):
    if ch == " ":
        return SPACE_ADV
    if g is None:
        return 0
    if ch.isdigit():
        return W14 + 1
    cols = [x for x in range(W14) if any(g[y][x] == "#" for y in range(H14))]
    if not cols:
        return SPACE_ADV
    if ch in "\x18\x19\x1a\x1b":
        return W14 + 1
    return max(cols) + 2           # left-aligned: ink width plus the gap


def pack14(g):
    cols = []
    for x in range(W14):
        bits = 0
        for y in range(H14):
            if g[y][x] == "#":
                bits |= 1 << y
        cols.append(bits)
    return cols


def write14(dest):
    out = [
        "// =============================================================================",
        "//  font5x14.h — the tall HUD font, generated by tools/make-font.py",
        "//",
        "//  GENERATED FILE — edit the glyph art in the script, not this table.",
        "//",
        "//  Five columns by fourteen rows, 0x18..0x7E: the four arrows and all of",
        "//  printable ASCII with real lowercase. One uint16_t per column, bit N =",
        "//  row N from the top. On the board a column is one stored pixel (two",
        "//  panel pixels wide) and a row is one panel row, so a glyph is 10 x 14 on",
        "//  the glass. Row 0 is clear, capitals stand on rows 1..10 (baseline row",
        "//  10), x-height is rows 4..10, descenders rows 11..13.",
        "//",
        "//  Proportional: letters and marks are stored left-aligned and",
        "//  kFont5x14Adv is each glyph's advance in columns, its one-column gap",
        "//  included. Digits all advance 6 so numbers line up. Draw the five",
        "//  columns (clear ones draw nothing) and move the pen by the advance.",
        "// =============================================================================",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        f"constexpr int  FONT14_W     = {W14};",
        f"constexpr int  FONT14_H     = {H14};",
        "constexpr int  FONT14_BASE  = 10;   // the baseline row",
        f"constexpr char FONT14_FIRST = 0x{FIRST14:02X};",
        f"constexpr char FONT14_LAST  = 0x{LAST14:02X};",
        "",
        f"static const uint16_t kFont5x14[{LAST14 - FIRST14 + 1}][{W14}] = {{",
    ]
    advs = []
    for code in range(FIRST14, LAST14 + 1):
        ch = chr(code)
        g = grid14(ch)
        cols = pack14(g) if g else [0] * W14
        advs.append(advance14(ch, g))
        label = {" ": "space", "\x18": "up", "\x19": "down",
                 "\x1a": "right", "\x1b": "left", "\\": "backslash"}.get(ch, ch)
        if not label.isprintable():
            label = f"0x{code:02X}"
        out.append(f"  {{ {', '.join(f'0x{c:04X}' for c in cols)} }},   // {label}")
    out += ["};", "",
            "// Advance in columns, gap included; 0 for the unused codes 0x1C..0x1F.",
            f"static const uint8_t kFont5x14Adv[{LAST14 - FIRST14 + 1}] = {{"]
    for i in range(0, len(advs), 16):
        out.append("  " + ", ".join(str(a) for a in advs[i:i + 16]) + ",")
    out += ["};", ""]
    dest.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"wrote {dest} ({LAST14 - FIRST14 + 1} glyphs)")


def preview14(outdir):
    """Text set as the board would: columns 2 px wide, rows 1 px, then 3x."""
    from PIL import Image
    lines = ["DEXTER'S WORLD  v2.0", "The quick brown fox jumps over",
             "the lazy dog. Sphinx of black quartz,", "judge my vow! (pq) [gy] {j}",
             "0123456789 +-*/=<>?@#$%&_~^`|\\",
             "\x18 \x19 \x1a \x1b  Press ; . , / to move",
             "Night 3   Score 1,250   HP 9/10"]
    Z = 3
    pad = 6
    W = 640
    H = len(lines) * 17 + pad * 2
    im = Image.new("RGB", (W * Z, H * Z), (24, 26, 32))
    px = im.load()
    for li, text in enumerate(lines):
        pen = pad
        y0 = pad + li * 17
        for ch in text:
            g = grid14(ch)
            adv = advance14(ch, g)
            if g:
                for y in range(H14):
                    for x in range(W14):
                        if g[y][x] == "#":
                            for dy in range(Z):
                                for dx in range(2 * Z):
                                    X = (pen + x * 2) * Z + dx
                                    Y = (y0 + y) * Z + dy
                                    if X < W * Z and Y < H * Z:
                                        px[X, Y] = (236, 232, 220)
            pen += adv * 2
    outdir.mkdir(parents=True, exist_ok=True)
    im.save(outdir / "font5x14.png")
    print(f"wrote {outdir / 'font5x14.png'}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--show", action="store_true", help="print the unpacked table")
    ap.add_argument("--png", default=None, help="also write a 5x14 preview here")
    args = ap.parse_args()

    table = []
    for code in range(FIRST, LAST + 1):
        ch = chr(code)
        art = GLYPHS.get(ch)
        table.append((ch, pack(art) if art else [0] * W))

    if args.show:
        for ch, cols in table:
            if not any(cols):
                continue
            print(f"'{ch}'")
            for line in unpack(cols):
                print("  " + line)
        return 0

    out = [
        "// =============================================================================",
        "//  font5x7.h — the HUD font, generated by tools/make-font.py",
        "//",
        "//  GENERATED FILE — edit the glyph art in the script, not this table.",
        "//",
        "//  The renderer writes into a pre-swapped RGB565 buffer that M5GFX's text",
        "//  drawing cannot target without a per-pixel conversion, so the HUD carries",
        "//  its own font. Uppercase, digits, some punctuation and four arrows:",
        "//  0x18..0x5A, five bytes per glyph, one byte per column, bit N = row N",
        "//  from the top.",
        "// =============================================================================",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        f"constexpr int  FONT_W     = {W};",
        f"constexpr int  FONT_H     = {H};",
        f"constexpr char FONT_FIRST = 0x{FIRST:02X};",
        f"constexpr char FONT_LAST  = 0x{LAST:02X};",
        "",
        f"static const uint8_t kFont5x7[{LAST - FIRST + 1}][{W}] = {{",
    ]
    for ch, cols in table:
        body = ", ".join(f"0x{c:02X}" for c in cols)
        label = {" ": "space", "\x18": "up", "\x19": "down",
                 "\x1a": "right", "\x1b": "left"}.get(ch, ch)
        if not label.isprintable():
            label = f"0x{ord(ch):02X}"
        out.append(f"  {{ {body} }},   // {label}")
    out += ["};", ""]

    dest = Path(__file__).resolve().parent.parent / "src" / "font5x7.h"
    dest.write_text("\n".join(out), encoding="utf-8", newline="\n")
    print(f"wrote {dest} ({LAST - FIRST + 1} glyphs)")
    write14(dest.parent / "font5x14.h")
    if args.png:
        preview14(Path(args.png))
    return 0


if __name__ == "__main__":
    sys.exit(main())
