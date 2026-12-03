#!/usr/bin/env python3
"""Dexter's World UI mockups.

Renders every screen in docs/UI_SPEC.md at its exact logical coordinates on the
480x320 canvas, the way the board shows it: 240 stored columns, each shown
2 px wide. A plain stand-in replaces the 3D scene (sky gradient, hills, ground)
and a stand-in pixel font replaces font5x14.h (glyph ink on 2 px columns,
14 rows, one stored column between glyphs). Icons are stand-ins too; the art
engineer's sprites replace them in the game.

    python -B tools/ui-mockups.py            -> dev/shots/design/*.png

Every x and width passed to a primitive is asserted even, so a coordinate in
the spec that the board cannot store fails here first.
"""
import os
import sys

sys.stdout.reconfigure(encoding="utf-8")

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "dev", "shots", "design")
W, H = 480, 320


def hx(s):
    return tuple(int(s[i:i + 2], 16) for i in (1, 3, 5))


# ---- theme tokens (UI_SPEC.md, section 2) -----------------------------------
BG = hx("#0a0a0a")
PANEL = hx("#141414")
ROW = hx("#1a1a1a")
ROW_ON = hx("#1e331e")
BORDER = hx("#2a2a2a")
LINE = hx("#3a3a3a")
FAINT = hx("#5a5a5a")
GRAY = hx("#8a8a8a")
GRAY_LT = hx("#b0b0b0")
TEXT = hx("#d0d0d0")
TEXT_HI = hx("#e0e0e0")
GREEN_DK = hx("#2d5a2d")
GREEN_DIM = hx("#3d7a3d")
GREEN = hx("#5cb85c")
GREEN_GLOW = hx("#7dcf7d")
YELLOW = hx("#ffe066")
SHADOW = hx("#000000")
HEART = hx("#f0b4a4")
HEART_HI = hx("#fff0e8")
HEART_ED = hx("#1a1010")
HEART_MT = hx("#3a2c2a")
HEART_MT_ED = hx("#6a5a58")
COIN = hx("#ecba38")
COIN_HI = hx("#fff0aa")
COIN_SH = hx("#b8821e")
COIN_ED = hx("#3c280a")

# ---- stand-in font ------------------------------------------------------------
_FT = ImageFont.load_default(size=14)
_BASE = 11            # baseline row inside the 14 row cell
_GAP = 2              # one stored column between glyphs
_SPACE = 6
_glyphs = {}


def _glyph(ch):
    g = _glyphs.get(ch)
    if g is not None:
        return g
    m = Image.new("L", (32, 18), 0)
    d = ImageDraw.Draw(m)
    d.fontmode = "1"
    d.text((4, _BASE), ch, font=_FT, fill=255, anchor="ls")
    a = (np.array(m)[:14] > 127).astype(np.uint8) * 255
    cols = np.where(a.max(axis=0) > 0)[0]
    if len(cols) == 0:
        g = np.zeros((14, 0), np.uint8)
    else:
        a = a[:, cols[0]:cols[-1] + 1]
        if a.shape[1] % 2:
            a = np.pad(a, ((0, 0), (0, 1)))
        p = np.maximum(a[:, 0::2], a[:, 1::2])     # 2 px columns, stems kept
        g = np.repeat(p, 2, axis=1)
    _glyphs[ch] = g
    return g


def text_mask(s):
    parts, x = [], 0
    for ch in s:
        if ch == " ":
            x += _SPACE
            continue
        g = _glyph(ch)
        parts.append((x, g))
        x += g.shape[1] + _GAP
    w = max(2, x - _GAP if parts and s[-1] != " " else x)
    w += w % 2
    a = np.zeros((14, w), np.uint8)
    for gx, g in parts:
        a[:, gx:gx + g.shape[1]] = np.maximum(a[:, gx:gx + g.shape[1]], g)
    return a


def text_width(s, scale=1):
    return text_mask(s).shape[1] * scale


# ---- canvas -------------------------------------------------------------------
def _even(*v):
    for n in v:
        assert n % 2 == 0, "odd x or width %r: the board stores 240 columns" % (v,)


R4 = (4, 2)   # row insets of a 4 px corner on 2 px columns
R2 = (2,)     # small corner, for chips and bars


class Canvas:
    def __init__(self, fill=BG):
        self.im = Image.new("RGB", (W, H), fill)
        self.d = ImageDraw.Draw(self.im)

    # primitives the board has: rect, frameRect, dim, text, textShadow
    def rect(self, x, y, w, h, c):
        _even(x, w)
        if w > 0 and h > 0:
            self.d.rectangle([x, y, x + w - 1, y + h - 1], fill=c)

    def frame(self, x, y, w, h, c):
        # 1 row thick top and bottom; the sides are one stored column, 2 px.
        self.rect(x, y, w, 1, c)
        self.rect(x, y + h - 1, w, 1, c)
        self.rect(x, y, 2, h, c)
        self.rect(x + w - 2, y, 2, h, c)

    def dim(self, x, y, w, h, keep):
        _even(x, w)
        box = (x, y, x + w, y + h)
        reg = self.im.crop(box).point(lambda v: v * keep // 256)
        self.im.paste(reg, box)

    # rounded shapes, built from the primitives (UI_SPEC 2.3)
    def _spans(self, x, y, w, h, ins):
        n = len(ins)
        out = []
        for k, i in enumerate(ins):
            out.append((x + i, y + k, w - 2 * i, 1))
            out.append((x + i, y + h - 1 - k, w - 2 * i, 1))
        out.append((x, y + n, w, h - 2 * n))
        return out

    def rrect(self, x, y, w, h, c, ins=R4):
        for s in self._spans(x, y, w, h, ins):
            self.rect(*s, c)

    def rdim(self, x, y, w, h, keep, ins=R4):
        for s in self._spans(x, y, w, h, ins):
            self.dim(*s, keep)

    def rframe(self, x, y, w, h, c, ins=R4, rows=1):
        for r in range(rows):
            yy, hh = y + r, h - 2 * r
            full = list(ins) + [0]
            self.rect(x + ins[0], yy, w - 2 * ins[0], 1, c)
            self.rect(x + ins[0], yy + hh - 1, w - 2 * ins[0], 1, c)
            for k in range(1, len(ins) + 1):
                i = full[k]
                seg = max(2, full[k - 1] - i)
                for ry in (yy + k, yy + hh - 1 - k):
                    self.rect(x + i, ry, seg, 1, c)
                    self.rect(x + w - i - seg, ry, seg, 1, c)
            n = len(ins) + 1
            self.rect(x, yy + n, 2, hh - 2 * n, c)
            self.rect(x + w - 2, yy + n, 2, hh - 2 * n, c)

    # text: x is the left of the first glyph, y the top of the 14 row cell
    def text(self, x, y, s, c, scale=1, shadow=False):
        _even(x)
        a = text_mask(s)
        m = Image.fromarray(a)
        if scale > 1:
            m = m.resize((m.width * scale, m.height * scale), Image.NEAREST)
        if shadow:
            self.im.paste(SHADOW, (x + 2, y + 1), m)
        self.im.paste(c, (x, y), m)
        return m.width

    def text_c(self, cx, y, s, c, scale=1, shadow=False):
        w = text_width(s, scale)
        x = cx - w // 2
        x -= x % 2
        return self.text(x, y, s, c, scale, shadow)

    def text_r(self, rx, y, s, c, scale=1, shadow=False):
        w = text_width(s, scale)
        return self.text(rx - w, y, s, c, scale, shadow)

    def save(self, name):
        a = np.array(self.im)
        a[:, 1::2] = a[:, 0::2]        # the board: one stored column per 2 px
        Image.fromarray(a).save(os.path.join(OUT, name))
        print("wrote", name)


# ---- small art (stand-ins for the art engineer's sprites) ---------------------
def pattern(c, x, y, rows, pal, rowh=1):
    for r, line in enumerate(rows):
        for k, ch in enumerate(line):
            if ch in pal:
                c.rect(x + 2 * k, y + r * rowh, 2, rowh, pal[ch])


HEART_ROWS = [".11...11.", "1221.1221", "123212221", "122222221",
              ".1222221.", "..12221..", "...121...", "....1...."]


def heart(c, x, y, full):
    pal = ({"1": HEART_ED, "2": HEART, "3": HEART_HI} if full else
           {"1": HEART_MT_ED, "2": HEART_MT, "3": HEART_MT})
    pattern(c, x, y, HEART_ROWS, pal, rowh=2)     # 18 x 16


COIN_ROWS = [".1111.", "123321", "132241", "122241", "124441", ".1111."]


def coin(c, x, y):
    pattern(c, x, y, COIN_ROWS, {"1": COIN_ED, "2": COIN, "3": COIN_HI,
                                 "4": COIN_SH}, rowh=2)   # 12 x 12


def tri_right(c, x, y, h, col):
    # a right-pointing triangle on 2 px columns, h rows tall, h/2 px wide
    k = 0
    while h - 4 * k > 0:
        c.rect(x + 2 * k, y + 2 * k, 2, h - 4 * k, col)
        k += 1


def tri_up(c, x, y, w, col):
    k = 0
    while w - 4 * k > 0:
        c.rect(x + 2 * k, y + (w // 4 - k) * 2, w - 4 * k, 2, col)
        k += 1


def tri_down(c, x, y, w, col):
    k = 0
    while w - 4 * k > 0:
        c.rect(x + 2 * k, y + k * 2, w - 4 * k, 2, col)
        k += 1


def tri_left(c, x, y, h, col):
    k = 0
    while h - 4 * k > 0:
        c.rect(x + (h // 4 - 1 - k) * 2 + 2, y + 2 * k, 2, h - 4 * k, col)
        k += 1


BLOCKS = {
    "stone": (hx("#8a8a8a"), hx("#a8a8a8"), hx("#686868")),
    "dirt": (hx("#7a5634"), hx("#94704a"), hx("#5a3e24")),
    "plank": (hx("#a8804c"), hx("#c49a60"), hx("#7c5a32")),
    "log": (hx("#6a4e2e"), hx("#8a6a44"), hx("#4a3420")),
    "grass": (hx("#5c9a3c"), hx("#7cba58"), hx("#3e6e28")),
    "glass": (hx("#9cc4c8"), hx("#d0ecee"), hx("#6a9498")),
    "brick": (hx("#9a5a44"), hx("#b87660"), hx("#6c3a2c")),
    "sand": (hx("#d8c890"), hx("#ece0b0"), hx("#b0a068")),
}


def block_icon(c, x, y, n, kind, mul=256):
    base, hi, lo = BLOCKS[kind]
    f = lambda col: tuple(v * mul // 256 for v in col)
    c.rect(x, y, n, n, f(base))
    c.rect(x, y, n, 2, f(hi))
    c.rect(x, y, 2, n, f(hi))
    c.rect(x, y + n - 2, n, 2, f(lo))
    c.rect(x + n - 2, y, 2, n, f(lo))
    # a little texture, on the 2 px grid
    for (dx, dy) in ((6, 6), (14, 10), (8, 16), (16, 18), (4, 12)):
        if dx < n - 4 and dy < n - 4:
            c.rect(x + dx, y + dy, 2, 2, f(lo))


def item_icon(c, x, y, kind, mul=256):
    """24 x 24 stand-ins for tools and items."""
    f = lambda col: tuple(v * mul // 256 for v in col)
    if kind in BLOCKS:
        block_icon(c, x, y, 24, kind, mul)
    elif kind == "pick":
        head, wood = f(hx("#b8c0c8")), f(hx("#8a6438"))
        for k in range(8):
            c.rect(x + 4 + 2 * k, y + 18 - 2 * k, 4, 3, wood)
        c.rect(x + 6, y + 2, 14, 3, head)
        c.rect(x + 4, y + 4, 4, 4, head)
        c.rect(x + 18, y + 4, 4, 6, head)
        c.rect(x + 14, y + 4, 4, 4, head)
    elif kind == "apple":
        red, hi, stem = f(hx("#c84838")), f(hx("#f09080")), f(hx("#5a3a1a"))
        c.rect(x + 6, y + 6, 12, 16, red)
        c.rect(x + 4, y + 8, 16, 12, red)
        c.rect(x + 8, y + 8, 2, 4, hi)
        c.rect(x + 12, y + 2, 2, 5, stem)
        c.rect(x + 14, y + 3, 4, 2, f(hx("#5aa040")))
    elif kind == "bread":
        crust, top = f(hx("#b07838")), f(hx("#d8a060"))
        c.rect(x + 2, y + 10, 20, 10, crust)
        c.rect(x + 4, y + 8, 16, 4, top)
        for k in range(3):
            c.rect(x + 6 + 5 * k + (k % 2), y + 9, 2, 2, crust)
    elif kind == "torch":
        c.rect(x + 10, y + 8, 4, 14, f(hx("#8a6438")))
        c.rect(x + 8, y + 2, 8, 7, f(hx("#ffd060")))
        c.rect(x + 10, y + 4, 4, 4, f(hx("#fff4c0")))
    elif kind == "compass":
        c.rect(x + 4, y + 4, 16, 16, f(hx("#7a7a82")))
        c.rect(x + 6, y + 6, 12, 12, f(hx("#d8d8d0")))
        c.rect(x + 10, y + 6, 4, 6, f(hx("#c84838")))
        c.rect(x + 10, y + 12, 4, 6, f(hx("#404048")))
    elif kind == "bed":
        c.rect(x + 2, y + 10, 20, 8, f(hx("#c84838")))
        c.rect(x + 2, y + 8, 6, 6, f(hx("#e8e8e0")))
        c.rect(x + 2, y + 18, 2, 4, f(hx("#6a4e2e")))
        c.rect(x + 20, y + 18, 2, 4, f(hx("#6a4e2e")))
    elif kind == "pearl":
        c.rect(x + 6, y + 6, 12, 12, f(hx("#2a8a7a")))
        c.rect(x + 4, y + 8, 16, 8, f(hx("#2a8a7a")))
        c.rect(x + 8, y + 8, 4, 4, f(hx("#9ae8d8")))
    elif kind == "sword":
        for k in range(7):
            c.rect(x + 6 + 2 * k, y + 16 - 2 * k, 4, 3, f(hx("#c8d0d8")))
        c.rect(x + 4, y + 16, 8, 3, f(hx("#6a4e2e")))
        c.rect(x + 2, y + 18, 4, 4, f(hx("#8a6438")))


# ---- the 3D scene stand-in ------------------------------------------------------
HZ = 150


def lerp(a, b, f):
    return tuple(int(a[i] + (b[i] - a[i]) * f) for i in range(3))


def scene(c, night=False):
    top, hor = ((hx("#0a1220"), hx("#1c2836")) if night
                else (hx("#5a8cc8"), hx("#b4cede")))
    for y in range(HZ):
        c.d.line([(0, y), (W - 1, y)], fill=lerp(top, hor, y / HZ))
    if night:
        for (sx, sy) in ((40, 20), (96, 44), (150, 12), (310, 30), (360, 64),
                         (420, 18), (268, 80), (20, 90), (200, 56), (452, 96)):
            c.rect(sx, sy, 2, 1, hx("#9aa0a8"))
    far = hx("#2a3a38") if night else hx("#7a9aa0")
    near = hx("#1a2a1a") if night else hx("#4e7a4a")
    # far hills, stepped by 16 px blocks
    hs = [118, 112, 104, 104, 96, 104, 112, 120, 128, 120, 112, 104, 96, 92,
          96, 104, 112, 112, 120, 128, 132, 124, 116, 112, 116, 124, 132, 136, 140, 144]
    for i, hgt in enumerate(hs):
        c.rect(i * 16, hgt, 16, HZ - hgt, far)
    hs2 = [136, 132, 128, 132, 140, 144, 140, 136, 140, 146, 148, 144, 140, 136, 132,
           136, 140, 144, 146, 140, 136, 132, 128, 124, 128, 132, 136, 140, 144, 146]
    for i, hgt in enumerate(hs2):
        c.rect(i * 16, hgt, 16, HZ - hgt + 2, near)
    g1 = hx("#22381c") if night else hx("#5a8c3c")
    g2 = hx("#18281a") if night else hx("#4a7a30")
    for y in range(HZ, H):
        c.d.line([(0, y), (W - 1, y)], fill=lerp(g1, g2, (y - HZ) / (H - HZ)))
    # block seams in perspective
    seam = hx("#1a2c16") if night else hx("#46742e")
    y, step = HZ + 3, 3
    while y < H:
        c.rect(0, int(y), W, 1, seam)
        step *= 1.32
        y += step
    for k in range(-14, 15):
        x0 = 240 + k * 10
        x1 = 240 + k * 120
        c.d.line([(x0, HZ), (x1, H)], fill=seam)
    # a stone outcrop at the left and a tree at the right, as blocks
    st = (hx("#4a4a4c"), hx("#3a3a3c")) if night else (hx("#8a8a8c"), hx("#727274"))
    for (bx, by, bs) in ((0, 150, 44), (44, 150, 44), (0, 106, 44), (0, 194, 44),
                         (44, 194, 44)):
        c.rect(bx, by, bs, bs, st[0])
        c.rect(bx, by + bs - 2, bs, 2, st[1])
        c.rect(bx + bs - 2, by, 2, bs, st[1])
    trunk = hx("#3a2a1a") if night else hx("#6a4e2e")
    leaf = hx("#1a301a") if night else hx("#3a6a2a")
    c.rect(352, 112, 12, 44, trunk)
    c.rect(334, 82, 48, 34, leaf)
    c.rect(342, 70, 32, 14, leaf)


def hand(c, night=False):
    skin = hx("#8a6a54") if night else hx("#d8a07c")
    edge = hx("#3a2a20")
    pts = [(372, 320), (402, 236), (440, 222), (462, 238), (446, 320)]
    c.d.polygon(pts, fill=skin, outline=edge)
    c.d.polygon([(404, 236), (440, 224), (458, 238), (420, 252)],
                fill=tuple(min(255, v + 18) for v in skin), outline=edge)


# ---- shared UI parts -----------------------------------------------------------
def chip(c, x, y, label):
    """A key cap: 20 rows tall, 6 px padding, at least 28 wide. Returns width."""
    arrows = {"^": tri_up, "v": tri_down, "<": tri_left, ">": tri_right}
    if label in ("^v", "<>", "^", "v", "<", ">"):
        w = 16 * len(label) + 12
        c.rrect(x, y, w, 20, ROW, R2)
        c.rframe(x, y, w, 20, LINE, R2)
        for k, a in enumerate(label):
            ax = x + 8 + 16 * k
            if a in "^v":
                arrows[a](c, ax, y + 6, 12, TEXT_HI)
            else:
                arrows[a](c, ax + 2, y + 4, 12, TEXT_HI)
        return w
    tw = text_width(label)
    w = max(28, tw + 12)
    w += w % 2
    c.rrect(x, y, w, 20, ROW, R2)
    c.rframe(x, y, w, 20, LINE, R2)
    tx = x + (w - tw) // 2
    tx -= tx % 2
    c.text(tx, y + 3, label, TEXT_HI)
    return w


def hints_width(pairs):
    w = 0
    for i, (k, what) in enumerate(pairs):
        if i:
            w += 20
        w += chip_w(k) + 8 + text_width(what)
    return w


def chip_w(label):
    if label in ("^v", "<>", "^", "v", "<", ">"):
        return 16 * len(label) + 12
    w = max(28, text_width(label) + 12)
    return w + w % 2


def hints(c, cx, y, pairs, shadow=False):
    """Footer hints, centred on cx: [key] action   [key] action."""
    x = cx - hints_width(pairs) // 2
    x -= x % 2
    for i, (k, what) in enumerate(pairs):
        if i:
            x += 20
        x += chip(c, x, y, k) + 8
        c.text(x, y + 3, what, GRAY_LT, shadow=shadow)
        x += text_width(what)


def card(c, x, y, w, h, title=None):
    c.rrect(x, y, w, h, PANEL)
    c.rframe(x, y, w, h, LINE)
    if title:
        c.text_c(x + w // 2, y + 12, title, GREEN_GLOW)


def marker(c, x, y):
    tri_right(c, x, y, 10, GREEN_GLOW)


def menu_row(c, x, y, w, label, on, value=None, enabled=True):
    c.rrect(x, y, w, 28, ROW_ON if on else ROW)
    c.rframe(x, y, w, 28, GREEN if on else LINE)
    if on:
        marker(c, x + 10, y + 9)
    col = TEXT_HI if on else (GRAY_LT if enabled else FAINT)
    c.text(x + 24, y + 7, label, col)
    if value:
        c.text_r(x + w - 14, y + 7, value, col)


def title_backdrop(c, dark=0):
    top, hor = hx("#0b1118"), hx("#1c2632")
    for y in range(230):
        c.d.line([(0, y), (W - 1, y)], fill=lerp(top, hor, y / 230))
    for (sx, sy) in ((36, 18), (92, 52), (148, 10), (206, 34), (300, 22), (352, 58),
                     (410, 14), (452, 40), (20, 120), (468, 112), (64, 96), (430, 140)):
        c.rect(sx, sy, 2, 1, hx("#6a7078"))
    far = hx("#151e26")
    hs = [196, 188, 180, 180, 172, 180, 188, 196, 204, 196, 188, 180, 172, 168, 172,
          180, 188, 188, 196, 204, 208, 200, 192, 188, 192, 200, 208, 212, 216, 220]
    for i, hgt in enumerate(hs):
        c.rect(i * 16, hgt, 16, 240 - hgt, far)
    near = hx("#0f161a")
    hs2 = [228, 224, 220, 224, 232, 236, 232, 228, 232, 238, 240, 236, 232, 228, 224,
           228, 232, 236, 238, 232, 228, 224, 220, 216, 220, 224, 228, 232, 236, 238]
    for i, hgt in enumerate(hs2):
        c.rect(i * 16, hgt, 16, 252 - hgt, near)
    # ground: a grass lip over dirt, in 16 px blocks
    c.rect(0, 252, W, 6, hx("#2e4a26"))
    c.rect(0, 258, W, H - 258, hx("#2a1e16"))
    for bx in range(0, W, 16):
        c.rect(bx, 258, 2, H - 258, hx("#221810"))
    for by in (274, 290, 306):
        c.rect(0, by, W, 1, hx("#221810"))
    if dark:
        c.dim(0, 0, W, H, dark)


def logo(c, cy):
    """Stand-in for the art engineer's title logo: 3x text with a block extrude."""
    s = "Dexter's World"
    w = text_width(s, 3)
    x = 240 - w // 2
    x -= x % 2
    for k in range(6, 0, -1):
        c.text(x, cy + k, s, GREEN_DK, 3)
    c.text(x, cy, s, TEXT_HI, 3)
    return w


# ---- screens -------------------------------------------------------------------
def s_boot():
    c = Canvas()
    logo(c, 116)
    c.text_c(240, 226, "Cardputer ADV", FAINT)
    c.save("00-boot.png")


def s_loading(pct=62, stage="Carving caves"):
    c = Canvas()
    title_backdrop(c)
    logo(c, 40)
    c.text_c(240, 168, stage, GRAY_LT, shadow=True)
    # the bar: 240 x 8, track BORDER, fill GREEN with a GREEN_GLOW top row
    c.rrect(120, 192, 240, 8, BORDER, R2)
    fw = 240 * pct // 100
    fw -= fw % 2
    c.rrect(120, 192, fw, 8, GREEN, R2)
    c.rect(122, 192, fw - 4, 1, GREEN_GLOW)
    c.text_c(240, 208, "%d%%" % pct, GRAY, shadow=True)
    tip = "Villagers pay points for a finished quest."
    w = text_width("Tip") + 8 + text_width(tip)
    x = 240 - w // 2
    x -= x % 2
    c.text(x, 290, "Tip", GREEN_GLOW, shadow=True)
    c.text(x + text_width("Tip") + 8, 290, tip, GRAY_LT, shadow=True)
    c.save("01-loading.png")


def s_title(sel=0):
    c = Canvas()
    title_backdrop(c)
    logo(c, 40)
    c.text_c(240, 112, "Punch a tree. It is tradition.", GRAY_LT, shadow=True)
    for i, label in enumerate(("Play", "Controls", "Credits")):
        menu_row(c, 140, 148 + i * 36, 200, label, i == sel)
    c.text(16, 294, "Best 12", GRAY, shadow=True)
    hints(c, 330, 292, [("^v", "move"), ("Enter", "choose")], shadow=True)
    c.save("02-title.png")


CARD_ROWS = [("^v", "Move"), ("<>", "Turn"), ("W", "Mine"), ("A", "Build"),
             ("E  S", "Look up, down"), ("Space", "Jump"), ("1-9", "Pick a slot"),
             ("Q", "Drop"), ("Tab", "Craft"), ("Enter", "OK, recenter"),
             ("Esc", "Pause, back"), ("T", "Console")]
TOUCH_ROWS = [("^v", "Move"), ("<>", "Turn"), ("MINE", "Mine"), ("BUILD", "Build"),
              ("LOOK", "Look up, down"), ("JUMP", "Jump"), ("Tap slot", "Pick a slot"),
              ("DROP", "Drop"), ("CRAFT", "Craft"), ("OK", "OK"),
              ("PAUSE", "Pause, back")]


def s_controls(rows, name, board, back="Esc"):
    c = Canvas()
    title_backdrop(c, dark=96)
    card(c, 16, 10, 448, 300, "Controls")
    c.text_r(450, 22, board, GRAY)
    per = (len(rows) + 1) // 2
    for i, (k, what) in enumerate(rows):
        col, r = divmod(i, per)
        bx = 28 + col * 216
        y = 48 + r * 34
        kw = chip_w(k)
        chip(c, bx + 76 - kw, y, k)
        c.text(bx + 88, y + 3, what, TEXT)
    c.rect(32, 258, 416, 1, BORDER)
    hints(c, 240, 274, [(back, "back")])
    c.save(name)


def s_credits():
    c = Canvas()
    title_backdrop(c, dark=150)
    c.text_c(240, 84, "DEXTER'S WORLD", GREEN_GLOW, 2)
    c.text_c(240, 146, "Designed by Bootdsc, encabulated by Claude.", TEXT)
    c.text_c(240, 170, "Based on Card Craft by REZOR (MIT license)", GRAY_LT)
    c.text_c(240, 212, "Made for Dexter", TEXT)
    c.save("05-credits.png")


def world(c, night=False):
    scene(c, night)
    hand(c, night)


def hotbar(c, items, sel, counts):
    for i in range(9):
        sx = 80 + i * 36
        it = items[i] if i < len(items) else None
        c.rdim(sx, 282, 32, 32, 150 if it is None else 110)
        if it:
            item_icon(c, sx + 4, 286, it)
            n = counts.get(i, 0)
            if n > 1:
                c.text_r(sx + 30, 300, str(n), TEXT_HI, shadow=True)
            if it in ("pick", "sword"):
                c.rect(sx + 4, 309, 24, 2, SHADOW)
                c.rect(sx + 4, 309, 16, 2, GRAY_LT)
        if i == sel:
            c.rframe(sx - 2, 280, 36, 36, TEXT_HI, R4, rows=2)


def crosshair(c, cy, dmg=None):
    for (x, y, w, h) in ((230, cy, 6, 1), (246, cy, 6, 1),
                         (240, cy - 9, 2, 6), (240, cy + 4, 2, 6)):
        c.rect(x + 2, y + 1, w, h, SHADOW)
    for (x, y, w, h) in ((230, cy, 6, 1), (246, cy, 6, 1),
                         (240, cy - 9, 2, 6), (240, cy + 4, 2, 6)):
        c.rect(x, y, w, h, TEXT_HI)
    if dmg is not None:
        c.rdim(224, cy + 14, 34, 4, 64, R2)
        fw = 34 * dmg // 255
        fw -= fw % 2
        c.rect(224, cy + 14, fw, 4, TEXT_HI)


def chat(c, y0, lines):
    y = y0
    for who, what, faded in lines:
        nm = who + ":"
        c.text(8, y, nm, GRAY if faded else GREEN_GLOW, shadow=True)
        c.text(8 + text_width(nm) + 6, y, what, GRAY if faded else TEXT, shadow=True)
        y += 16


def topright(c, points="148", quest=("Logs for Mira", "2/4"), compass=True):
    w = text_width(points)
    c.text_r(472, 6, points, TEXT_HI, shadow=True)
    coin(c, 472 - w - 16, 7)
    if quest:
        qn = text_width(quest[1])
        c.text_r(472, 24, quest[1], TEXT_HI, shadow=True)
        c.text_r(472 - qn - 8, 24, quest[0], GRAY_LT, shadow=True)
    if compass:
        c.rdim(448, 44, 24, 24, 96)
        # arrow toward home, bearing 45 degrees right of ahead
        for k in range(5):
            c.rect(452 + 2 * k, 62 - 2 * k, 4, 3, TEXT_HI)
        c.rect(460, 48, 8, 2, TEXT_HI)
        c.rect(464, 48, 4, 8, TEXT_HI)
        c.text_r(442, 49, "38 m", GRAY_LT, shadow=True)


def s_hud():
    c = Canvas()
    world(c)
    chat(c, 6, [("Mira", "Bring me four logs, please.", False),
                ("Bram", "Night is coming. Build a roof.", False)])
    topright(c)
    # milestone toast
    label, msg = "Milestone", "First stone pick"
    tw = max(text_width(label), text_width(msg))
    w = 44 + tw + 14
    w += w % 2
    x = 240 - w // 2
    x -= x % 2
    c.rdim(x, 62, w, 44, 72)
    item_icon(c, x + 10, 72, "pick")
    c.text(x + 44, 69, label, GREEN_GLOW)
    c.text(x + 44, 85, msg, TEXT_HI)
    crosshair(c, 150, dmg=150)
    # item name on a slot change, hearts while hurt
    c.text_c(240, 242, "Stone pick", TEXT_HI, shadow=True)
    for i in range(10):
        heart(c, 80 + i * 20, 262, i < 6)
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", "bread", "torch", "compass", None],
           0, {1: 12, 2: 37, 3: 64, 4: 3, 5: 2, 6: 8})
    c.save("11-hud.png")


def s_hud_calm():
    c = Canvas()
    world(c)
    topright(c, points="0", quest=None, compass=False)
    crosshair(c, 150)
    hotbar(c, ["pick", None, None, None, None, None, None, None, None], 0, {})
    c.save("12-hud-calm.png")


def s_hud_night():
    c = Canvas()
    world(c, night=True)
    chat(c, 6, [("Mira", "Bring me four logs, please.", True),
                ("Bram", "Stay near the torches.", False)])
    topright(c, quest=("Logs for Mira", "4/4"))
    crosshair(c, 150, dmg=60)
    for i in range(10):
        heart(c, 80 + i * 20, 262, i < 3)
    hotbar(c, ["sword", "plank", "stone", "torch", "bread", None, None, "bed", None],
           3, {1: 4, 2: 9, 3: 5, 4: 1})
    c.save("15-hud-night.png")


def s_pause(dev=True):
    c = Canvas()
    world(c)
    c.dim(0, 0, W, H, 96)
    rows = [("Resume", None), ("Controls", None), ("Sound", "On")]
    if dev:
        rows.append(("Diagnostics", "Off"))
    rows += [("New world", None), ("Quit to title", None)]
    n = len(rows)
    body = n * 28 + (n - 1) * 4
    h = 40 + body + 12 + 20 + 12
    top = (H - h) // 2
    card(c, 124, top, 232, h, "Paused")
    for i, (label, val) in enumerate(rows):
        menu_row(c, 136, top + 40 + i * 32, 208, label, i == 0, val)
    hints(c, 240, top + 40 + body + 12, [("^v", "move"), ("Enter", "choose")])
    c.save("06-pause.png")


def s_death():
    c = Canvas()
    world(c, night=True)
    c.dim(0, 0, W, H, 72)
    card(c, 100, 52, 280, 216)
    c.text_c(240, 66, "You died", TEXT_HI, 2)
    c.text_c(240, 106, "Fell on night 3", GRAY_LT)
    c.text_c(240, 130, "5", GREEN_GLOW, 2)
    c.text_c(240, 162, "score", GRAY)
    # new best: a star shape and words; the word carries it, not the hue
    w = text_width("New best") + 22
    x = 240 - w // 2
    x -= x % 2
    for (dx, dy, ww, hh) in ((6, 0, 2, 4), (0, 4, 14, 3), (2, 7, 10, 3), (2, 10, 4, 3), (8, 10, 4, 3)):
        c.rect(x + dx, 186 + dy, ww, hh, COIN)
    c.text(x + 22, 186, "New best", TEXT_HI)
    menu_row(c, 160, 220, 160, "Try again", True)
    c.save("07-death.png")


def s_craft(sel_cell=None, out=True, sel_book=False, afford=True):
    c = Canvas()
    world(c)
    c.dim(0, 0, W, H, 128)
    card(c, 96, 12, 288, 236, "Craft")
    grid = ["stone", "stone", "plank", None]
    for i in range(4):
        cx, cy = 124 + (i % 2) * 46, 50 + (i // 2) * 46
        c.rrect(cx, cy, 40, 40, ROW, R2)
        c.rframe(cx, cy, 40, 40, LINE, R2)
        if grid[i]:
            block_icon(c, cx + 8, cy + 8, 24, grid[i])
        if sel_cell == i:
            c.rframe(cx - 2, cy - 2, 44, 44, TEXT_HI, R4, rows=2)
    tri_right(c, 226, 85, 16, GRAY_LT)
    c.rrect(254, 69, 48, 48, ROW, R2)
    c.rframe(254, 69, 48, 48, TEXT_HI if afford else LINE, R2, rows=2 if afford else 1)
    item_icon(c, 266, 81, "pick", 256 if afford else 110)
    if sel_cell is None and not sel_book:
        c.rframe(250, 65, 56, 56, TEXT_HI, R4, rows=2)
    c.text_c(240, 140, "Stone pick" if afford else "Stone pick: need more",
             TEXT_HI if afford else GRAY)
    menu_row(c, 140, 170, 200, "Recipes", sel_book)
    hints(c, 240, 214, [("Enter", "make"), ("Esc", "back")])
    for i in range(10):
        heart(c, 80 + i * 20, 262, i < 7)
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", None, None, None, None],
           2, {1: 6, 2: 9, 3: 20, 4: 2})
    c.save("08-craft.png")


RECIPES = [
    (["log", None, None, None], "plank", 4, "Planks", True),
    (["plank", None, "plank", None], "torch", 4, "Sticks and torches", True),
    (["stone", "stone", "plank", None], "pick", 1, "Stone pick", True),
    (["plank", "plank", "plank", "plank"], "log", 1, "Crafting log", False),
    (["sand", "sand", None, None], "glass", 2, "Glass", False),
    (["brick", "brick", "brick", "brick"], "brick", 4, "Brick wall", False),
]


def s_recipes(sel=2):
    c = Canvas()
    world(c)
    c.dim(0, 0, W, H, 128)
    card(c, 40, 12, 400, 244)
    c.text_c(240, 20, "Recipes", GREEN_GLOW)
    c.text_r(424, 20, "3/18", GRAY)
    for k, (cells, out, qty, name, can) in enumerate(RECIPES):
        y = 44 + k * 30
        on = k == sel
        c.rrect(52, y, 372, 28, ROW_ON if on else ROW, R2)
        if on:
            c.rframe(52, y, 372, 28, GREEN, R2)
        mul = 256 if can else 110
        for i in range(4):
            mx, my = 60 + (i % 2) * 12, y + 3 + (i // 2) * 12
            if cells[i]:
                block_icon(c, mx, my, 10, cells[i], mul)
            else:
                c.frame(mx, my, 10, 10, LINE)
        tri_right(c, 92, y + 9, 10, TEXT if can else FAINT)
        item_icon(c, 106, y + 2, out, mul)
        x = 140
        col = (TEXT_HI if on else TEXT) if can else GRAY
        if qty > 1:
            x += c.text(x, y + 7, "x%d" % qty, col) + 8
        c.text(x, y + 7, name, col)
    tri_up(c, 428, 46, 8, GREEN_GLOW)
    tri_down(c, 428, 218, 8, GREEN_GLOW)
    hints(c, 240, 230, [("Enter", "fill the grid"), ("Esc", "back")])
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", None, None, None, None],
           2, {1: 6, 2: 9, 3: 20, 4: 2})
    c.save("09-recipes.png")


SHOP = [("pick", "1", 40), ("pick", "2", 120), ("pick", "3", 300), ("pearl", "", 80),
        ("compass", "", 60), ("bed", "", 90), ("apple", "", 10), ("bread", "", 15),
        ("sword", "", 150), ("torch", "", 5)]


def s_shop(sel=4, points=148):
    c = Canvas()
    # the room: plank walls over a stone floor
    for y in range(0, 196, 12):
        c.rect(0, y, W, 12, hx("#5a4228") if (y // 12) % 2 else hx("#62482c"))
        c.rect(0, y + 11, W, 1, hx("#3a2a18"))
    for k in range(0, W, 64):
        c.rect(k + (16 if (k // 64) % 2 else 40), 0, 2, 196, hx("#3a2a18"))
    c.rect(0, 196, W, H - 196, hx("#4a4a4c"))
    for y in range(196, H, 16):
        c.rect(0, y, W, 1, hx("#3a3a3c"))
    c.text(24, 10, "Shop", GREEN_GLOW, shadow=True)
    w = text_width(str(points))
    c.text_r(456, 10, str(points), TEXT_HI, shadow=True)
    coin(c, 456 - w - 16, 11)
    for i, (kind, badge, price) in enumerate(SHOP):
        col, row = i % 5, i // 5
        x, y = 24 + col * 88, 34 + row * 84
        poor = price > points
        c.rdim(x, y, 80, 76, 96)
        item_icon(c, x + 28, y + 10, kind, 110 if poor else 256)
        if badge:
            c.text(x + 52, y + 24, badge, TEXT_HI, shadow=True)
        c.rect(x + 8, y + 40, 64, 4, hx("#96703c"))
        c.rect(x + 8, y + 44, 64, 2, hx("#463218"))
        owned = (kind == "pick" and badge == "1")
        if owned:
            c.text_c(x + 40, y + 54, "Owned", GRAY_LT)
        else:
            s = str(price)
            tw = text_width(s) + 16
            px = x + 40 - tw // 2
            px -= px % 2
            coin(c, px, y + 55)
            c.text(px + 16, y + 54, s, GRAY if poor else TEXT_HI)
        if i == sel:
            c.rframe(x - 2, y - 2, 84, 80, TEXT_HI, R4, rows=2)
    c.rrect(24, 206, 432, 70, PANEL)
    c.rframe(24, 206, 432, 70, LINE)
    c.text_c(240, 214, "Compass", TEXT_HI)
    c.text_c(240, 232, "Points the way home.", GRAY_LT)
    c.text_c(240, 250, "Enter to buy", TEXT)
    c.dim(0, 284, W, 36, 96)
    hints(c, 240, 292, [("<>", "pick"), ("Enter", "buy"), ("Esc", "leave")])
    c.save("10-shop.png")


def s_console():
    c = Canvas()
    world(c)
    crosshair(c, 150)
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", None, None, None, None],
           4, {1: 6, 2: 9, 3: 20, 4: 5})
    c.dim(0, 0, W, 144, 48)
    c.dim(0, 118, W, 25, 160)
    c.rect(0, 143, W, 1, LINE)
    log = [("Type help for the commands.", GRAY),
           ("> give apple 5", GRAY),
           ("Gave 5 apples.", TEXT),
           ("> tp home", GRAY),
           ("Teleported to 12 64 -40.", TEXT),
           ("> give appel 2", GRAY),
           ("error: no item called appel", YELLOW)]
    for k, (s, col) in enumerate(log):
        c.text(8, 6 + k * 16, s, col)
    c.text(8, 124, ">", GREEN_GLOW)
    w = c.text(22, 124, "time day", TEXT_HI)
    c.rect(22 + w + 2, 124, 2, 14, TEXT_HI)
    c.text_r(472, 124, "Tab completes", FAINT)
    c.save("13-console.png")


def s_diag():
    c = Canvas()
    world(c)
    # bottom left, clear of the chat, toasts, console, hearts and item name
    c.rdim(4, 146, 104, 113, 64)
    rows = [("fps", "24.6"), ("draw", "31 ms"), ("wire", "9 ms"), ("field", "1"),
            ("tail", "12"), ("heap", "41 k"), ("dist", "24")]
    for k, (la, va) in enumerate(rows):
        y = 150 + k * 15
        c.text(12, y, la, GRAY)
        c.text_r(100, y, va, TEXT_HI)
    chat(c, 6, [("Mira", "Bring me four logs, please.", False)])
    topright(c)
    crosshair(c, 150)
    c.text_c(240, 242, "Stone pick", TEXT_HI, shadow=True)
    for i in range(10):
        heart(c, 80 + i * 20, 262, i < 8)
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", None, None, None, None],
           0, {1: 6, 2: 9, 3: 20, 4: 2})
    c.save("14-diagnostics.png")


def s_console_diag():
    """Console and diagnostics together: the plate sits below the console."""
    c = Canvas()
    world(c)
    crosshair(c, 150)
    hotbar(c, ["pick", "plank", "stone", "dirt", "apple", None, None, None, None],
           4, {1: 6, 2: 9, 3: 20, 4: 5})
    c.rdim(4, 146, 104, 113, 64)
    for k, (la, va) in enumerate([("fps", "23.1"), ("draw", "33 ms"), ("wire", "9 ms"),
                                  ("field", "0"), ("tail", "12"), ("heap", "40 k"),
                                  ("dist", "24")]):
        y = 150 + k * 15
        c.text(12, y, la, GRAY)
        if k == 0:
            w = text_width("!")
            c.text_r(100, y, "!", YELLOW)
            c.text_r(100 - w - 4, y, va, YELLOW)
        else:
            c.text_r(100, y, va, TEXT_HI)
    c.dim(0, 0, W, 144, 48)
    c.dim(0, 118, W, 25, 160)
    c.rect(0, 143, W, 1, LINE)
    c.text(8, 6, "Type help for the commands.", GRAY)
    c.text(8, 124, ">", GREEN_GLOW)
    c.rect(22, 124, 2, 14, TEXT_HI)
    c.text_r(472, 124, "Tab completes", FAINT)
    c.save("16-console-diagnostics.png")


def main():
    os.makedirs(OUT, exist_ok=True)
    s_boot()
    s_loading()
    s_title()
    s_controls(CARD_ROWS, "03-controls-cardputer.png", "Cardputer ADV")
    s_controls(TOUCH_ROWS, "04-controls-touch.png", "Touch", back="PAUSE")
    s_credits()
    s_pause()
    s_death()
    s_craft()
    s_recipes()
    s_shop()
    s_hud()
    s_hud_calm()
    s_console()
    s_diag()
    s_hud_night()
    s_console_diag()
    print("verdict: PASS, 17 screens in", OUT)


if __name__ == "__main__":
    main()
