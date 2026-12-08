#!/usr/bin/env python3
"""Generate src/sprites.h, and src/content/title_art.h, from the art below.

The renderer owns a raw pre-swapped RGB565 framebuffer and cannot use M5GFX's
drawing calls on it, so sprites are blitted by hand from an indexed bitmap.

    ./tools/make-sprites.py            # rewrite src/sprites.h
    ./tools/make-sprites.py --show     # unpack the result and print it back
    ./tools/make-sprites.py --png DIR  # also write a preview sheet

Encoding: one byte per pixel, palette index, row-major. Index 0 is transparent.
Each sprite family carries its own palette of up to 15 colours; the renderer
pre-shades that palette once per drawn instance for distance and light, so the
inner loop is a plain index-and-store.

How the art is made (2026-12-01 rewrite). Every figure is modeled, not typed:
each body part is a shaded volume (an ellipsoid, a tube along a path, a rounded
slab) lit from above-left, the same light the block textures use, and its tone
is that light quantized to the part's three or four authored shades. Then four
passes finish it the way a pixel artist would:

  - a part that sits in front of another darkens the pixels of the one behind
    it where they touch (contact shadow), so limbs separate from the body
    without an outline;
  - parts flagged as casting (hat brims, the puffcap's cap) shade one or two
    rows below themselves;
  - the silhouette takes its own darkest shade on the side away from the light
    and one step down on the lit side: a coloured edge, never a black ring;
  - faces, spots and bark marks go on last as authored pixels.

Features are two texels wide wherever they must survive the nearest-neighbour
downscale the renderer does at distance: a one-texel eye vanishes at twenty
pixels tall, a two-texel one does not.

The characters are original:
  zombie   -> the Mirewalker: a broad, hunched mound of peat and moss with long
              arms and two lamp-amber eyes. Dark, wide, low-headed.
  creeper  -> the Puffcap: a squat walking toadstool. Its cap swells, then its
              spots glow and the cap cracks, before it bursts. Mid value, round.
  skeleton -> the Birchling: a tall, thin archer of pale birch with dark bark
              marks and a twig crown. Light, tall, narrow.
  villager -> a farmer in a soft brimmed hat, teal tunic, brown trousers.
The three night creatures differ in silhouette (wide / round / tall) and in
value (dark / mid / light), so no one needs hue to tell them apart.
"""

import argparse
import math
import sys
from pathlib import Path

# ---- the modeling kit ---------------------------------------------------------

_l = (-0.58, -0.66, 0.48)
_n = math.sqrt(sum(c * c for c in _l))
LIGHT = tuple(c / _n for c in _l)          # from above-left, toward the viewer


def tone(d, n):
    """Lambert term -> tone index 0 (darkest) .. n-1."""
    cuts = {1: [], 2: [0.30], 3: [0.12, 0.62], 4: [0.02, 0.40, 0.80],
            5: [-0.05, 0.28, 0.58, 0.86],
            6: [-0.15, 0.14, 0.40, 0.64, 0.88]}[n]
    return sum(d > c for c in cuts)


class Canvas:
    def __init__(self, w, h, open_bottom=False):
        self.w, self.h = w, h
        self.c = [[None] * w for _ in range(h)]
        self.open_bottom = open_bottom
        self.casts = {}                     # part -> rows of cast shadow

    def put(self, x, y, ramp, t, part, z):
        if 0 <= x < self.w and 0 <= y < self.h:
            cur = self.c[y][x]
            if cur is None or z >= cur[3]:
                self.c[y][x] = [ramp, max(0, min(len(ramp) - 1, t)), part, z]

    def feat(self, x, y, glyph):
        """An authored pixel: drawn after the passes, never reshaded."""
        x, y = int(x), int(y)
        if 0 <= x < self.w and 0 <= y < self.h:
            self.c[y][x] = [glyph, 0, "#feat", 99]

    def clear(self, x, y):
        x, y = int(x), int(y)
        if 0 <= x < self.w and 0 <= y < self.h:
            self.c[y][x] = None

    def finish(self):
        """Contact shadow, cast shadow, then the coloured silhouette edge."""
        w, h, c = self.w, self.h, self.c
        snap = [[None if v is None else list(v) for v in row] for row in c]

        def at(x, y):
            if 0 <= x < w and 0 <= y < h:
                return snap[y][x]
            if y >= h and self.open_bottom and 0 <= x < w:
                return "open"
            return None

        for y in range(h):
            for x in range(w):
                p = snap[y][x]
                if p is None or p[2] == "#feat":
                    continue
                dt = 0
                # contact: a nearer part touching this one shades it
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    q = at(x + dx, y + dy)
                    if isinstance(q, list) and q[2] != p[2] and q[3] > p[3] \
                            and q[2] != "#feat":
                        dt = 1
                # cast: a flagged part above throws rows of shadow down
                for part, rows in self.casts.items():
                    if p[2] == part:
                        continue
                    for k in range(1, rows + 1):
                        q = at(x, y - k)
                        if isinstance(q, list) and q[2] == part and q[3] > p[3]:
                            dt = max(dt, 1)
                # silhouette
                r, d = at(x + 1, y), at(x, y + 1)
                l_, u = at(x - 1, y), at(x, y - 1)
                t = p[1] - dt
                if r is None or d is None:
                    t = 0
                elif l_ is None or u is None:
                    t = min(t, p[1] - 1)
                c[y][x][1] = max(0, t)

    def art(self):
        rows = []
        for row in self.c:
            s = ""
            for v in row:
                if v is None:
                    s += "."
                elif v[2] == "#feat":
                    s += v[0]
                else:
                    s += v[0][v[1]]
            rows.append(s)
        return "\n" + "\n".join(rows) + "\n"


def blob(cv, cx, cy, rx, ry, ramp, part, z, clip=None, lift=0.0):
    """An ellipsoid. clip(x, y) -> False skips a pixel."""
    for y in range(int(cy - ry) - 1, int(cy + ry) + 2):
        for x in range(int(cx - rx) - 1, int(cx + rx) + 2):
            nx, ny = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
            r2 = nx * nx + ny * ny
            if r2 > 1.0 or (clip and not clip(x, y)):
                continue
            nz = math.sqrt(max(0.0, 1.0 - r2))
            d = nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2] + lift
            cv.put(x, y, ramp, tone(d, len(ramp)), part, z)


def slab(cv, x0, y0, x1, y1, ramp, part, z, corner=1.6, lift=0.0, clip=None):
    """A rounded box seen front-on: flat face, rounded sides."""
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    hw, hh = (x1 - x0) / 2, (y1 - y0) / 2
    for y in range(int(y0), int(math.ceil(y1))):
        for x in range(int(x0), int(math.ceil(x1))):
            px, py = x + 0.5, y + 0.5
            if clip and not clip(x, y):
                continue
            # corners
            ex = max(0.0, abs(px - cx) - (hw - corner))
            ey = max(0.0, abs(py - cy) - (hh - corner))
            if ex * ex + ey * ey > corner * corner:
                continue
            ux = (px - cx) / hw
            uy = (py - cy) / hh
            nx = math.copysign(max(0.0, (abs(ux) - 0.45) / 0.55), ux) * 0.95
            ny = math.copysign(max(0.0, (abs(uy) - 0.6) / 0.4), uy) * 0.6 - 0.1
            nz = math.sqrt(max(0.05, 1.0 - nx * nx - ny * ny))
            d = nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2] + lift - 0.06 * uy
            cv.put(x, y, ramp, tone(d, len(ramp)), part, z)


def _bez(pts, n=40):
    """Polyline through pts, smoothed as a Catmull-Rom spline."""
    if len(pts) == 2:
        return [(pts[0][0] + (pts[1][0] - pts[0][0]) * i / n,
                 pts[0][1] + (pts[1][1] - pts[0][1]) * i / n) for i in range(n + 1)]
    out = []
    P = [pts[0]] + list(pts) + [pts[-1]]
    for i in range(1, len(P) - 2):
        p0, p1, p2, p3 = P[i - 1], P[i], P[i + 1], P[i + 2]
        for k in range(n):
            t = k / n
            t2, t3 = t * t, t * t * t
            out.append(tuple(0.5 * ((2 * p1[j]) + (-p0[j] + p2[j]) * t +
                                    (2 * p0[j] - 5 * p1[j] + 4 * p2[j] - p3[j]) * t2 +
                                    (-p0[j] + 3 * p1[j] - 3 * p2[j] + p3[j]) * t3)
                             for j in range(2)))
    out.append(pts[-1])
    return out


def tube(cv, pts, width, ramp, part, z, lift=0.0, mode="round", clip=None):
    """A limb or handle along a path. width is a number or a function of t."""
    path = _bez(pts)
    m = len(path) - 1
    wf = width if callable(width) else (lambda t, w=width: w)
    xs = [p[0] for p in path]
    ys = [p[1] for p in path]
    W = max(wf(i / m) for i in range(m + 1))
    for y in range(int(min(ys) - W), int(max(ys) + W) + 2):
        for x in range(int(min(xs) - W), int(max(xs) + W) + 2):
            if clip and not clip(x, y):
                continue
            px, py = x + 0.5, y + 0.5
            best = None
            for i in range(m):
                ax, ay = path[i]
                bx, by = path[i + 1]
                vx, vy = bx - ax, by - ay
                L2 = vx * vx + vy * vy
                if L2 < 1e-9:
                    continue
                u = max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / L2))
                qx, qy = ax + u * vx, ay + u * vy
                dd = (px - qx) ** 2 + (py - qy) ** 2
                if best is None or dd < best[0]:
                    ln = math.sqrt(L2)
                    best = (dd, (i + u) / m, -vy / ln, vx / ln, px - qx, py - qy)
            if best is None:
                continue
            dd, t, nx, ny, ox, oy = best
            hw = wf(t) / 2
            if dd > hw * hw:
                continue
            s = (ox * nx + oy * ny) / hw           # -1 .. 1 across the tube
            if mode == "bevel":
                cv.put(x, y, ramp, bevel(s), part, z)
                continue
            gx, gy = nx * s, ny * s
            gz = math.sqrt(max(0.0, 1.0 - s * s))
            d = gx * LIGHT[0] + gy * LIGHT[1] + gz * LIGHT[2] + lift
            cv.put(x, y, ramp, tone(d, len(ramp)), part, z)


def bevel(s):
    """A flat two-facet blade, ramp of five: edge, facet, ridge, facet, edge."""
    if s < -0.72:
        return 2
    if s < -0.12:
        return 3
    if s < 0.22:
        return 4
    if s < 0.74:
        return 1
    return 0


def disc(cv, cx, cy, r, glyph_lit, glyph_dark=None):
    """A flat spot of authored pixels, its upper-left half in the lit glyph."""
    for y in range(int(cy - r) - 1, int(cy + r) + 2):
        for x in range(int(cx - r) - 1, int(cx + r) + 2):
            dx, dy = x + 0.5 - cx, y + 0.5 - cy
            if dx * dx + dy * dy <= r * r and cv.c[y][x] is not None \
                    if 0 <= x < cv.w and 0 <= y < cv.h else False:
                g = glyph_lit if (glyph_dark is None or dx + dy < 0.6) else glyph_dark
                cv.feat(x, y, g)


def mirror_x(art):
    rows = art.strip("\n").split("\n")
    return "\n" + "\n".join(r[::-1] for r in rows) + "\n"


MW, MH = 32, 48          # every walking figure

# ---- palettes -------------------------------------------------------------------
#
# Index 3 of each mob palette is its body's middle tone: sprites.cpp fills a mob
# too far away for its art with that one colour. The villager's index 11 is the
# tunic, for the same reason (VILLAGER_BODY in sprites.cpp).
PALETTES = {
    "zombie": [                       # the Mirewalker
        ("a", ( 44,  40,  32)),   # peat, shadow
        ("b", ( 72,  62,  46)),   # peat, dark
        ("c", (102,  88,  62)),   # peat, mid       <- index 3, the far colour
        ("d", (136, 118,  84)),   # peat, lit
        ("m", ( 46,  70,  36)),   # moss, shadow
        ("n", ( 72, 102,  46)),   # moss, mid
        ("o", (108, 138,  62)),   # moss, lit
        ("y", (255, 228, 140)),   # eye, core
        ("u", (214, 150,  54)),   # eye, rim
        ("x", ( 20,  16,  12)),   # mouth
        ("s", (112, 110, 102)),   # pebble, shadow
        ("t", (164, 160, 148)),   # pebble, lit
    ],
    "creeper": [                      # the Puffcap
        ("a", ( 64,  34,  60)),   # cap, shadow
        ("b", (102,  58,  94)),   # cap, dark
        ("c", (142,  86, 128)),   # cap, mid        <- index 3
        ("d", (180, 122, 160)),   # cap, lit
        ("s", (212, 198, 174)),   # spot
        ("t", (246, 238, 214)),   # spot, lit
        ("e", (140, 122,  98)),   # stem, shadow
        ("f", (186, 168, 136)),   # stem, mid
        ("g", (222, 208, 178)),   # stem, lit
        ("k", ( 54,  34,  42)),   # gills
        ("x", ( 26,  18,  22)),   # eyes
        ("y", (255, 236, 150)),   # glow before it bursts
    ],
    "skeleton": [                     # the Birchling
        ("a", (116, 110,  98)),   # birch, shadow
        ("b", (158, 152, 138)),   # birch, dark
        ("c", (198, 194, 178)),   # birch, mid      <- index 3
        ("d", (234, 230, 216)),   # birch, lit
        ("k", ( 46,  40,  36)),   # bark marks
        # Black hollows with a teal glow read as a horror skeleton to the
        # player (2026-12-02); now brown eyes with a white sparkle.
        ("x", ( 70,  46,  28)),   # eyes
        ("g", (250, 248, 236)),   # the sparkle in them
        ("e", ( 64,  40,  22)),   # bow, shadow
        ("f", (104,  70,  40)),   # bow, mid
        ("h", (150, 106,  62)),   # bow, lit
        ("l", ( 64,  98,  44)),   # leaf, shadow
        ("m", (112, 152,  66)),   # leaf, lit
    ],
    "villager": [
        ("a", (122,  74,  52)),   # skin, shadow
        ("b", (172, 112,  80)),   # skin, dark
        ("c", (212, 152, 112)),   # skin, mid
        ("d", (238, 192, 150)),   # skin, lit
        ("x", ( 40,  28,  26)),   # eyes
        ("h", (128,  92,  44)),   # hat, shadow
        ("i", (184, 140,  70)),   # hat, mid
        ("j", (226, 190, 112)),   # hat, lit
        ("k", ( 86,  52,  32)),   # hair
        ("l", ( 36,  76,  86)),   # tunic, shadow
        ("e", ( 56, 116, 120)),   # tunic, mid      <- index 11, VILLAGER_BODY
        ("f", ( 98, 162, 150)),   # tunic, lit
        ("p", ( 60,  46,  40)),   # trousers, shadow
        ("q", ( 96,  76,  60)),   # trousers, lit
        ("r", (192,  94,  80)),   # cheeks and smile
    ],
    # Neo Tokyo's company men (2026-12-03). Index 11 is the suit, the far
    # silhouette colour, as the villager's tunic is (VILLAGER_BODY).
    "salaryman": [
        ("a", (122,  74,  52)),   # skin, shadow
        ("b", (172, 112,  80)),   # skin, dark
        ("c", (212, 152, 112)),   # skin, mid
        ("d", (238, 192, 150)),   # skin, lit
        ("x", ( 30,  24,  26)),   # eyes
        ("k", ( 30,  26,  28)),   # hair, dark
        ("m", ( 64,  56,  58)),   # hair, lit
        ("h", (176, 184, 196)),   # shirt, shadow
        ("i", (236, 240, 246)),   # shirt, lit
        ("l", ( 34,  40,  56)),   # suit, shadow
        ("e", ( 58,  68,  94)),   # suit, mid       <- index 11, VILLAGER_BODY
        ("f", ( 92, 106, 138)),   # suit, lit
        ("p", ( 22,  24,  32)),   # shoes and trouser shadow
        ("q", ( 64,  72,  96)),   # trousers, lit
        ("r", (192,  94,  80)),   # cheeks and smile
        ("t", (150,  30,  44)),   # tie, dark
        ("u", (214,  60,  70)),   # tie, lit
        ("v", ( 84,  52,  30)),   # briefcase, dark
        ("w", (140,  94,  52)),   # briefcase, lit
        ("g", (250, 250, 236)),   # ID badge card, lightest thing on him
        ("n", ( 70, 130, 200)),   # badge photo stripe and lanyard
    ],
    # The secret shop's keeper: a tall cap where the villager has a brim, a
    # white moustache, a waistcoat and an apron, hands folded. Silhouette and
    # value set him apart from the villagers, not hue.
    "keeper": [
        ("a", (122,  74,  52)),   # skin, shadow
        ("b", (172, 112,  80)),   # skin, dark
        ("c", (212, 152, 112)),   # skin, mid
        ("d", (238, 192, 150)),   # skin, lit
        ("x", ( 32,  26,  30)),   # eyes, boots
        ("h", ( 40,  42,  92)),   # cap, shadow
        ("i", ( 66,  72, 142)),   # cap, mid
        ("j", (104, 114, 190)),   # cap, lit
        ("g", (236, 196,  84)),   # tassel, buttons
        ("k", (236, 232, 222)),   # moustache, brows, shirt
        ("l", ( 36,  70,  48)),   # waistcoat, shadow
        ("e", ( 58, 110,  70)),   # waistcoat, mid  <- index 12, KEEPER_BODY
        ("f", ( 98, 156,  96)),   # waistcoat, lit
        ("p", (112,  80,  52)),   # apron, shadow
        ("q", (164, 122,  80)),   # apron, lit
    ],
    # The heart, as the HUD has always drawn it.
    "heart": [
        ("#", ( 42,  10,  16)),   # outline
        ("a", (128,  22,  34)),   # body, shadow
        ("b", (196,  32,  46)),   # body
        ("c", (232,  74,  84)),   # body, lit
        ("d", (255, 158, 162)),   # shine
    ],
    # The pickaxe's ten slots. 1, 3, 6, 7, 8 are the head (dark to light), the
    # rest the haft: 2, 4, 5, 9 dark to light and 10 the binding.
    # special_art.h's pickaxe palettes follow the same layout.
    "pick": [
        ("A", ( 48,  32,  16)),   # head, edge
        ("B", ( 46,  30,  16)),   # haft, shadow
        ("C", ( 88,  60,  32)),   # head, dark
        ("D", ( 84,  56,  30)),   # haft, dark
        ("E", (122,  84,  46)),   # haft, mid
        ("F", (132,  92,  50)),   # head, mid
        ("G", (170, 124,  72)),   # head, lit
        ("H", (204, 160, 100)),   # head, highlight
        ("I", (160, 114,  64)),   # haft, lit
        ("J", (176, 150, 110)),   # binding
    ],
    # The sword's ten slots: 1, 4, 9 the grip (dark to light), 2, 3, 5, 6, 8
    # the blade (edge, shadow facet, mid, lit facet, ridge), 7 and 10 the guard.
    "sword": [
        ("A", ( 40,  26,  14)),   # grip, shadow
        ("B", ( 56,  38,  20)),   # blade, dark edge
        ("C", ( 98,  68,  38)),   # blade, shadow facet
        ("D", ( 78,  50,  28)),   # grip, mid
        ("E", (138,  98,  56)),   # blade, edge
        ("F", (176, 130,  78)),   # blade, lit facet
        ("G", (150, 110,  40)),   # guard
        ("H", (210, 168, 112)),   # blade, ridge
        ("I", (120,  80,  44)),   # grip, lit
        ("J", (214, 172,  84)),   # guard, lit
    ],
    # The first-person arm: a fist and a denim sleeve with a leather cuff.
    "hand": [
        ("a", (150,  92,  64)),   # skin, shadow
        ("b", (196, 132,  96)),   # skin, dark
        ("c", (226, 170, 128)),   # skin, mid
        ("d", (246, 204, 164)),   # skin, lit
        ("e", ( 36,  54,  92)),   # sleeve, shadow
        ("f", ( 54,  80, 128)),   # sleeve, mid
        ("g", ( 82, 112, 162)),   # sleeve, lit
        ("h", (150, 108,  62)),   # cuff
        ("i", (204, 162,  98)),   # cuff, lit
        ("k", (120,  72,  52)),   # creases and nails' edge
    ],
}

# ---- the Mirewalker (MOB_ZOMBIE) ----------------------------------------------------

PEAT, MOSS = "abcd", "mno"


def mirewalker(view, step, pose=None):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    lift = (2, 0) if step == 0 else (0, 2)
    swing = (2, -1) if step == 0 else (-1, 2)
    if view == "side":
        # legs: stride, or passing
        if step == 0:
            tube(cv, [(13.5, 37), (11.5, 42), (9.5, 46.2)], 5.6, PEAT, "legb", 1, lift=-0.15)
            tube(cv, [(17.5, 37), (19.5, 42), (21.5, 46.2)], 5.6, PEAT, "legf", 2)
        else:
            tube(cv, [(14.5, 37), (14.0, 42), (14.0, 46.2)], 5.6, PEAT, "legb", 1, lift=-0.15)
            tube(cv, [(16.5, 37), (18.0, 41), (18.0, 44.0)], 5.6, PEAT, "legf", 2)
        blob(cv, 15, 28 + bob, 8.6, 10.8, PEAT, "torso", 3)
        blob(cv, 12, 21 + bob, 8.2, 6.4, MOSS, "hump", 4, clip=lambda x, y: y <= 24 + bob)
        blob(cv, 21.5, 17.5 + bob, 5.0, 5.0, PEAT, "head", 5)
        hx = 22 + (4 if step == 0 else -5)
        tube(cv, [(17.5, 21 + bob), (19 + (hx - 22) / 2, 30 + bob), (hx, 37 + bob)], 5.0, PEAT, "arm", 6)
        blob(cv, hx, 38.5 + bob, 3.3, 3.0, PEAT, "fist", 7)
        cv.finish()
        for x, y in ((23, 16 + bob), (24, 16 + bob)):
            cv.feat(x, y, "y")
        for x, y in ((23, 17 + bob), (24, 17 + bob)):
            cv.feat(x, y, "u")
        for x in (23, 24, 25):
            cv.feat(x, 20 + bob, "x")
        for x, y in ((9, 16 + bob), (10, 15 + bob), (11, 15 + bob), (13, 16 + bob), (7, 19 + bob)):
            cv.feat(x, y, "o")
        for x, y in ((13, 30 + bob), (12, 34 + bob)):
            cv.feat(x, y, "t"); cv.feat(x + 1, y, "s")
        for y in range(25, 28):
            cv.feat(17, y + bob, "a")
        return cv.art()

    # front, back and the attack poses are all square-on
    tube(cv, [(12, 36 + bob), (11.6, 41), (11.2, 46.4 - lift[0])], 6.2, PEAT, "legl", 1)
    tube(cv, [(20, 36 + bob), (20.4, 41), (20.8, 46.4 - lift[1])], 6.2, PEAT, "legr", 1)
    blob(cv, 16, 27 + bob, 10.4, 11.2, PEAT, "torso", 2)
    back = view == "back"
    if back:
        blob(cv, 16, 13.5 + bob, 5.4, 5.2, PEAT, "head", 3)
        blob(cv, 16, 22 + bob, 11.6, 8.4, MOSS, "mantle", 4, clip=lambda x, y: y <= 28 + bob)
    else:
        blob(cv, 16, 19.5 + bob, 11.8, 5.2, MOSS, "mantle", 3, clip=lambda x, y: y <= 21 + bob)
        blob(cv, 16, 14 + bob, 5.4, 5.4, PEAT, "head", 4)
    if pose == "windup":
        tube(cv, [(6.5, 20), (4.5, 13), (5.5, 6)], 5.0, PEAT, "arml", 5)
        tube(cv, [(25.5, 20), (27.5, 13), (26.5, 6)], 5.0, PEAT, "armr", 5)
        blob(cv, 5.5, 4.8, 3.6, 3.4, PEAT, "fistl", 6)
        blob(cv, 26.5, 4.8, 3.6, 3.4, PEAT, "fistr", 6)
    elif pose == "strike":
        tube(cv, [(6.5, 21), (7.5, 25), (10, 28)], 5.4, PEAT, "arml", 5)
        tube(cv, [(25.5, 21), (24.5, 25), (22, 28)], 5.4, PEAT, "armr", 5)
        blob(cv, 9.5, 29.5, 4.8, 4.6, PEAT, "fistl", 6)
        blob(cv, 22.5, 29.5, 4.8, 4.6, PEAT, "fistr", 6)
    else:
        sl, sr = swing if not back else (swing[1], swing[0])
        tube(cv, [(6.5, 20 + bob), (4.6, 29 + bob), (4.4, 36 + bob + sl)], 5.0, PEAT, "arml", 5)
        tube(cv, [(25.5, 20 + bob), (27.4, 29 + bob), (27.6, 36 + bob + sr)], 5.0, PEAT, "armr", 5)
        blob(cv, 4.6, 38.2 + bob + sl, 3.3, 3.0, PEAT, "fistl", 6)
        blob(cv, 27.4, 38.2 + bob + sr, 3.3, 3.0, PEAT, "fistr", 6)
    cv.finish()
    if back:
        for x, y in ((12, 19), (13, 18), (18, 18), (19, 19), (16, 25), (10, 24), (22, 24)):
            cv.feat(x, y + bob, "o")
        for y in range(31, 35):
            cv.feat(16, y + bob, "a")
        cv.feat(12, 32 + bob, "t"); cv.feat(13, 32 + bob, "s")
        return cv.art()
    # the face: two lamp eyes, a dark mouth that opens to swing
    for ex in (12, 18):
        cv.feat(ex, 13 + bob, "y"); cv.feat(ex + 1, 13 + bob, "y")
        cv.feat(ex, 14 + bob, "u"); cv.feat(ex + 1, 14 + bob, "u")
    mouth = [(14, 17), (15, 17), (16, 17), (17, 17)]
    if pose:
        mouth += [(15, 18), (16, 18)]
    for x, y in mouth:
        cv.feat(x, y + bob, "x")
    # moss on the crown, pebbles and cracks in the peat
    for x, y in ((14, 9), (15, 9), (16, 9), (17, 9), (15, 8), (16, 8), (13, 10), (18, 10)):
        cv.feat(x, y + bob, "o" if x < 16 else "n")
    for x, y in ((10, 27), (19, 31), (13, 34)):
        cv.feat(x, y + bob, "t"); cv.feat(x + 1, y + bob, "s")
    for x, y in ((15, 24), (15, 25), (16, 26), (20, 27), (20, 28), (11, 30), (11, 31)):
        cv.feat(x, y + bob, "a")
    return cv.art()


ZOMBIE_FRONT = [mirewalker("front", 0), mirewalker("front", 1)]
ZOMBIE_SIDE = [mirewalker("side", 0), mirewalker("side", 1)]
ZOMBIE_BACK = [mirewalker("back", 0), mirewalker("back", 1)]
ZOMBIE_ATTACK = [mirewalker("front", 0, "windup"), mirewalker("front", 1, "strike")]
ZOMBIE = ZOMBIE_FRONT + ZOMBIE_SIDE + ZOMBIE_BACK + ZOMBIE_ATTACK

# ---- the Puffcap (MOB_CREEPER) -------------------------------------------------------
#
# Its attack frames are the fuse: the first swells the cap and squeezes its
# eyes shut, the second is the instant before it bursts -- cap at full width,
# spots lit, cracks of light across it and spores already loose.

CAP, STEM, GILL = "abcd", "efg", "ka"


def puffcap(view, step, swell=0):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    side = view == "side"
    capr = (14.2, 15.4, 16.0)[swell]
    capy = (16.5, 18.0, 19.0)[swell]
    stemr = (6.6 if side else 7.4, 9.0, 10.6)[swell]
    # feet
    if side:
        fx = ((10.5, 20.5) if step == 0 else (14.0, 18.0))
        fl = (0, 0) if step == 0 else (0, 2)
    else:
        fx = (11.6, 20.4)
        fl = (2, 0) if step == 0 else (0, 2)
    for i in range(2):
        blob(cv, fx[i], 45.6 - fl[i], 3.3, 2.3, STEM, "foot%d" % i, 1 + i * 0.1)
    blob(cv, 16, 34 + bob, stemr, 10.4, STEM, "stem", 2)
    top = 21 + bob
    blob(cv, 16, top + 1, capr - 2.2, 2.6, GILL, "gill", 3)
    blob(cv, 16, top, capr, capy, CAP, "cap", 4, clip=lambda x, y: y <= top)
    blob(cv, 16, top, capr, 2.4, CAP, "cap", 4, clip=lambda x, y: y > top, lift=-0.25)
    cv.casts["cap"] = 2
    cv.finish()
    # spots: fewer and larger on the back, so the two read differently
    spots = {"front": [(9, 12, 2.2), (17, 8, 2.4), (23.5, 14, 2.0), (13, 18.5, 1.5), (21, 19.5, 1.4)],
             "side":  [(10, 11, 2.2), (18, 9, 2.0), (24, 16, 2.2), (14, 17.5, 1.6)],
             "back":  [(11, 10, 2.6), (21, 11, 2.4), (16, 17, 2.0), (6.5, 18, 1.4), (26, 18.5, 1.4)]}[view]
    grow = (0.0, 0.7, 1.2)[swell]
    for sx, sy, r in spots:
        sy2 = top - (top - (sy + bob)) * (capy / 16.5)
        sx2 = 16 + (sx - 16) * (capr / 14.2)
        if swell == 2:
            disc(cv, sx2, sy2, r + grow, "y", "t")
        else:
            disc(cv, sx2, sy2, r + grow, "t", "s")
    if swell == 2:
        # cracks of light between the spots, and spores already loose
        for x, y in ((14, 13), (15, 14), (15, 15), (16, 16), (20, 12), (21, 11), (8, 16), (9, 17),
                     (24, 19), (25, 18), (12, 7), (11, 6)):
            if cv.c[y + bob][x] is not None:
                cv.feat(x, y + bob, "y")
        for x, y in ((1, 4), (30, 6), (2, 13), (29, 2), (0, 22), (31, 24), (5, 0), (26, 1)):
            if cv.c[y][x] is None:
                cv.feat(x, y, "s")
    if view == "back":
        return cv.art()
    ey = 28 + bob
    if side:
        eyes = [19.6]
    else:
        eyes = [12.5, 18.5]
    for ex in eyes:
        ex = int(ex)
        if swell:
            cv.feat(ex - 1, ey + 1, "x"); cv.feat(ex, ey + 1, "x"); cv.feat(ex + 1, ey + 1, "x")
            cv.feat(ex - 1, ey, "x") if ex < 16 else cv.feat(ex + 1, ey, "x")
        else:
            cv.feat(ex, ey, "x"); cv.feat(ex + 1, ey, "x")
            cv.feat(ex, ey + 1, "x"); cv.feat(ex + 1, ey + 1, "x")
            cv.feat(ex, ey, "g")
    if side:
        cv.feat(20, 32 + bob, "x"); cv.feat(21, 32 + bob, "x")
    else:
        mx = [15, 16] if not swell else [14, 15, 16, 17]
        for x in mx:
            cv.feat(x, 32 + bob, "x")
        if swell:
            cv.feat(15, 33 + bob, "x"); cv.feat(16, 33 + bob, "x")
    return cv.art()


CREEPER_FRONT = [puffcap("front", 0), puffcap("front", 1)]
CREEPER_SIDE = [puffcap("side", 0), puffcap("side", 1)]
CREEPER_BACK = [puffcap("back", 0), puffcap("back", 1)]
CREEPER_ATTACK = [puffcap("front", 0, 1), puffcap("front", 0, 2)]
CREEPER = CREEPER_FRONT + CREEPER_SIDE + CREEPER_BACK + CREEPER_ATTACK

# ---- the Birchling (MOB_SKELETON) -----------------------------------------------------
#
# An archer: the attack frames are the draw, bow square to you with the arrow's
# point a bright diamond at its middle, and the release, the drawing arm flung
# back.

BIRCH, BOW, LEAF = "abcd", "efh", "lm"


def birchling(view, step, pose=None):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    lift = (2, 0) if step == 0 else (0, 2)
    sw = (2, -2) if step == 0 else (-2, 2)
    side = view == "side"
    back = view == "back"
    if side:
        if step == 0:
            tube(cv, [(14.6, 31), (12.5, 39), (10.8, 46.4)], 3.4, BIRCH, "legb", 1, lift=-0.15)
            tube(cv, [(16.4, 31), (19.0, 39), (21.0, 46.4)], 3.4, BIRCH, "legf", 2)
        else:
            tube(cv, [(15.0, 31), (15.0, 39), (15.0, 46.4)], 3.4, BIRCH, "legb", 1, lift=-0.15)
            tube(cv, [(16.4, 31), (18.4, 38), (17.6, 44.4)], 3.4, BIRCH, "legf", 2)
        blob(cv, 15.6, 23 + bob, 4.0, 8.6, BIRCH, "torso", 3)
        tube(cv, [(15.8, 13 + bob), (16.0, 16 + bob)], 2.4, BIRCH, "neck", 3)
        for pts in ([(15, 5), (13, 1.2)], [(17.5, 4), (18.6, 0.6)]):
            tube(cv, [(x, y + bob) for x, y in pts], 1.4, BOW, "twig", 3.5)
        blob(cv, 17.2, 9 + bob, 4.3, 6.3, BIRCH, "head", 4)
        hx = 19 + sw[0]
        tube(cv, [(16, 16 + bob), (17.4, 24 + bob), (hx, 31 + bob)], 2.8, BIRCH, "arm", 5)
        tube(cv, [(21.6, 19 + bob), (24.6, 31 + bob), (21.6, 43 + bob)], 2.0, BOW, "bow", 6)
        cv.finish()
        for y in range(19, 44):
            if cv.c[y + bob][21] is None:
                cv.feat(21, y + bob, "d")
        cv.feat(21, 9 + bob, "d"); cv.feat(21, 10 + bob, "c")
        cv.feat(19, 7 + bob, "x"); cv.feat(20, 7 + bob, "x")
        cv.feat(19, 8 + bob, "x"); cv.feat(20, 8 + bob, "g")
        cv.feat(19, 9 + bob, "x"); cv.feat(20, 9 + bob, "x")
        cv.feat(19, 12 + bob, "k"); cv.feat(20, 12 + bob, "k")
        cv.feat(13, 1 + bob, "m"); cv.feat(12, 1 + bob, "l"); cv.feat(19, 0 + bob, "m")
        for x, y in ((14, 19), (15, 19), (16, 24), (17, 24), (14, 28), (12, 37), (19, 40), (17, 27)):
            cv.feat(x, y + bob, "k")
        return cv.art()

    # square-on: front, back, and the two shots
    tube(cv, [(13.4, 31 + bob), (13.0, 39), (12.6, 46.4 - lift[0])], 3.4, BIRCH, "legl", 1)
    tube(cv, [(18.6, 31 + bob), (19.0, 39), (19.4, 46.4 - lift[1])], 3.4, BIRCH, "legr", 1)
    blob(cv, 16, 23 + bob, 5.4, 8.8, BIRCH, "torso", 2)
    tube(cv, [(16, 13 + bob), (16, 16 + bob)], 2.6, BIRCH, "neck", 2)
    for pts in ([(14, 4.5), (11.6, 1.0)], [(16, 3.5), (16.4, 0.4)], [(18, 4.5), (20.6, 1.2)]):
        tube(cv, [(x, y + bob) for x, y in pts], 1.4, BOW, "twig", 2.5)
    blob(cv, 16, 9 + bob, 4.7, 6.4, BIRCH, "head", 4)
    if pose == "draw":
        tube(cv, [(10.6, 16), (10.0, 21), (14.6, 23.5)], 2.8, BIRCH, "arml", 5)
        tube(cv, [(21.4, 16), (22.0, 21), (17.4, 23.0)], 2.8, BIRCH, "armr", 5)
        tube(cv, [(16, 11.5), (16.6, 23), (16, 34.5)], 2.2, BOW, "bow", 6)
    elif pose == "loose":
        tube(cv, [(10.6, 16), (10.0, 21), (14.6, 23.5)], 2.8, BIRCH, "arml", 5)
        tube(cv, [(21.4, 16), (25.4, 14), (29.0, 9.5)], 2.8, BIRCH, "armr", 5)
        tube(cv, [(16, 11.5), (16.6, 23), (16, 34.5)], 2.2, BOW, "bow", 6)
    else:
        sl, sr = sw if not back else (sw[1], sw[0])
        tube(cv, [(10.6, 16 + bob), (9.2, 25 + bob), (9.6, 32 + bob + sl)], 2.8, BIRCH, "arml", 5)
        tube(cv, [(21.4, 16 + bob), (22.8, 25 + bob), (22.4, 32 + bob + sr)], 2.8, BIRCH, "armr", 5)
        bx = 25.0 if not back else 7.0
        bend = 2.8 if not back else -2.8
        tube(cv, [(bx, 19 + bob), (bx + bend, 31 + bob), (bx, 43 + bob)], 2.0, BOW, "bow",
             6 if not back else 0)
    cv.finish()
    # the string, wherever nothing covers it
    if pose is None:
        sx = 24 if not back else 8
        for y in range(19, 44):
            if cv.c[y + bob][sx] is None:
                cv.feat(sx, y + bob, "d")
    for x, y in ((11, 1), (12, 0), (16, 0), (21, 1), (20, 0)):
        cv.feat(x, y + bob, "m" if x != 12 else "l")
    for x, y in ((13, 19), (14, 19), (18, 22), (19, 22), (14, 26), (15, 26), (18, 28),
                 (13, 36), (19, 38), (12, 42), (13, 42)):
        cv.feat(x, y + bob, "k")
    if pose is None:
        for x, y in ((9, 21), (23, 24), (9, 28)):
            cv.feat(x, y + bob, "k")
    if back:
        cv.feat(14, 6 + bob, "k"); cv.feat(15, 6 + bob, "k"); cv.feat(17, 10 + bob, "k")
        return cv.art()
    for ex in (13, 17):
        for y in (7, 8, 9):
            cv.feat(ex, y + bob, "x"); cv.feat(ex + 1, y + bob, "x")
    cv.feat(14, 8 + bob, "g"); cv.feat(17, 8 + bob, "g")
    cv.feat(15, 12 + bob, "k"); cv.feat(16, 12 + bob, "k"); cv.feat(17, 13 + bob, "k")
    if pose == "draw":
        cv.feat(16, 22, "d"); cv.feat(15, 23, "c"); cv.feat(17, 23, "c"); cv.feat(16, 23, "d")
        cv.feat(16, 24, "b")
    return cv.art()


SKELETON_FRONT = [birchling("front", 0), birchling("front", 1)]
SKELETON_SIDE = [birchling("side", 0), birchling("side", 1)]
SKELETON_BACK = [birchling("back", 0), birchling("back", 1)]
SKELETON_ATTACK = [birchling("front", 0, "draw"), birchling("front", 0, "loose")]
SKELETON = SKELETON_FRONT + SKELETON_SIDE + SKELETON_BACK + SKELETON_ATTACK

# ---- the villager ------------------------------------------------------------------

SKIN, HAT, TUNIC, TROU = "abcd", "hij", "lef", "pq"


def villager(view, step):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    side = view == "side"
    back = view == "back"
    if side:
        if step == 0:
            tube(cv, [(14.4, 37), (12.6, 41.5), (11.2, 44.6)], 4.4, TROU, "legb", 1, lift=-0.1)
            tube(cv, [(17.0, 37), (19.0, 41.5), (20.6, 44.6)], 4.4, TROU, "legf", 1.5)
            blob(cv, 11.2, 45.8, 2.8, 1.9, "xp", "bootb", 1.2)
            blob(cv, 21.4, 45.8, 2.9, 1.9, "xp", "bootf", 1.7)
        else:
            tube(cv, [(15.0, 37), (15.0, 41.5), (15.0, 44.6)], 4.4, TROU, "legb", 1, lift=-0.1)
            tube(cv, [(17.0, 37), (18.0, 40.5), (17.6, 43.0)], 4.4, TROU, "legf", 1.5)
            blob(cv, 15.6, 45.8, 2.9, 1.9, "xp", "bootb", 1.2)
            blob(cv, 18.4, 43.8, 2.9, 1.9, "xp", "bootf", 1.7)
        slab(cv, 11.6, 21.5 + bob, 20.6, 38.4 + bob, TUNIC, "torso", 2, corner=2.2)
        blob(cv, 16.5, 17 + bob, 5.4, 5.8, SKIN, "head", 4)
        tube(cv, [(16, 23 + bob), (16.8 + sw_side(step), 28 + bob), (17.4 + 2 * sw_side(step), 32 + bob)],
             4.0, TUNIC, "arm", 5)
        blob(cv, 17.6 + 2 * sw_side(step), 33.8 + bob, 2.1, 2.1, SKIN, "hand", 6)
        blob(cv, 16, 13 + bob, 11.0, 1.9, HAT, "brim", 7)
        blob(cv, 15.6, 10.5 + bob, 5.6, 4.8, HAT, "crown", 7, clip=lambda x, y: y <= 12 + bob)
        cv.casts["brim"] = 1
        cv.finish()
        for y in range(14, 19):
            cv.feat(12, y + bob, "k"); cv.feat(13, y + bob, "k")
        cv.feat(11, 14 + bob, "k"); cv.feat(14, 14 + bob, "k")
        cv.feat(14, 17 + bob, "b")                     # ear
        cv.feat(19, 16 + bob, "x"); cv.feat(19, 17 + bob, "x")
        cv.feat(22, 17 + bob, "c"); cv.feat(22, 18 + bob, "b")   # nose
        cv.feat(20, 18 + bob, "r")
        cv.feat(20, 20 + bob, "r"); cv.feat(21, 20 + bob, "r")
        for x in range(12, 21):
            cv.feat(x, 11 + bob, "l")
        cv.feat(13, 10 + bob, "j"); cv.feat(12, 9 + bob, "j")
        for x in range(12, 21):
            cv.feat(x, 33 + bob, "p")
        return cv.art()

    lift = (2, 0) if step == 0 else (0, 2)
    tube(cv, [(13.2, 37 + bob), (13.0, 41), (12.8, 44.4 - lift[0])], 4.6, TROU, "legl", 1)
    tube(cv, [(18.8, 37 + bob), (19.0, 41), (19.2, 44.4 - lift[1])], 4.6, TROU, "legr", 1)
    blob(cv, 12.7, 45.8 - lift[0], 3.0, 1.9, "xp", "bootl", 1.2)
    blob(cv, 19.3, 45.8 - lift[1], 3.0, 1.9, "xp", "bootr", 1.2)
    slab(cv, 9.6, 21.5 + bob, 22.4, 38.6 + bob, TUNIC, "torso", 2, corner=2.4)
    sl, sr = ((2, -1) if step == 0 else (-1, 2))
    if back:
        sl, sr = sr, sl
    tube(cv, [(10.2, 23 + bob), (8.6, 28 + bob), (8.2, 31 + bob + sl)], 4.2, TUNIC, "arml", 3)
    tube(cv, [(21.8, 23 + bob), (23.4, 28 + bob), (23.8, 31 + bob + sr)], 4.2, TUNIC, "armr", 3)
    blob(cv, 8.2, 33.4 + bob + sl, 2.3, 2.2, SKIN, "handl", 4)
    blob(cv, 23.8, 33.4 + bob + sr, 2.3, 2.2, SKIN, "handr", 4)
    blob(cv, 16, 16.8 + bob, 6.0, 6.0, SKIN, "head", 5)
    blob(cv, 9.9, 17.4 + bob, 1.4, 1.8, SKIN, "earl", 4.9)
    blob(cv, 22.1, 17.4 + bob, 1.4, 1.8, SKIN, "earr", 4.9)
    blob(cv, 16, 12.6 + bob, 11.6, 2.5, HAT, "brim", 7)
    blob(cv, 16, 10.4 + bob, 6.4, 5.2, HAT, "crown", 7.5, clip=lambda x, y: y <= 11 + bob)
    cv.casts["brim"] = 2
    cv.finish()
    for x in range(10, 22):
        if cv.c[10 + bob][x] is not None and cv.c[10 + bob][x][2] == "crown":
            cv.feat(x, 10 + bob, "l")
    cv.feat(19, 9 + bob, "j"); cv.feat(20, 8 + bob, "j"); cv.feat(20, 9 + bob, "i")
    # tunic: belt and buckle, a lit collar
    for x in range(10, 22):
        cv.feat(x, 33 + bob, "p")
    if back:
        for y in range(14, 22):
            for x in range(11, 21):
                v = cv.c[y + bob][x]
                if v is not None and v[2] in ("head",):
                    cv.feat(x, y + bob, "k" if x < 18 else "x")
        cv.feat(15, 22 + bob, "c"); cv.feat(16, 22 + bob, "b")
        return cv.art()
    cv.feat(15, 33 + bob, "j"); cv.feat(16, 33 + bob, "i")
    cv.feat(14, 22 + bob, "f"); cv.feat(17, 22 + bob, "f"); cv.feat(15, 23 + bob, "f")
    cv.feat(16, 23 + bob, "f"); cv.feat(15, 22 + bob, "c"); cv.feat(16, 22 + bob, "b")
    # the face: hair at the temples, eyes with a glint, cheeks, a smile
    for y in (14, 15, 16):
        cv.feat(10, y + bob, "k"); cv.feat(21, y + bob, "k")
    cv.feat(11, 14 + bob, "k"); cv.feat(20, 14 + bob, "k")
    for ex in (13, 18):
        cv.feat(ex, 16 + bob, "x"); cv.feat(ex, 17 + bob, "x")
    cv.feat(12, 15 + bob, "b"); cv.feat(13, 15 + bob, "b")
    cv.feat(18, 15 + bob, "b"); cv.feat(19, 15 + bob, "b")
    cv.feat(12, 18 + bob, "r"); cv.feat(19, 18 + bob, "r")
    cv.feat(16, 18 + bob, "b")
    cv.feat(14, 19 + bob, "r"); cv.feat(15, 20 + bob, "r"); cv.feat(16, 20 + bob, "r")
    cv.feat(17, 19 + bob, "r")
    return cv.art()


def sw_side(step):
    return 2.0 if step == 0 else -2.0


VILLAGER_FRONT = [villager("front", 0), villager("front", 1)]
VILLAGER_SIDE = [villager("side", 0), villager("side", 1)]
VILLAGER_BACK = [villager("back", 0), villager("back", 1)]
VILLAGER = VILLAGER_FRONT + VILLAGER_SIDE + VILLAGER_BACK

# ---- the company man (Neo Tokyo, 2026-12-03) ------------------------------------------
#
# Same frame, size and walk as the villager: dark suit, white shirt, a tie, an
# ID badge clipped on the left chest on a blue lanyard, and a briefcase in the
# right hand that swings with it. Hair instead of the hat. The CEO is the same
# drawing in CEO_PAL: a black suit, gray hair and a gold tie.

SUIT, SHIRT, CASE, HAIR = "lef", "hi", "vw", "km"


def salaryman(view, step):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    side = view == "side"
    back = view == "back"
    if side:
        if step == 0:
            tube(cv, [(14.4, 37), (12.6, 41.5), (11.2, 44.6)], 4.2, "pq", "legb", 1, lift=-0.1)
            tube(cv, [(17.0, 37), (19.0, 41.5), (20.6, 44.6)], 4.2, "pq", "legf", 1.5)
            blob(cv, 11.0, 46.0, 3.0, 1.6, "pq", "bootb", 1.2)
            blob(cv, 21.6, 46.0, 3.1, 1.6, "pq", "bootf", 1.7)
        else:
            tube(cv, [(15.0, 37), (15.0, 41.5), (15.0, 44.6)], 4.2, "pq", "legb", 1, lift=-0.1)
            tube(cv, [(17.0, 37), (18.0, 40.5), (17.6, 43.0)], 4.2, "pq", "legf", 1.5)
            blob(cv, 15.8, 46.0, 3.1, 1.6, "pq", "bootb", 1.2)
            blob(cv, 18.6, 44.0, 3.1, 1.6, "pq", "bootf", 1.7)
        slab(cv, 11.8, 21.5 + bob, 20.4, 38.6 + bob, SUIT, "torso", 2, corner=2.0)
        blob(cv, 16.5, 16.6 + bob, 5.4, 5.8, "abcd", "head", 4)
        # hair: a neat cap over the crown and down the back of the head
        blob(cv, 15.6, 12.6 + bob, 5.8, 3.6, HAIR, "hair", 6, clip=lambda x, y: y <= 14 + bob)
        tube(cv, [(16, 23 + bob), (16.8 + sw_side(step), 28 + bob), (17.4 + 2 * sw_side(step), 32 + bob)],
             3.8, SUIT, "arm", 5)
        hx, hy = 17.6 + 2 * sw_side(step), 33.8 + bob
        blob(cv, hx, hy, 2.0, 2.0, "abcd", "hand", 6)
        # the briefcase hangs from the hand, seen end-on: narrow and tall
        slab(cv, hx - 2.4, hy + 1.2, hx + 2.6, hy + 7.4, CASE, "case", 5.5, corner=0.8)
        cv.finish()
        for y in range(13, 18):
            cv.feat(11, y + bob, "k"); cv.feat(12, y + bob, "k")
        cv.feat(13, 17 + bob, "b")                     # ear
        cv.feat(19, 16 + bob, "x"); cv.feat(19, 17 + bob, "x")
        cv.feat(22, 17 + bob, "c"); cv.feat(22, 18 + bob, "b")   # nose
        cv.feat(20, 18 + bob, "r")
        cv.feat(20, 20 + bob, "r"); cv.feat(21, 20 + bob, "r")
        # shirt collar and tie at the front edge of the jacket
        cv.feat(19, 22 + bob, "i"); cv.feat(20, 22 + bob, "i")
        for y in range(23, 29):
            cv.feat(20, y + bob, "t" if y > 23 else "u")
        cv.feat(19, 23 + bob, "i")
        # the badge on the chest, edge-on: a light sliver with its stripe
        cv.feat(18, 26 + bob, "g"); cv.feat(18, 27 + bob, "n"); cv.feat(18, 28 + bob, "g")
        # trousers start under the jacket hem
        for x in range(12, 20):
            cv.feat(x, 38 + bob, "p")
        cv.feat(int(hx), int(hy + 1), "p")              # the handle
        return cv.art()

    lift = (2, 0) if step == 0 else (0, 2)
    tube(cv, [(13.2, 37 + bob), (13.0, 41), (12.8, 44.4 - lift[0])], 4.4, "pq", "legl", 1)
    tube(cv, [(18.8, 37 + bob), (19.0, 41), (19.2, 44.4 - lift[1])], 4.4, "pq", "legr", 1)
    blob(cv, 12.6, 46.0 - lift[0], 3.1, 1.6, "pq", "bootl", 1.2)
    blob(cv, 19.4, 46.0 - lift[1], 3.1, 1.6, "pq", "bootr", 1.2)
    slab(cv, 9.8, 21.5 + bob, 22.2, 38.8 + bob, SUIT, "torso", 2, corner=2.2)
    sl, sr = ((2, -1) if step == 0 else (-1, 2))
    if back:
        sl, sr = sr, sl
    tube(cv, [(10.4, 23 + bob), (8.8, 28 + bob), (8.4, 31 + bob + sl)], 4.0, SUIT, "arml", 3)
    tube(cv, [(21.6, 23 + bob), (23.2, 28 + bob), (23.6, 31 + bob + sr)], 4.0, SUIT, "armr", 3)
    blob(cv, 8.4, 33.4 + bob + sl, 2.2, 2.1, "abcd", "handl", 4)
    blob(cv, 23.6, 33.4 + bob + sr, 2.2, 2.1, "abcd", "handr", 4)
    # The briefcase in his right hand: the viewer's left from the front, right
    # from behind. A broad flat case below the hand.
    if back:
        cx_, cy_ = 23.6, 33.4 + bob + sr
    else:
        cx_, cy_ = 8.4, 33.4 + bob + sl
    slab(cv, cx_ - 3.6, cy_ + 1.4, cx_ + 3.8, cy_ + 7.0, CASE, "case", 4.5, corner=0.9)
    blob(cv, 16, 16.6 + bob, 6.0, 6.0, "abcd", "head", 5)
    blob(cv, 9.9, 17.4 + bob, 1.4, 1.8, "abcd", "earl", 4.9)
    blob(cv, 22.1, 17.4 + bob, 1.4, 1.8, "abcd", "earr", 4.9)
    # hair: a short side-parted cut over the crown
    blob(cv, 16, 12.4 + bob, 6.6, 3.6, HAIR, "hair", 7, clip=lambda x, y: y <= 13 + bob)
    cv.finish()
    # trousers begin under the jacket hem
    for x in range(10, 22):
        cv.feat(x, 38 + bob, "p")
    # the briefcase: a handle and a clasp
    hx = int(cx_)
    cv.feat(hx - 1, int(cy_ + 1.4), "p"); cv.feat(hx, int(cy_ + 1.4), "p")
    cv.feat(hx, int(cy_ + 3.4), "g")
    if back:
        # the back of the head is hair, a collar of shirt above the jacket
        for y in range(13, 22):
            for x in range(10, 22):
                v = cv.c[y + bob][x] if 0 <= y + bob < MH else None
                if v is not None and v[2] in ("head",) and y <= 18:
                    cv.feat(x, y + bob, "m" if (x < 15 and y < 17) else "k")
        cv.feat(14, 22 + bob, "i"); cv.feat(15, 22 + bob, "i")
        cv.feat(16, 22 + bob, "i"); cv.feat(17, 22 + bob, "h")
        # the jacket's back seam
        for y in range(24, 37):
            cv.feat(16, y + bob, "l")
        return cv.art()
    # the side part and the hairline
    for y in (13, 14):
        cv.feat(10, y + bob, "k"); cv.feat(21, y + bob, "k")
    cv.feat(13, 12 + bob, "m"); cv.feat(14, 12 + bob, "m"); cv.feat(18, 13 + bob, "m")
    # the face: eyes, brows, cheeks, a smile
    for ex in (13, 18):
        cv.feat(ex, 16 + bob, "x"); cv.feat(ex, 17 + bob, "x")
    cv.feat(12, 15 + bob, "k"); cv.feat(13, 15 + bob, "k")
    cv.feat(18, 15 + bob, "k"); cv.feat(19, 15 + bob, "k")
    cv.feat(12, 18 + bob, "r"); cv.feat(19, 18 + bob, "r")
    cv.feat(16, 18 + bob, "b")
    cv.feat(14, 19 + bob, "r"); cv.feat(15, 20 + bob, "r"); cv.feat(16, 20 + bob, "r")
    cv.feat(17, 19 + bob, "r")
    # the shirt in the jacket's V, the collar points, the tie down the middle
    for y, (x0, x1) in zip(range(22, 29), [(13, 18), (13, 18), (14, 17), (14, 17), (15, 16), (15, 16), (15, 16)]):
        for x in range(x0, x1 + 1):
            cv.feat(x, y + bob, "i" if x not in (x0, x1) or y < 24 else "h")
    cv.feat(13, 22 + bob, "i"); cv.feat(18, 22 + bob, "i")
    cv.feat(15, 22 + bob, "u"); cv.feat(16, 22 + bob, "t")        # the knot
    for y in range(23, 31):
        cv.feat(15, y + bob, "u" if y < 27 else "t")
        cv.feat(16, y + bob, "t")
    cv.feat(15, 31 + bob, "t")
    # the lapels, lit on the left, dark on the right
    for y in range(23, 29):
        cv.feat(13 if y < 25 else 14, y + bob, "f")
        cv.feat(18 if y < 25 else 17, y + bob, "l")
    # buttons
    cv.feat(16, 32 + bob, "p"); cv.feat(16, 35 + bob, "p")
    # the ID badge on his left chest (the viewer's right), on a blue lanyard
    cv.feat(19, 23 + bob, "n"); cv.feat(20, 24 + bob, "n")
    for y in range(25, 29):
        for x in (19, 20, 21):
            cv.feat(x, y + bob, "g")
    cv.feat(19, 26 + bob, "n"); cv.feat(20, 26 + bob, "n")    # the photo stripe
    cv.feat(20, 27 + bob, "h"); cv.feat(21, 27 + bob, "h")    # the name line
    return cv.art()


SALARYMAN_FRONT = [salaryman("front", 0), salaryman("front", 1)]
SALARYMAN_SIDE = [salaryman("side", 0), salaryman("side", 1)]
SALARYMAN_BACK = [salaryman("back", 0), salaryman("back", 1)]
SALARYMAN = SALARYMAN_FRONT + SALARYMAN_SIDE + SALARYMAN_BACK

# The CEO: the same drawing, a black suit, gray hair, a gold tie. In order of
# PALETTES["salaryman"], entry for entry.
CEO_PAL = {
    "k": (150, 150, 158), "m": (204, 204, 210),          # gray hair
    "l": ( 16,  16,  20), "e": ( 30,  30,  38), "f": ( 58,  58,  70),   # black suit
    "p": ( 10,  10,  14), "q": ( 30,  30,  38),
    "t": (176, 128,  30), "u": (240, 200,  90),          # gold tie
    "v": ( 46,  28,  20), "w": ( 96,  58,  36),          # oxblood case
}

# ---- the shopkeeper -------------------------------------------------------------
#
# Front only: he stands in his corner and turns to whoever is in the room, so
# the renderer always draws this view. Two frames, a slow breath.


def keeper(step):
    cv = Canvas(MW, MH)
    bob = 1 if step else 0
    tube(cv, [(13.4, 37), (13.2, 41), (13.0, 44.4)], 4.4, "xp", "legl", 1)
    tube(cv, [(18.6, 37), (18.8, 41), (19.0, 44.4)], 4.4, "xp", "legr", 1)
    blob(cv, 12.8, 45.8, 3.0, 1.9, "xp", "bootl", 1.2)
    blob(cv, 19.2, 45.8, 3.0, 1.9, "xp", "bootr", 1.2)
    slab(cv, 9.4, 21.5 + bob, 22.6, 38.0 + bob, "lef", "torso", 2, corner=2.4)
    # The apron, from the chest to the knees, over the waistcoat.
    slab(cv, 11.2, 27.0 + bob, 20.8, 41.5, "pq", "apron", 2.6, corner=1.2)
    # Arms bent in, the hands folded over the apron.
    tube(cv, [(10.0, 23 + bob), (8.8, 27 + bob), (12.0, 31 + bob), (14.6, 31.6 + bob)],
         4.0, "lef", "arml", 3)
    tube(cv, [(22.0, 23 + bob), (23.2, 27 + bob), (20.0, 31 + bob), (17.4, 31.6 + bob)],
         4.0, "lef", "armr", 3.1)
    blob(cv, 14.8, 31.8 + bob, 2.3, 2.0, "abcd", "handl", 4)
    blob(cv, 17.2, 31.6 + bob, 2.3, 2.0, "abcd", "handr", 4.1)
    blob(cv, 16, 17.0 + bob, 6.0, 6.0, "abcd", "head", 5)
    blob(cv, 9.9, 17.6 + bob, 1.4, 1.8, "abcd", "earl", 4.9)
    blob(cv, 22.1, 17.6 + bob, 1.4, 1.8, "abcd", "earr", 4.9)
    # The tall cap, narrower at the top.
    slab(cv, 11.0, 3.0 + bob, 21.0, 12.4 + bob, "hij", "cap", 7, corner=1.4,
         clip=lambda x, y: abs(x + 0.5 - 16) <= 4.0 + (y - 3 - bob) * 0.12)
    cv.casts["cap"] = 1
    cv.finish()
    # The band at the cap's foot, and the tassel hanging off its right side.
    for x in range(11, 21):
        cv.feat(x, 11 + bob, "h")
    for (tx, ty) in ((19, 3), (20, 4), (21, 5), (21, 6), (21, 7), (22, 8)):
        cv.feat(tx, ty + bob, "g")
    cv.feat(21, 8 + bob, "g")
    # The shirt at the collar and the waistcoat's buttons.
    for y in range(22, 27):
        cv.feat(15, y + bob, "k"); cv.feat(16, y + bob, "k")
    cv.feat(14, 22 + bob, "k"); cv.feat(17, 22 + bob, "k")
    cv.feat(13, 25 + bob, "g"); cv.feat(18, 25 + bob, "g")
    # The apron's strings and pocket.
    cv.feat(12, 27 + bob, "q"); cv.feat(19, 27 + bob, "q")
    for x in range(14, 18):
        cv.feat(x, 36 + bob, "p")
    # The face: white brows and side hair, eyes, a broad moustache, a smile.
    for y in (14, 15, 16, 17):
        cv.feat(10, y + bob, "k"); cv.feat(21, y + bob, "k")
    cv.feat(12, 14 + bob, "k"); cv.feat(13, 14 + bob, "k")
    cv.feat(18, 14 + bob, "k"); cv.feat(19, 14 + bob, "k")
    for ex in (13, 18):
        cv.feat(ex, 16 + bob, "x"); cv.feat(ex, 17 + bob, "x")
    cv.feat(16, 18 + bob, "b")
    for x in range(12, 20):
        cv.feat(x, 19 + bob, "k")
    cv.feat(11, 20 + bob, "k"); cv.feat(12, 20 + bob, "k")
    cv.feat(19, 20 + bob, "k"); cv.feat(20, 20 + bob, "k")
    cv.feat(15, 21 + bob, "b"); cv.feat(16, 21 + bob, "b")
    return cv.art()


KEEPER = [keeper(0), keeper(1)]

# ---- the tools: 32 x 32, head up-right, haft down-left ---------------------------------
#
# The haft runs along x + y = 31 so the grip texel hand.cpp aims at, (7, 24),
# is on it; the sword's grip sits at (4, 27) for the same reason.

HEAD, HAFT = "ACFGH", "BDEI"


def pickaxe():
    cv = Canvas(32, 32)
    tube(cv, [(2.6, 29.4), (21.0, 11.0)], 3.4, HAFT, "haft", 1)
    tube(cv, [(7.0, 8.6), (14.0, 6.0), (20.6, 9.0), (24.6, 15.6), (23.6, 23.8)],
         lambda t: 1.8 + 3.9 * math.sin(math.pi * t) ** 0.7, HEAD, "head", 2)
    cv.finish()
    for x, y in ((18, 13), (19, 12), (20, 13), (19, 14), (21, 12)):
        if cv.c[y][x] is not None and cv.c[y][x][2] == "haft":
            cv.feat(x, y, "J")
    for k in range(3):
        x, y = 4 + k * 2, 27 - k * 2
        cv.feat(x, y, "J"); cv.feat(x + 1, y - 1, "D")
    return cv.art()


def sword():
    cv = Canvas(32, 32)
    blade = "BCEFH"
    tube(cv, [(8.6, 23.4), (27.6, 4.4)],
         lambda t: 4.8 if t < 0.8 else 4.8 - 3.8 * (t - 0.8) / 0.2, blade, "blade", 1, mode="bevel")
    tube(cv, [(7.8, 24.2), (3.6, 28.4)], 2.6, "ADI", "grip", 2)
    tube(cv, [(4.6, 19.8), (12.4, 27.6)], 2.8, "GJ", "guard", 3)
    blob(cv, 2.6, 29.4, 2.0, 2.0, "GJ", "pommel", 3)
    cv.finish()
    cv.feat(6, 26, "I"); cv.feat(5, 27, "D")
    return cv.art()


PICK = [pickaxe()]
SWORD = [sword()]

TIER_PALETTES = {
    "pick": [
        # head: edge, dark, mid, lit, highlight -- in slots 1, 3, 6, 7, 8
        [(48, 32, 16), (46, 30, 16), (88, 60, 32), (84, 56, 30), (122, 84, 46),
         (132, 92, 50), (170, 124, 72), (204, 160, 100), (160, 114, 64), (176, 150, 110)],
        [(44, 46, 52), (46, 30, 16), (86, 90, 96), (84, 56, 30), (122, 84, 46),
         (124, 128, 134), (160, 164, 168), (198, 200, 204), (160, 114, 64), (176, 150, 110)],
        [(54, 58, 66), (46, 30, 16), (120, 126, 136), (84, 56, 30), (122, 84, 46),
         (176, 182, 190), (214, 218, 224), (248, 250, 252), (160, 114, 64), (176, 150, 110)],
        [(14, 58, 66), (46, 30, 16), (28, 128, 136), (84, 56, 30), (122, 84, 46),
         (58, 192, 196), (124, 230, 228), (210, 255, 252), (160, 114, 64), (176, 150, 110)],
    ],
    "sword": [
        # blade in 2, 3, 5, 6, 8; grip 1, 4, 9; guard 7, 10
        [(40, 26, 14), (56, 38, 20), (98, 68, 38), (78, 50, 28), (138, 98, 56),
         (176, 130, 78), (150, 110, 40), (210, 168, 112), (120, 80, 44), (214, 172, 84)],
        [(40, 26, 14), (50, 52, 58), (92, 96, 102), (78, 50, 28), (130, 134, 140),
         (166, 170, 174), (150, 110, 40), (204, 206, 210), (120, 80, 44), (214, 172, 84)],
        [(40, 26, 14), (60, 64, 72), (124, 130, 140), (78, 50, 28), (180, 186, 194),
         (218, 222, 228), (150, 110, 40), (252, 252, 255), (120, 80, 44), (214, 172, 84)],
        [(40, 26, 14), (16, 62, 70), (30, 132, 140), (78, 50, 28), (62, 196, 200),
         (128, 232, 230), (150, 110, 40), (214, 255, 252), (120, 80, 44), (214, 172, 84)],
    ],
}

# ---- the first-person arm: 24 x 58 ------------------------------------------------------
#
# Twice the texel density of the 10x27 one it replaces, so hand.cpp draws it at
# half the tools' texel size (SCALE S where the tools take 2 * S) and it comes out
# a little larger on the panel than before, with twice the detail. A fist seen
# from the back, knuckles up, thumb wrapped across on the right; a leather cuff;
# a denim sleeve that runs off the bottom of the cell, which is left open so no
# edge is drawn where the arm leaves the panel. The palm texel, where the tool's
# haft crosses, is (12, 12): the thumb's knuckle, over the curled fingers.

SKN, SLV, CUF = "abcd", "efg", "hi"
HAND_PALM = (12, 12)


def hand():
    cv = Canvas(24, 58, open_bottom=True)
    slab(cv, 1.0, 31.0, 23.0, 58.0, SLV, "sleeve", 1, corner=1.0)
    slab(cv, 0.0, 26.5, 24.0, 32.5, CUF, "cuff", 2, corner=1.4, lift=0.1)
    slab(cv, 3.4, 18.0, 20.6, 28.0, SKN, "wrist", 1.5, corner=2.0)
    blob(cv, 11.6, 17.6, 10.6, 6.8, SKN, "back", 2)
    fingers = ((1.2, 7.4, 3.0), (6.1, 5.0, 3.1), (11.0, 4.2, 3.2), (15.9, 5.4, 3.3))
    for i, (x0, top, z) in enumerate(fingers):
        slab(cv, x0, top, x0 + 5.0, 14.2, SKN, "finger%d" % i, z, corner=2.3)
    tube(cv, [(22.6, 21.0), (20.6, 15.0), (16.0, 12.8), (11.0, 12.6)], 5.0, SKN, "thumb", 4)
    cv.finish()
    # a knuckle highlight on each finger, the thumbnail, a fold or two
    for x0, top, _ in fingers:
        y = int(top) + 1
        x = int(x0) + 1
        if cv.c[y][x] is not None and cv.c[y][x][2].startswith("finger"):
            cv.feat(x, y, "d"); cv.feat(x + 1, y, "d")
    for x, y in ((11, 11), (12, 11), (11, 12)):
        cv.feat(x, y, "d")
    cv.feat(10, 12, "k"); cv.feat(10, 13, "k")
    for x, y in ((6, 38), (7, 39), (8, 40), (16, 46), (17, 47), (18, 48)):
        cv.feat(x, y, "e")
    for x, y in ((6, 37), (7, 38), (16, 45), (17, 46)):
        cv.feat(x, y, "g")
    for x in range(2, 23, 4):
        cv.feat(x, 29, "h"); cv.feat(x, 30, "h")
    return cv.art()


HAND = [hand()]

HEART = ["""
..####....####..
.#dddd#..#bbbb#.
#dddddd##bbbbbb#
#dddddd##bbbbbb#
#ddddddbbbbbbbb#
#dddbbbbbbbbbbb#
#cbbbbbbbbbbbba#
.#bbbbbbbbbbba#.
.#cbbbbbbbbbaa#.
..#cbbbbbbbaa#..
...#cbbbbbaa#...
....#cbbbaa#....
.....#cbba#.....
......#ca#......
.......##.......
................
"""]

# ---- block items: 16 x 16, one per world::Block -------------------------------------
#
# 2026-12-02. A block in the hotbar, on the floor and in the hand is a modeled
# object made with the kit above, not its face texture stretched to a square: a
# turf clod, a log end, a snowball. Each material has its own palette of up to
# 15 colours, near its kInfo colour in content/blocks.h, and the sixteen differ
# in outline and in lightness as well as in hue, so none needs hue to be told
# apart (not every player sees hue the same, and fog flattens it first anyway):
#
#   darkest  bedrock  peaked crag, no shine
#            coal     round lump with a bright sheen
#            wood     log lying on its side, pale ringed end
#   mid      dirt     two-lobed clod and a crumb
#            leaves   open sprig on a twig, light through it
#            brick    two thick bricks stacked, offset
#            masonry  one cube, bevelled and dressed
#            grass    clod with a green cap and blades
#            stone    tall faceted boulder
#            lava     drooping glowing blob, dark crust
#   light    plank    three thin boards stacked
#            iron     low chunk with raised pale nuggets
#            torch    tall stick, flame on top
#            diamond  cut gem, point down
#            sand     low heap
#            snow     ball
#
# Features that must survive the hotbar (12 columns sampled from 16) are two
# texels wide; one-texel ones are only ever texture.

BLOCK_ORDER = ["grass", "dirt", "stone", "wood", "leaves", "coal", "iron", "sand",
               "snow", "brick", "plank", "masonry", "torch", "lava", "bedrock",
               "diamond", "glass", "neon", "sign",
               "glow"]

BLOCK_PALETTES = {
    "grass": [
        ("a", ( 66,  42,  22)), ("b", ( 98,  64,  34)), ("c", (134,  88,  48)),
        ("d", (164, 114,  68)),                                     # soil
        ("g", ( 34,  88,  30)), ("h", ( 54, 128,  42)), ("i", ( 82, 168,  62)),
        ("j", (120, 202,  84)),                                     # turf
        ("k", (172, 232, 122)),                                     # blade tips
    ],
    "dirt": [
        ("a", ( 58,  36,  18)), ("b", ( 90,  58,  32)), ("c", (122,  80,  44)),
        ("d", (150, 100,  56)), ("e", (178, 128,  80)),             # soil
        ("p", (108, 100,  90)), ("q", (156, 148, 134)),             # a pebble
    ],
    "stone": [
        ("a", ( 62,  66,  72)), ("b", ( 90,  94, 100)), ("c", (118, 122, 128)),
        ("d", (144, 148, 154)), ("e", (172, 176, 182)), ("f", (204, 208, 212)),
    ],
    "wood": [
        ("a", ( 36,  23,  12)), ("b", ( 60,  39,  22)), ("c", ( 88,  58,  34)),
        ("d", (116,  80,  48)),                                     # bark
        ("e", (138,  96,  56)), ("f", (176, 130,  80)), ("g", (210, 166, 110)),
        ("h", (232, 196, 140)),                                     # the cut end
        ("k", ( 92,  62,  34)),                                     # pith
    ],
    "leaves": [
        ("a", ( 18,  54,  20)), ("b", ( 32,  86,  32)), ("c", ( 46, 118,  42)),
        ("d", ( 68, 150,  56)), ("e", (108, 184,  82)),             # leaf
        ("t", ( 62,  40,  22)), ("u", (104,  72,  42)),             # twig
    ],
    "coal": [
        ("a", ( 12,  12,  16)), ("b", ( 26,  26,  32)), ("c", ( 42,  44,  52)),
        ("d", ( 64,  66,  76)),                                     # lump
        ("s", (128, 134, 150)), ("t", (204, 210, 226)),             # sheen
    ],
    "iron": [
        ("a", ( 76,  80,  86)), ("b", (104, 108, 114)), ("c", (132, 136, 142)),
        ("d", (160, 164, 170)),                                     # rock
        ("h", (120,  86,  60)), ("i", (168, 128,  94)), ("j", (210, 182, 148)),
        ("k", (244, 230, 202)),                                     # nuggets
    ],
    "sand": [
        ("a", (168, 144,  94)), ("b", (198, 178, 122)), ("c", (222, 202, 144)),
        ("d", (238, 222, 166)), ("e", (250, 240, 198)),             # heap
        ("s", (150, 126,  82)),                                     # grains
    ],
    "snow": [
        ("a", (140, 156, 184)), ("b", (182, 196, 222)), ("c", (212, 222, 240)),
        ("d", (234, 240, 250)), ("e", (252, 253, 255)),
    ],
    "brick": [
        ("a", ( 94,  46,  38)), ("b", (130,  70,  60)), ("c", (164,  94,  82)),
        ("d", (192, 120, 102)), ("e", (220, 154, 130)),             # brick
        ("p", ( 78,  38,  32)),                                     # pits
    ],
    "plank": [
        ("a", (128,  86,  44)), ("b", (162, 114,  60)), ("c", (196, 144,  82)),
        ("d", (218, 166, 100)), ("e", (240, 194, 130)),             # board
        ("g", (104,  70,  36)),                                     # gaps, grain
        ("r", (150, 104,  54)),                                     # end rings
    ],
    "masonry": [
        ("a", ( 48,  52,  66)), ("b", ( 68,  74,  90)), ("c", ( 92, 100, 118)),
        ("d", (116, 124, 142)), ("e", (148, 156, 174)),             # block
        ("m", ( 60,  64,  78)),                                     # chisel line
    ],
    "torch": [
        ("a", ( 54,  34,  18)), ("b", ( 90,  60,  32)), ("c", (130,  92,  52)),
        ("d", (164, 122,  74)),                                     # stick
        ("w", ( 66,  56,  48)),                                     # wrap
        ("e", (204,  96,  24)), ("f", (246, 154,  46)), ("g", (255, 208,  98)),
        ("h", (255, 246, 206)),                                     # flame
    ],
    "lava": [
        ("a", ( 66,  20,  10)), ("b", (118,  34,  14)),             # crust
        ("c", (186,  58,  20)), ("d", (228,  90,  28)), ("e", (250, 138,  46)),
        ("f", (255, 194,  94)), ("g", (255, 236, 170)),             # melt
    ],
    "bedrock": [
        ("a", ( 12,  13,  16)), ("b", ( 24,  26,  30)), ("c", ( 38,  40,  46)),
        ("d", ( 54,  56,  64)), ("e", ( 76,  78,  88)), ("f", (102, 104, 116)),
    ],
    "diamond": [
        ("a", ( 14,  70,  80)), ("b", ( 28, 116, 126)), ("c", ( 58, 172, 176)),
        ("d", (110, 232, 228)), ("e", (170, 248, 244)), ("f", (238, 255, 255)),
    ],
    # Neo Tokyo (2026-12-03)
    "glass": [
        ("a", ( 18,  22,  30)), ("b", ( 30,  40,  56)), ("c", ( 40,  52,  70)),
        ("d", ( 58,  76, 100)), ("e", ( 84, 104, 130)),             # pane
        ("s", (150, 176, 206)),                                     # sky streak
        ("m", ( 98, 104, 118)),                                     # mullion
    ],
    "neon": [
        ("a", ( 22,  28,  26)), ("b", ( 40,  50,  44)), ("c", ( 60,  72,  64)),
        ("d", ( 80,  94,  84)),                                     # backing
        ("g", (120, 200,  70)), ("h", (190, 255, 110)), ("i", (244, 255, 220)),
    ],
    "sign": [
        ("a", ( 32,  14,  30)), ("b", ( 52,  24,  46)), ("c", ( 74,  38,  66)),
        ("d", ( 98,  56,  88)),                                     # frame
        ("g", (150,  28, 112)), ("h", (210,  44, 160)), ("i", (252, 170, 226)),
    ],
    # The shop wall. Never carried (giveItem refuses it); drawn only so the
    # table indexed by material has a row for it.
    "glow": [
        ("a", ( 52,  38,  88)), ("b", (106,  84, 164)), ("c", (156, 130, 214)),
        ("d", (186, 162, 238)), ("e", (226, 212, 255)),             # tile
        ("m", ( 64,  46, 104)), ("h", (248, 244, 255)),             # grout, core
    ],
}


def _unit(v):
    n = math.sqrt(sum(c * c for c in v))
    return tuple(c / n for c in v)


def lam(normal):
    n = _unit(normal)
    return n[0] * LIGHT[0] + n[1] * LIGHT[1] + n[2] * LIGHT[2]


def inpoly(px, py, pts):
    inside = False
    j = len(pts) - 1
    for i in range(len(pts)):
        xi, yi = pts[i]
        xj, yj = pts[j]
        if (yi > py) != (yj > py) and px < (xj - xi) * (py - yi) / (yj - yi) + xi:
            inside = not inside
        j = i
    return inside


def poly(cv, pts, ramp, part, z, normal=None, t=None, lift=0.0, shade=None):
    """A flat facet: one tone from its normal (or t), or shade(x, y) per pixel."""
    if t is None and normal is not None:
        t = tone(lam(normal) + lift, len(ramp))
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    for y in range(int(min(ys)) - 1, int(max(ys)) + 2):
        for x in range(int(min(xs)) - 1, int(max(xs)) + 2):
            if inpoly(x + 0.5, y + 0.5, pts):
                cv.put(x, y, ramp, shade(x, y) if shade else t, part, z)


def rock(cv, cx, cy, rx, ry, ramp, part, z, facets, rough=(), lift=0.0,
         floor=None, crease=True, clip=None):
    """A faceted lump: an ellipsoid whose normal snaps to the nearest of
    `facets`, so it reads as cut planes rather than a smooth ball. `rough` is
    (k, amp, phase) terms on the outline's radius; `floor` cuts it flat on the
    row it rests on. With crease, each facet is its own part a hair nearer the
    viewer the more it faces him, so finish() darkens the far side of every
    edge between two facets: the crack that makes a facet read as a plane."""
    F = [_unit(f) for f in facets]
    for y in range(int(cy - ry * 1.8) - 1, int(cy + ry * 1.8) + 2):
        for x in range(int(cx - rx * 1.8) - 1, int(cx + rx * 1.8) + 2):
            if (clip and not clip(x, y)) or (floor is not None and y >= floor):
                continue
            nx, ny = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
            th = math.atan2(ny, nx)
            R = 1.0 + sum(a * math.cos(k * th + p) for k, a, p in rough)
            r2 = (nx * nx + ny * ny) / (R * R)
            if r2 > 1.0:
                continue
            n = (nx / R, ny / R, math.sqrt(max(0.0, 1.0 - r2)))
            k = max(range(len(F)), key=lambda i: F[i][0] * n[0] + F[i][1] * n[1]
                    + F[i][2] * n[2])
            f = F[k]
            d = f[0] * LIGHT[0] + f[1] * LIGHT[1] + f[2] * LIGHT[2] + lift
            if crease:
                cv.put(x, y, ramp, tone(d, len(ramp)), f"{part}:{k}", z + 0.01 * f[2])
            else:
                cv.put(x, y, ramp, tone(d, len(ramp)), part, z)


def leaf(cv, cx, cy, ang, ln, wd, ramp, part, z, lift=0.0):
    """A pointed leaf, a lens along `ang` (radians, 0 = right), domed across."""
    ca, sa = math.cos(ang), math.sin(ang)
    R = int(ln) + 2
    for y in range(int(cy) - R, int(cy) + R + 1):
        for x in range(int(cx) - R, int(cx) + R + 1):
            dx, dy = x + 0.5 - cx, y + 0.5 - cy
            u = (dx * ca + dy * sa) / ln          # -1 .. 1 along
            v = -dx * sa + dy * ca                # across, texels
            if abs(u) > 1.0:
                continue
            half = wd * (1.0 - u * u)
            if half <= 0 or abs(v) > half:
                continue
            s = v / half                          # -1 .. 1 across
            gx, gy = -sa * s, ca * s
            gz = math.sqrt(max(0.0, 1.0 - s * s)) + 0.25
            d = (gx * LIGHT[0] + gy * LIGHT[1] + gz * LIGHT[2]) / math.sqrt(
                gx * gx + gy * gy + gz * gz)
            cv.put(x, y, ramp, tone(d + lift, len(ramp)), part, z)


def box(cv, x0, y0, w, h, dx, dy, ramp, part, z, tones=(2, 3, 0)):
    """A block in three-quarter view: front face [x0, x0+w) x [y0, y0+h), the
    top receding up and right by (dx, dy), the right side beside it."""
    ft, tt, st = tones
    poly(cv, [(x0, y0), (x0 + w, y0), (x0 + w, y0 + h), (x0, y0 + h)], ramp, part, z, t=ft)
    poly(cv, [(x0, y0), (x0 + dx, y0 - dy), (x0 + w + dx, y0 - dy), (x0 + w, y0)],
         ramp, part, z, t=tt)
    poly(cv, [(x0 + w, y0), (x0 + w + dx, y0 - dy), (x0 + w + dx, y0 + h - dy),
              (x0 + w, y0 + h)], ramp, part, z, t=st)


def feats(cv, pts, glyph, only=None):
    """Authored pixels, each only where the canvas already holds `only` (a
    part prefix) or anything, so a mark never pokes past the outline."""
    for x, y in pts:
        if 0 <= x < cv.w and 0 <= y < cv.h:
            c = cv.c[y][x]
            if c is not None and (only is None or c[2].startswith(only)):
                cv.feat(x, y, glyph)


BI = 16                                   # every block item is BI x BI


def bi_grass():
    cv = Canvas(BI, BI)
    blob(cv, 8.0, 10.8, 7.4, 5.0, "abcd", "soil", 1, clip=lambda x, y: y <= 15)
    blob(cv, 4.6, 13.0, 3.4, 2.6, "abcd", "soil", 1, clip=lambda x, y: y <= 15)
    blob(cv, 8.0, 7.6, 7.0, 3.4, "ghij", "turf", 2)
    blob(cv, 4.0, 9.6, 1.6, 1.6, "ghij", "turf", 2)       # turf over the lip
    blob(cv, 11.4, 10.0, 1.4, 1.8, "ghij", "turf", 2)
    for i, (x, top, lean) in enumerate(((3.6, 3.0, -0.8), (6.6, 1.4, -0.3),
                                        (9.6, 2.2, 0.5), (12.6, 3.6, 1.0))):
        tube(cv, [(x, 7.0), (x + lean, top)], lambda t: 2.6 * (1 - t) + 0.8,
             "hij", "blade%d" % i, 3)
    cv.finish()
    feats(cv, [(6, 2), (6, 3), (9, 3), (10, 3), (3, 4)], "k", "blade")
    feats(cv, [(5, 13), (6, 13), (11, 13), (12, 12)], "a", "soil")
    return cv.art()


def bi_dirt():
    cv = Canvas(BI, BI)
    blob(cv, 8.8, 10.6, 6.4, 4.8, "abcde", "clod", 1, clip=lambda x, y: y <= 15)
    blob(cv, 5.4, 7.4, 4.2, 3.6, "abcde", "lobe", 2)
    blob(cv, 2.6, 13.6, 2.0, 1.8, "abcde", "crumb", 3, clip=lambda x, y: y <= 15)
    cv.finish()
    feats(cv, [(10, 8), (11, 8)], "q", "clod")
    feats(cv, [(10, 9), (11, 9)], "p", "clod")
    feats(cv, [(4, 6), (5, 6), (8, 12), (9, 12)], "e")
    feats(cv, [(12, 12), (13, 12), (7, 14)], "a")
    return cv.art()


ROCK_FACETS = [(0, 0, 1), (-0.7, -0.5, 0.6), (0.1, -0.9, 0.5), (0.75, -0.35, 0.55),
               (0.9, 0.3, 0.35), (-0.85, 0.35, 0.4), (0.0, 0.85, 0.5),
               (0.55, 0.6, 0.55), (-0.45, 0.55, 0.7), (-0.3, -0.2, 0.95)]


def bi_stone():
    cv = Canvas(BI, BI)
    rock(cv, 8.0, 8.8, 6.8, 6.6, "abcdef", "rock", 1, ROCK_FACETS,
         rough=((3, 0.06, 0.4), (5, 0.05, 1.3)), floor=16)
    cv.finish()
    return cv.art()


def bi_wood():
    cv = Canvas(BI, BI)
    # the trunk lies on its side, its cut end toward the viewer's left
    tube(cv, [(5.0, 9.0), (15.0, 8.0)], 10.0, "abcd", "bark", 1)
    blob(cv, 4.6, 9.0, 3.2, 5.0, "efgh", "end", 2, lift=0.25)
    cv.finish()
    # rings on the cut end, then bark furrows along the trunk
    for y in range(16):
        for x in range(16):
            c = cv.c[y][x]
            if c is None or c[2] != "end":
                continue
            e = math.sqrt(((x + 0.5 - 4.6) / 3.2) ** 2 + ((y + 0.5 - 9.0) / 5.0) ** 2)
            if e > 0.86:
                cv.feat(x, y, "c")                  # the bark rim round the cut
            elif 0.48 < e < 0.64:
                cv.feat(x, y, "f")                  # one growth ring
            elif e < 0.22:
                cv.feat(x, y, "k")
    for y, xs in ((5, range(8, 13)), (8, range(10, 15)), (11, range(7, 12)),
                  (13, range(11, 15))):
        feats(cv, [(x, y) for x in xs], "a", "bark")
    feats(cv, [(x, 6) for x in range(9, 13)] + [(x, 9) for x in range(11, 14)], "d",
          "bark")
    return cv.art()


def bi_leaves():
    cv = Canvas(BI, BI)
    tube(cv, [(2.0, 15.0), (6.0, 10.0), (11.0, 4.0)], lambda t: 2.2 - 0.8 * t,
         "tu", "twig", 1)
    for i, (x, y, a, ln, wd) in enumerate((
            (11.6, 3.4, -0.6, 4.4, 2.6), (4.6, 5.0, -2.2, 4.6, 2.6),
            (11.0, 10.6, 0.5, 4.4, 2.5), (5.0, 11.6, 2.6, 3.6, 2.2),
            (8.0, 6.6, -1.4, 3.6, 2.2))):
        leaf(cv, x, y, a, ln, wd, "abcde", "leaf%d" % i, 2 + i * 0.1, lift=0.12)
    cv.finish()
    return cv.art()


def bi_coal():
    cv = Canvas(BI, BI)
    rock(cv, 8.0, 10.0, 6.6, 5.4, "abcd", "lump", 1, ROCK_FACETS[:6] + ROCK_FACETS[7:],
         rough=((2, 0.04, 0.3), (4, 0.04, 2.0)), floor=16, lift=0.05)
    cv.finish()
    feats(cv, [(5, 7), (6, 7), (4, 8), (5, 8), (7, 6)], "s")
    feats(cv, [(5, 7), (6, 6)], "t")
    feats(cv, [(10, 9), (11, 9), (11, 10)], "s")
    return cv.art()


def bi_iron():
    cv = Canvas(BI, BI)
    rock(cv, 8.0, 11.0, 7.2, 4.8, "abcd", "rock", 1, ROCK_FACETS,
         rough=((3, 0.05, 1.1),), floor=16, lift=0.05)
    for i, (x, y, r) in enumerate(((5.0, 7.8, 2.2), (10.6, 8.6, 1.9), (8.0, 12.0, 1.8),
                                   (13.0, 12.2, 1.5), (3.0, 12.2, 1.4))):
        blob(cv, x, y, r, r, "hijk", "nug%d" % i, 2)
    cv.finish()
    return cv.art()


def bi_sand():
    cv = Canvas(BI, BI)
    # a heap: steep where it is high, spreading at the foot
    for y in range(16):
        for x in range(16):
            px, py = x + 0.5 - 8.0, y + 0.5
            top = 5.0 + 10.6 * (abs(px) / 7.8) ** 1.6
            if abs(px) > 7.8 or py < top:
                continue
            slope = 1.6 * 10.6 / 7.8 * (abs(px) / 7.8) ** 0.6
            nx = math.copysign(slope, px)
            n = _unit((nx * 0.7, -1.0 + 0.04 * (py - top), 0.9))
            d = n[0] * LIGHT[0] + n[1] * LIGHT[1] + n[2] * LIGHT[2]
            cv.put(x, y, "abcde", tone(d - 0.05, 5), "heap", 1)
    cv.finish()
    feats(cv, [(7, 9), (10, 11), (4, 13), (12, 14), (8, 13)], "s")
    feats(cv, [(6, 7), (5, 10), (9, 8)], "e")
    return cv.art()


def bi_snow():
    cv = Canvas(BI, BI)
    blob(cv, 8.0, 8.4, 7.0, 6.9, "abcde", "ball", 1, lift=0.08,
         clip=lambda x, y: y <= 14)
    blob(cv, 12.6, 5.2, 2.0, 1.8, "abcde", "clump", 2, lift=0.1)
    cv.finish()
    feats(cv, [(5, 4), (6, 4), (4, 5)], "e")
    feats(cv, [(9, 11), (10, 12), (6, 13)], "c")
    return cv.art()


def bi_brick():
    cv = Canvas(BI, BI)
    box(cv, 0.6, 10.0, 9.6, 5.4, 3.6, 2.6, "abcde", "low", 1, tones=(2, 3, 1))
    box(cv, 3.6, 4.6, 9.6, 5.4, 2.8, 2.6, "abcde", "high", 2, tones=(2, 3, 1))
    cv.finish()
    feats(cv, [(x, 10) for x in range(1, 10)] + [(x, 5) for x in range(4, 13)], "d")
    feats(cv, [(1, y) for y in range(11, 15)] + [(4, y) for y in range(6, 10)], "d")
    # the faces stay plain: any two marks on a block face read as eyes
    feats(cv, [(5, 4), (6, 4), (9, 3), (10, 3)], "e")
    feats(cv, [(x, 15) for x in range(2, 10)], "p", "low")
    return cv.art()


def bi_plank():
    cv = Canvas(BI, BI)
    boards = ((0.6, 12.6, 11.6, 2.8, 3.4, 2.0), (2.6, 9.6, 11.6, 2.8, 1.4, 1.6),
              (1.0, 6.6, 11.6, 2.8, 3.0, 2.0))
    for i, (x, y, w, h, dx, dy) in enumerate(boards):
        box(cv, x, y, w, h, dx, dy, "abcde", "board%d" % i, 1 + i, tones=(2, 4, 1))
    cv.finish()
    for i, (x, y, w, h, dx, dy) in enumerate(boards):
        y0 = int(y + 0.5)
        feats(cv, [(xx, y0) for xx in range(int(x) + 1, int(x + w))], "d", "board%d" % i)
        # one grain streak per board, staggered, so the stack never makes a face
        gx = int(x) + (2, 6, 4)[i]
        feats(cv, [(gx, y0 + 1), (gx + 1, y0 + 1), (gx + 2, y0 + 1)], "g", "board%d" % i)
    return cv.art()


def bi_masonry():
    cv = Canvas(BI, BI)
    box(cv, 1.0, 5.0, 10.6, 10.6, 3.8, 3.6, "abcde", "block", 1, tones=(2, 3, 0))
    cv.finish()
    # the dressed margin on the face and the bevel on every edge that faces the light
    feats(cv, [(x, 5) for x in range(1, 11)] + [(1, y) for y in range(5, 15)], "e")
    feats(cv, [(x, 6) for x in range(2, 11)] + [(2, y) for y in range(6, 15)], "d")
    feats(cv, [(x, 13) for x in range(3, 10)] + [(10, y) for y in range(7, 14)], "m")
    feats(cv, [(x, 4) for x in range(2, 13)], "e")
    return cv.art()


def bi_torch():
    cv = Canvas(BI, BI)
    tube(cv, [(8.0, 15.6), (8.0, 6.0)], 3.4, "abcd", "stick", 1)
    slab(cv, 6.0, 6.0, 10.0, 8.4, "w", "wrap", 2, corner=0.6)
    blob(cv, 8.0, 4.2, 2.8, 2.6, "efgh", "flame", 3, lift=0.2)
    tube(cv, [(8.0, 4.0), (7.6, 0.4)], lambda t: 3.2 * (1 - t) + 0.6, "efg", "tip", 3)
    cv.finish()
    feats(cv, [(7, 4), (8, 4), (7, 3), (8, 3)], "h")
    feats(cv, [(7, 5), (8, 5)], "g")
    return cv.art()


def bi_lava():
    cv = Canvas(BI, BI)
    # it glows from inside: the tone rises toward the core, not toward the light
    for y in range(16):
        for x in range(16):
            px, py = x + 0.5, y + 0.5
            a = ((px - 8.0) / 7.4) ** 2 + ((py - 11.6) / 4.2) ** 2
            b = ((px - 7.0) / 3.8) ** 2 + ((py - 7.0) / 3.6) ** 2
            c = ((px - 12.2) / 1.6) ** 2 + ((py - 6.4) / 2.0) ** 2
            m = min(a, b, c)
            if m > 1.0 or py > 15.9:
                continue
            core = 1.0 - min(a, b * 1.3)
            cv.put(x, y, "cdefg", int(core * 5.2), "melt", 1)
    cv.finish()
    feats(cv, [(3, 10), (4, 10), (4, 9), (11, 9), (12, 9), (12, 10), (13, 13), (14, 13),
               (5, 5), (6, 4)], "b")
    feats(cv, [(3, 11), (12, 11), (6, 5)], "a")
    return cv.art()


def bi_bedrock():
    cv = Canvas(BI, BI)
    rock(cv, 8.0, 10.0, 7.4, 6.8, "abcdef", "crag", 1, ROCK_FACETS,
         rough=((3, 0.22, -1.7), (5, 0.10, 0.6)), floor=16, lift=-0.08)
    cv.finish()
    return cv.art()


def bi_diamond():
    cv = Canvas(BI, BI)
    G = 6.0                                     # the girdle row
    # crown: the table and the four facets round it
    poly(cv, [(4.6, 2.0), (11.4, 2.0), (10.6, 4.0), (5.4, 4.0)], "abcdef", "table", 2, t=4)
    poly(cv, [(4.6, 2.0), (5.4, 4.0), (3.4, G), (0.6, G)], "abcdef", "crownL", 2, t=5)
    poly(cv, [(5.4, 4.0), (10.6, 4.0), (12.6, G), (3.4, G)], "abcdef", "crownF", 2, t=3)
    poly(cv, [(11.4, 2.0), (15.4, G), (12.6, G), (10.6, 4.0)], "abcdef", "crownR", 2, t=2)
    # pavilion, to the point
    poly(cv, [(0.6, G), (3.4, G), (8.0, 15.6)], "abcdef", "pavL", 1, t=3)
    poly(cv, [(3.4, G), (8.0, G), (8.0, 15.6)], "abcdef", "pavFL", 1, t=2)
    poly(cv, [(8.0, G), (12.6, G), (8.0, 15.6)], "abcdef", "pavFR", 1, t=1)
    poly(cv, [(12.6, G), (15.4, G), (8.0, 15.6)], "abcdef", "pavR", 1, t=0)
    cv.finish()
    feats(cv, [(5, 2), (6, 2), (5, 3)], "f")
    feats(cv, [(2, 6), (3, 6), (4, 7)], "f")
    feats(cv, [(x, 6) for x in range(5, 12)], "e")
    return cv.art()


def bi_glass():
    cv = Canvas(BI, BI)
    box(cv, 1.0, 5.0, 10.6, 10.6, 3.8, 3.6, "abcde", "pane", 1, tones=(1, 3, 0))
    cv.finish()
    # four panes split by a mullion cross, and a streak of sky on each upper pane
    feats(cv, [(6, y) for y in range(5, 15)] + [(x, 10) for x in range(1, 11)], "m")
    feats(cv, [(2, 8), (3, 7), (4, 6), (8, 8), (9, 7), (10, 6), (3, 8), (9, 8)], "s")
    return cv.art()


def bi_neon():
    cv = Canvas(BI, BI)
    box(cv, 1.0, 5.0, 10.6, 10.6, 3.8, 3.6, "abcd", "back", 1, tones=(1, 2, 0))
    cv.finish()
    # two lit tubes across the face: halo, glow and a white-hot core
    for ty in (7, 12):
        feats(cv, [(x, ty - 1) for x in range(2, 10)] + [(x, ty + 1) for x in range(2, 10)], "g")
        feats(cv, [(x, ty) for x in range(1, 11)], "h")
        feats(cv, [(x, ty) for x in range(3, 9)], "i")
    return cv.art()


def bi_sign():
    cv = Canvas(BI, BI)
    box(cv, 1.0, 5.0, 10.6, 10.6, 3.8, 3.6, "abcd", "frame", 1, tones=(1, 2, 0))
    cv.finish()
    # a square block glyph, lit
    ring = ([(x, 7) for x in range(3, 9)] + [(x, 12) for x in range(3, 9)]
            + [(3, y) for y in range(7, 13)] + [(8, y) for y in range(7, 13)])
    feats(cv, ring, "h")
    feats(cv, [(5, 9), (6, 9), (5, 10), (6, 10)], "i")
    feats(cv, [(x, 6) for x in range(3, 9)] + [(9, y) for y in range(7, 13)], "g")
    return cv.art()


def bi_glow():
    cv = Canvas(BI, BI)
    box(cv, 1.0, 5.0, 10.6, 10.6, 3.8, 3.6, "abcde", "block", 1, tones=(2, 3, 0))
    cv.finish()
    feats(cv, [(x, 5) for x in range(1, 11)] + [(1, y) for y in range(5, 15)], "e")
    feats(cv, [(x, 10) for x in range(2, 11)] + [(6, y) for y in range(6, 15)], "m")
    feats(cv, [(3, 7), (4, 7), (8, 7), (9, 7), (3, 12), (4, 12), (8, 12), (9, 12)], "h")
    return cv.art()


BLOCK_ITEMS = [bi_grass(), bi_dirt(), bi_stone(), bi_wood(), bi_leaves(), bi_coal(),
               bi_iron(), bi_sand(), bi_snow(), bi_brick(), bi_plank(), bi_masonry(),
               bi_torch(), bi_lava(), bi_bedrock(), bi_diamond(),
               bi_glass(), bi_neon(), bi_sign(),
               bi_glow()]


def check_block_order(root):
    """BLOCK_ORDER must be world::Block's order: sprites.h is indexed by it."""
    import re
    src = (root / "world.h").read_text(encoding="utf-8")
    m = re.search(r"enum Block : uint8_t \{(.*?)B_COUNT", src, re.S)
    if not m:
        sys.exit("make-sprites: could not find enum Block in src/world.h")
    body = re.sub(r"//[^\n]*", "", m.group(1))
    names = [n[2:].lower() for n in re.findall(r"\b(B_[A-Z]+)\b", body)]
    if names != BLOCK_ORDER:
        sys.exit(f"make-sprites: BLOCK_ORDER {BLOCK_ORDER} is not world::Block {names}")


SPRITES = {
    "heart": HEART,
    "zombie": ZOMBIE,
    "creeper": CREEPER,
    "skeleton": SKELETON,
    "villager": VILLAGER,
    "salaryman": SALARYMAN,
    "keeper": KEEPER,
    "pick": PICK,
    "sword": SWORD,
    "hand": HAND,
}

MOB_ORDER = ["zombie", "creeper", "skeleton"]

# How many views each family is drawn from, and how long one view's walk cycle
# is. Frames are view-major, so render.cpp finds view V's walk frame N at
# V * WALK + N, and everything from VIEWS * WALK onward is an attack pose
# reached from the mob's windup rather than from its stride.
VIEWS = {"zombie": 3, "creeper": 3, "skeleton": 3}
WALK  = {"zombie": 2, "creeper": 2, "skeleton": 2}


def parse(art, legend, name, idx):
    rows = [r for r in art.strip("\n").split("\n")]
    w = max(len(r) for r in rows)
    rows = [r.ljust(w, ".") for r in rows]
    out = []
    for y, row in enumerate(rows):
        line = []
        for x, ch in enumerate(row):
            if ch == ".":
                line.append(0)
            elif ch in legend:
                line.append(legend[ch])
            else:
                sys.exit(f"{name}[{idx}] row {y} col {x}: unknown glyph {ch!r}")
        out.append(line)
    return out, w, len(rows)


def block_item_grids():
    """[(grid, palette)] per world::Block, each grid BI x BI of indices."""
    out = []
    for name, art in zip(BLOCK_ORDER, BLOCK_ITEMS):
        pal = BLOCK_PALETTES[name]
        if len(pal) > 15:
            sys.exit(f"block item {name}: {len(pal)} colours, 15 at most")
        legend = {ch: i + 1 for i, (ch, _) in enumerate(pal)}
        g, w, h = parse(art, legend, "block item " + name, 0)
        if (w, h) != (BI, BI):
            sys.exit(f"block item {name}: {w}x{h}, not {BI}x{BI}")
        out.append((g, pal))
    return out


def block_item_grip(name, g):
    """(box, grip) for one item: the opaque bounds (x0, y0, x1, y1), inclusive,
    and the texel a hand holds it by, (col, row). A torch is held round its
    stick, 70% of the way down; everything else rests on the palm, so its grip
    is the bottom centre of the silhouette (the lowest two rows' opaque mean)."""
    cells = [(x, y) for y, row in enumerate(g) for x, v in enumerate(row) if v]
    if not cells:
        sys.exit(f"block item {name}: no opaque texel")
    xs = [x for x, _ in cells]
    ys = [y for _, y in cells]
    box = (min(xs), min(ys), max(xs), max(ys))
    if name == "torch":
        gy = box[1] + round(0.7 * (box[3] - box[1]))
        row = [x for x, y in cells if y == gy]
    else:
        gy = box[3]
        row = [x for x, y in cells if y >= box[3] - 1]
    mid = sum(row) / len(row)
    gx = min((x for x, y in cells if y == gy), key=lambda x: (abs(x - mid), x))
    if not g[gy][gx]:
        sys.exit(f"block item {name}: grip ({gx},{gy}) is not on the art")
    return box, (gx, gy)


def emit_block_items():
    items = block_item_grids()
    n = len(items)
    s = []
    s.append(
        "// ---- block items ----\n"
        "// One modeled 16x16 object per world::Block, in that enum's order (the\n"
        "// static_assert in render/sprites.cpp keeps it so): the hotbar icon, the\n"
        "// dropped item on the floor and, later, the block held in the hand all\n"
        "// draw this art. Each material has its own palette, index 0 transparent;\n"
        "// kBlockItemColours[mat] is how many entries it uses, the rest are zero.\n"
        f"constexpr int BLOCKITEM_N = {n};\n"
        f"constexpr int BLOCKITEM_W = {BI};\n"
        f"constexpr int BLOCKITEM_H = {BI};\n"
        "constexpr int BLOCKITEM_COLOURS = 16;\n\n")
    s.append(f"static const uint8_t kBlockItemColours[{n}] = {{ "
             + ", ".join(str(len(p) + 1) for _, p in items) + " };\n\n")
    s.append(f"static const uint8_t kBlockItemPal[{n}][16][3] = {{\n")
    for name, (_, pal) in zip(BLOCK_ORDER, items):
        s.append(f"  {{  // {name}\n    {{   0,   0,   0 }},\n")
        for ch, (r, g, b) in pal:
            s.append(f"    {{ {r:3d}, {g:3d}, {b:3d} }},   // '{ch}'\n")
        s.append("  },\n")
    s.append("};\n\n")
    s.append(f"static const uint8_t kBlockItem[{n}][{BI}][{BI}] = {{\n")
    for name, (g, _) in zip(BLOCK_ORDER, items):
        s.append(f"  {{  // {name}\n")
        for row in g:
            s.append("    { " + ",".join(str(v) for v in row) + " },\n")
        s.append("  },\n")
    s.append("};\n\n")
    grips = [block_item_grip(name, g) for name, (g, _) in zip(BLOCK_ORDER, items)]
    s.append(
        "// Where a hand meets each item, for the first-person hold: the opaque\n"
        "// bounds { x0, y0, x1, y1 } (inclusive texels) and the grip texel\n"
        "// { col, row }. A torch is held round its stick, 70% down; every other\n"
        "// item rests on the palm, so its grip is the silhouette's bottom centre.\n")
    s.append(f"static const uint8_t kBlockItemBox[{n}][4] = {{\n")
    for name, (box, _) in zip(BLOCK_ORDER, grips):
        s.append("  { " + ", ".join(f"{v:2d}" for v in box) + " },   // " + name + "\n")
    s.append("};\n")
    s.append(f"static const uint8_t kBlockItemGrip[{n}][2] = {{\n")
    for name, (_, grip) in zip(BLOCK_ORDER, grips):
        s.append("  { " + ", ".join(f"{v:2d}" for v in grip) + " },   // " + name + "\n")
    s.append("};\n\n")
    s.append(
        "// The art and palette for one block material; an id past the table\n"
        "// gets the first entry rather than a read off the end.\n"
        "inline const uint8_t (*blockItemArt(uint8_t mat))[BLOCKITEM_W] {\n"
        "  return kBlockItem[mat < BLOCKITEM_N ? mat : 0];\n"
        "}\n"
        "inline const uint8_t (*blockItemPal(uint8_t mat))[3] {\n"
        "  return kBlockItemPal[mat < BLOCKITEM_N ? mat : 0];\n"
        "}\n"
        "inline uint8_t blockItemColours(uint8_t mat) {\n"
        "  return kBlockItemColours[mat < BLOCKITEM_N ? mat : 0];\n"
        "}\n"
        "inline const uint8_t* blockItemBox(uint8_t mat) {\n"
        "  return kBlockItemBox[mat < BLOCKITEM_N ? mat : 0];\n"
        "}\n"
        "inline const uint8_t* blockItemGrip(uint8_t mat) {\n"
        "  return kBlockItemGrip[mat < BLOCKITEM_N ? mat : 0];\n"
        "}\n\n")
    return "".join(s)


def emit(path):
    parts = []
    parts.append(
        "// =============================================================================\n"
        "//  sprites.h — GENERATED by tools/make-sprites.py. Do not edit by hand.\n"
        "//\n"
        "//  Indexed pixel art: one byte per pixel, palette index, row-major, 0 =\n"
        "//  transparent. Each family carries its own palette; render.cpp pre-shades it\n"
        "//  once per drawn instance for distance, light and hit flash, so the blit\n"
        "//  itself is an index and a store.\n"
        "//\n"
        "//  No black outline: each figure is shaded from above-left and its edge\n"
        "//  takes its own darkest shade on the side away from the light, which is\n"
        "//  what separates it from the sky without pasting it on the scene.\n"
        "// =============================================================================\n"
        "#pragma once\n\n#include <stdint.h>\n\nnamespace sprites {\n"
    )

    # Order is the emit order, and it is fixed here rather than taken from
    # SPRITES so that adding a family is a deliberate edit in two places.
    for fam in ["zombie", "creeper", "skeleton", "pick", "sword", "hand", "heart",
                "villager", "salaryman", "keeper"]:
        pal = PALETTES[fam]
        legend = {ch: i + 1 for i, (ch, _) in enumerate(pal)}
        frames = SPRITES[fam]
        grids, w, h = [], None, None
        for i, art in enumerate(frames):
            g, gw, gh = parse(art, legend, fam, i)
            if w is None:
                w, h = gw, gh
            elif (gw, gh) != (w, h):
                sys.exit(f"{fam}: frame {i} is {gw}x{gh}, frame 0 is {w}x{h}")
            grids.append(g)

        up = fam.upper()
        parts.append(f"// ---- {fam} ----\n")
        parts.append(f"constexpr int {up}_W = {w};\n")
        parts.append(f"constexpr int {up}_H = {h};\n")
        parts.append(f"constexpr int {up}_FRAMES = {len(grids)};\n")
        parts.append(f"constexpr int {up}_COLOURS = {len(pal) + 1};\n\n")

        parts.append(f"static const uint8_t k{fam.capitalize()}Pal[{len(pal) + 1}][3] = {{\n")
        parts.append("  {   0,   0,   0 },   // 0 = transparent, never read\n")
        for ch, (r, g, b) in pal:
            parts.append(f"  {{ {r:3d}, {g:3d}, {b:3d} }},   // '{ch}'\n")
        parts.append("};\n\n")

        # A family whose tier is a whole-palette swap carries one palette per
        # tier as well. render.cpp indexes this by game::ToolTier, and the
        # order here is that enum's order.
        if fam in TIER_PALETTES:
            tp = TIER_PALETTES[fam]
            if any(len(t) != len(pal) for t in tp):
                sys.exit(f"{fam}: a tier palette is not {len(pal)} entries long")
            parts.append(f"static const uint8_t k{fam.capitalize()}TierPal"
                         f"[{len(tp)}][{len(pal) + 1}][3] = {{\n")
            for name, t in zip(["wood", "stone", "iron", "diamond"], tp):
                parts.append(f"  {{  // {name}\n")
                parts.append("    {   0,   0,   0 },\n")
                for (r, g, b) in t:
                    parts.append(f"    {{ {r:3d}, {g:3d}, {b:3d} }},\n")
                parts.append("  },\n")
            parts.append("};\n\n")

        parts.append(
            f"static const uint8_t k{fam.capitalize()}[{len(grids)}][{h}][{w}] = {{\n")
        for gi, g in enumerate(grids):
            parts.append("  {\n")
            for row in g:
                parts.append("    { " + ",".join(str(v) for v in row) + " },\n")
            parts.append("  },\n")
        parts.append("};\n\n")

    # A table so render.cpp can index by game::MobKind without a switch.
    parts.append(
        "// Indexed by game::MobKind. The order here is the enum's order, and the\n"
        "// static_assert in render.cpp is what keeps it that way.\n"
        "struct MobArt {\n"
        "  const uint8_t* pix;      // FRAMES * H * W\n"
        "  const uint8_t (*pal)[3];\n"
        "  uint8_t w, h, frames, colours;\n"
        "  // Frames are view-major: `walk` of them per view, for `views` views,\n"
        "  // and then whatever attack poses the family has.\n"
        "  //\n"
        "  //   [0, walk)              FRONT walk cycle\n"
        "  //   [walk, 2*walk)         SIDE  walk cycle -- MIRRORED by drawMobs\n"
        "  //                          for the far side, so it is drawn once\n"
        "  //   [2*walk, 3*walk)       BACK  walk cycle\n"
        "  //   [views*walk, frames)   attack poses, FRONT only: a mob swinging\n"
        "  //                          at you is looking at you by construction\n"
        "  uint8_t views;\n"
        "  uint8_t walk;\n"
        "  float   worldH;          // how tall it stands, in blocks\n"
        "};\n\n"
        "static const MobArt kMobArt[3] = {\n"
    )
    heights = {"zombie": 1.85, "creeper": 1.60, "skeleton": 1.90}
    for fam in MOB_ORDER:
        # render.cpp takes a modulo by this to pick a stride frame, so zero
        # would divide by zero on the device. Checked here rather than guarded
        # there: it is a fact about the art, and the art is written here.
        n = len(SPRITES[fam])
        if WALK[fam] < 1:
            sys.exit(f"{fam}: WALK is {WALK[fam]}, and render.cpp takes a "
                     f"modulo by it to pick a stride frame")
        need = VIEWS[fam] * WALK[fam]
        if n < need:
            sys.exit(f"{fam}: {VIEWS[fam]} views x {WALK[fam]} walk frames "
                     f"needs {need} frames, but only {n} are drawn")
        up, cap = fam.upper(), fam.capitalize()
        parts.append(
            f"  {{ &k{cap}[0][0][0], k{cap}Pal, {up}_W, {up}_H, "
            f"{up}_FRAMES, {up}_COLOURS, {VIEWS[fam]}, {WALK[fam]}, "
            f"{heights[fam]:.2f}f }},\n")
    parts.append("};\n\n")
    # The villagers are not a MobKind: nothing fights them and nothing they do
    # is a mob's business. Same layout, so drawMobs' blit draws them unchanged.
    parts.append(
        "// The villagers, laid out like a mob so the same blit draws them.\n"
        "static const MobArt kVillagerArt = { &kVillager[0][0][0], kVillagerPal, "
        "VILLAGER_W, VILLAGER_H, VILLAGER_FRAMES, VILLAGER_COLOURS, 3, 2, 1.80f };\n\n")
    # Neo Tokyo's company men and their CEO: one drawing, two palettes.
    sal = PALETTES["salaryman"]
    parts.append("// The CEO: the company man's drawing in a black suit, gray hair, a gold tie.\n")
    parts.append(f"static const uint8_t kCeoPal[{len(sal) + 1}][3] = {{\n")
    parts.append("  {   0,   0,   0 },   // 0 = transparent, never read\n")
    for ch, rgb in sal:
        r, g, b = CEO_PAL.get(ch, rgb)
        parts.append(f"  {{ {r:3d}, {g:3d}, {b:3d} }},   // '{ch}'\n")
    parts.append("};\n\n")
    parts.append(
        "static const MobArt kSalarymanArt = { &kSalaryman[0][0][0], kSalarymanPal, "
        "SALARYMAN_W, SALARYMAN_H, SALARYMAN_FRAMES, SALARYMAN_COLOURS, 3, 2, 1.80f };\n"
        "static const MobArt kCeoArt = { &kSalaryman[0][0][0], kCeoPal, "
        "SALARYMAN_W, SALARYMAN_H, SALARYMAN_FRAMES, SALARYMAN_COLOURS, 3, 2, 1.84f };\n\n")
    # The secret shop's keeper: one view, two breathing frames.
    parts.append(
        "// The shopkeeper, front view only; drawMobs never turns him.\n"
        "static const MobArt kKeeperArt = { &kKeeper[0][0][0], kKeeperPal, "
        "KEEPER_W, KEEPER_H, KEEPER_FRAMES, KEEPER_COLOURS, 1, 2, 1.80f };\n\n")
    parts.append(emit_block_items())
    parts.append("}  // namespace sprites\n")

    # Explicit, or Windows writes the em dashes in cp1252 and every line CRLF.
    path.write_text("".join(parts), encoding="utf-8", newline="\n")
    print(f"wrote {path}")


def show():
    for fam, frames in SPRITES.items():
        pal = PALETTES[fam]
        legend = {ch: i + 1 for i, (ch, _) in enumerate(pal)}
        rev = {i + 1: ch for i, (ch, _) in enumerate(pal)}
        for i, art in enumerate(frames):
            g, w, h = parse(art, legend, fam, i)
            print(f"\n{fam} frame {i}  {w}x{h}")
            for row in g:
                print("  " + "".join(rev.get(v, ".") for v in row))


# ---- the title logo: src/content/title_art.h ---------------------------------------
#
# "DEXTER'S WORLD" in blocks. The board's stored pixel is two panel pixels wide
# and one tall, so a block here is 3 stored pixels by 6 rows -- square on the
# glass -- and the whole logo is 220 x 60 stored (440 x 60 on the panel).
# Each block is a little lit face: gold at the top of a letter warming to
# orange at the foot, a highlight on its upper-left, a seam on its lower-right.
# Every face that looks up wears a grass lip, so the letters read as built from
# the world's own blocks. Behind them a deep extrusion down and to the right,
# and a dark rim round the lot so it holds on sky, night or dirt.

TITLE_W, TITLE_H = 220, 60
BW, BH = 3, 6                      # one block, in stored pixels and rows

TITLE_PAL = [
    (0, 0, 0),          # 0 clear
    (40, 22, 14),       # 1 rim
    (86, 40, 20),       # 2 extrusion, deep
    (126, 62, 28),      # 3 extrusion
    (176, 86, 32),      # 4 block seam
    (212, 112, 40),     # 5 block, foot
    (236, 150, 52),     # 6 block, middle
    (250, 190, 76),     # 7 block, top
    (255, 230, 148),    # 8 highlight
    (54, 112, 38),      # 9 grass, shade
    (92, 164, 54),      # 10 grass
    (152, 212, 86),     # 11 grass, lit
]

TITLE_LETTERS = {
    "D": "####. #...# #...# #...# #...# #...# ####.",
    "E": "#### #... #... ###. #... #... ####",
    "X": "#...# #...# .#.#. ..#.. .#.#. #...# #...#",
    "T": "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
    "R": "####. #...# #...# ####. #.#.. #..#. #...#",
    "S": ".### #... #... .##. ...# ...# ###.",
    "W": "#...# #...# #...# #.#.# #.#.# ##.## #...#",
    "O": ".###. #...# #...# #...# #...# #...# .###.",
    "L": "#... #... #... #... #... #... ####",
    "'": "# # . . . . .",
    " ": ". . . . . . .",
}


def title_pixels():
    text = "DEXTER'S WORLD"
    gap = 3
    shapes = [TITLE_LETTERS[ch].split() for ch in text]
    widths = [len(r[0]) * BW if ch != " " else 3 for ch, r in zip(text, shapes)]
    total = sum(widths) + gap * (len(text) - 1)
    x0 = (TITLE_W - 2 - total) // 2
    y0 = 5
    face = [[0] * TITLE_W for _ in range(TITLE_H)]
    blocks = set()
    x = x0
    for ch, rows, w in zip(text, shapes, widths):
        if ch != " ":
            for by, r in enumerate(rows):
                for bx, c in enumerate(r):
                    if c == "#":
                        blocks.add((x + bx * BW, y0 + by * BH))
        x += w + gap
    if x - gap > TITLE_W - 2:
        sys.exit(f"title: {x - gap} stored pixels wide, the cell is {TITLE_W}")
    for (px, py) in blocks:
        by = (py - y0) // BH
        tone = 7 if by <= 1 else (6 if by <= 4 else 5)
        up = (px, py - BH) in blocks
        left = (px - BW, py) in blocks
        down = (px, py + BH) in blocks
        right = (px + BW, py) in blocks
        for dy in range(BH):
            for dx in range(BW):
                c = tone
                # the outer edges of the letter are bevelled; the seams between
                # its blocks are a single step darker, so the letter reads first
                if (dy == BH - 1 and not down) or (dx == BW - 1 and not right):
                    c = 4
                elif dy == BH - 1 or dx == BW - 1:
                    c = tone - 1 if tone > 5 else 4
                if dy == 0 and not up:
                    c = 8
                elif dx == 0 and not left and dy < BH - 1:
                    c = 8 if tone == 7 else 7
                if not up and dy < 2:
                    c = 11 if dy == 0 else 10
                face[py + dy][px + dx] = c
        if not up and (px // BW) % 2 == 0:
            face[py + 2][px + 1] = 9          # a drip of grass over the edge
    # the extrusion, down and to the right
    out = [row[:] for row in face]
    for k in range(1, 5):
        dx, dy = k // 2, k
        for y in range(TITLE_H):
            for x in range(TITLE_W):
                if face[y][x]:
                    X, Y = x + dx, y + dy
                    if X < TITLE_W and Y < TITLE_H and not out[Y][X]:
                        out[Y][X] = 3 if k <= 2 else 2
    # the rim
    rim = [row[:] for row in out]
    for y in range(TITLE_H):
        for x in range(TITLE_W):
            if out[y][x]:
                continue
            for ddx in (-1, 0, 1):
                for ddy in (-1, 0, 1):
                    X, Y = x + ddx, y + ddy
                    if 0 <= X < TITLE_W and 0 <= Y < TITLE_H and out[Y][X]:
                        rim[y][x] = 1
    return rim


def emit_title(path):
    pix = title_pixels()
    L = [
        "// =============================================================================",
        "//  content/title_art.h — GENERATED by tools/make-sprites.py. Do not edit.",
        "//",
        "//  The title logo, DEXTER'S WORLD in grass-topped gold blocks. Indexed:",
        "//  kPix holds a palette index per stored pixel, 0 = clear. Laid out for the",
        "//  board's stored pixel (two panel pixels wide, one row tall): W x H stored",
        "//  is 440 x 60 on the glass, and each block is square there. Drawn 1:1 into",
        "//  a 240-column framebuffer it leaves 10 columns either side.",
        "// =============================================================================",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "namespace title_art {",
        "",
        f"constexpr int W = {TITLE_W};",
        f"constexpr int H = {TITLE_H};",
        f"constexpr int PAL_N = {len(TITLE_PAL)};",
        "",
        "static const uint8_t kPal[PAL_N][3] = {",
    ]
    names = ["clear", "rim", "extrusion, deep", "extrusion", "seam", "block, foot",
             "block, middle", "block, top", "highlight", "grass, shade", "grass", "grass, lit"]
    for (r, g, b), n in zip(TITLE_PAL, names):
        L.append(f"  {{ {r:3d}, {g:3d}, {b:3d} }},   // {n}")
    L.append("};")
    L.append("")
    L.append("static const uint8_t kPix[H][W] = {")
    for row in pix:
        L.append("  { " + ",".join(str(v) for v in row) + " },")
    L.append("};")
    L.append("")
    L.append("}  // namespace title_art")
    L.append("")
    path.write_text("\n".join(L), encoding="utf-8", newline="\n")
    print(f"wrote {path}")


def preview_title(outdir):
    from PIL import Image
    pix = title_pixels()
    Z = 3
    im = Image.new("RGB", (TITLE_W * 2 * Z + 24, (TITLE_H * 2 + 8) * Z), (0, 0, 0))
    px = im.load()
    for band in range(2):
        bg = (118, 160, 210) if band == 0 else (22, 26, 44)
        oy = band * (TITLE_H + 4) * Z
        for y in range(TITLE_H * Z + 4 * Z):
            for x in range(im.size[0]):
                if oy + y < im.size[1]:
                    px[x, oy + y] = bg
        for y in range(TITLE_H):
            for x in range(TITLE_W):
                v = pix[y][x]
                if v:
                    for dy in range(Z):
                        for dx in range(2 * Z):
                            px[12 + x * 2 * Z + dx, oy + 2 * Z + y * Z + dy] = TITLE_PAL[v]
    outdir.mkdir(parents=True, exist_ok=True)
    im.save(outdir / "title.png")
    print(f"wrote {outdir / 'title.png'}")


def preview(outdir):
    """Every frame of every family, 4x, on a sky strip and a grass strip."""
    from PIL import Image
    fams = ["zombie", "creeper", "skeleton", "villager", "salaryman", "keeper", "hand", "pick",
            "sword", "heart"]
    sheets = []
    for fam in fams:
        pal = PALETTES[fam]
        legend = {ch: i + 1 for i, (ch, _) in enumerate(pal)}
        rgb = {i + 1: c for i, (_, c) in enumerate(pal)}
        for i, art in enumerate(SPRITES[fam]):
            g, w, h = parse(art, legend, fam, i)
            sheets.append((fam, g, w, h, rgb))
    Z = 4
    cols = 8
    cw, ch = 34 * Z, 60 * Z
    rows = (len(sheets) + cols - 1) // cols
    im = Image.new("RGB", (cols * cw, rows * ch), (40, 44, 52))
    px = im.load()
    for k, (fam, g, w, h, rgb) in enumerate(sheets):
        ox, oy = (k % cols) * cw, (k // cols) * ch
        for y in range(ch):
            for x in range(cw):
                px[ox + x, oy + y] = (132, 170, 214) if y < ch * 0.55 else (82, 128, 62)
        for y in range(h):
            for x in range(w):
                v = g[y][x]
                if v:
                    for dy in range(Z):
                        for dx in range(Z):
                            px[ox + Z + x * Z + dx, oy + Z + y * Z + dy] = rgb[v]
    outdir.mkdir(parents=True, exist_ok=True)
    im.save(outdir / "sprites.png")
    print(f"wrote {outdir / 'sprites.png'}")


def preview_block_items(outdir):
    """Each block item as the game samples it: the art at 6x, the hotbar icon
    (24 x 24 on two-pixel columns, as hud.cpp artIcon reads it) and floor drops
    at 10, 16 and 24 px (nearest neighbour, two-pixel columns), all at 4x."""
    from PIL import Image
    items = block_item_grids()
    A, Z = 6, 4
    cw = BI * A + 8 + 24 * Z + 8 + (10 + 16 + 24 + 16) * Z + 8
    ch = max(BI * A, 24 * Z) + 12
    im = Image.new("RGB", (cw, ch * len(items)), (40, 44, 52))
    px = im.load()

    def fill(x0, y0, w, h, c):
        for y in range(y0, y0 + h):
            for x in range(x0, x0 + w):
                px[x, y] = c

    for k, (g, pal) in enumerate(items):
        rgb = {i + 1: c for i, (_, c) in enumerate(pal)}
        oy = k * ch + 6
        fill(4, oy, BI * A, BI * A, (132, 170, 214))
        for y in range(BI):
            for x in range(BI):
                if g[y][x]:
                    fill(4 + x * A, oy + y * A, A, A, rgb[g[y][x]])
        # hotbar: 12 samples across on two-pixel columns, 24 down
        hx = 4 + BI * A + 8
        fill(hx - 4 * Z // 2, oy - 2, 24 * Z + 4 * Z, 24 * Z + 4, (58, 52, 44))
        for r in range(24):
            for c in range(12):
                v = g[((2 * r + 1) * BI) // 48][((2 * c + 1) * BI) // 24]
                if v:
                    fill(hx + 2 * c * Z, oy + r * Z, 2 * Z, Z, rgb[v])
        # drops on turf
        dx = hx + 24 * Z + 8
        fill(dx, oy, (10 + 16 + 24 + 16) * Z, 24 * Z, (82, 128, 62))
        for sz in (10, 16, 24):
            step = (BI << 16) // sz
            for x in range(0, sz, 2):
                sx = (x * step) >> 16
                for y in range(sz):
                    sy = (y * step) >> 16
                    v = g[sy][sx]
                    if v:
                        fill(dx + x * Z, oy + (24 - sz + y) * Z, 2 * Z, Z, rgb[v])
            dx += (sz + 8) * Z
    outdir.mkdir(parents=True, exist_ok=True)
    im.save(outdir / "blockitems.png")
    print(f"wrote {outdir / 'blockitems.png'}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--show", action="store_true")
    ap.add_argument("--png", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=Path("src/sprites.h"))
    args = ap.parse_args()
    check_block_order(Path(__file__).resolve().parent.parent / "src")
    if args.show:
        show()
    else:
        emit(args.out)
        emit_title(args.out.parent / "content" / "title_art.h")
    if args.png:
        preview(args.png)
        preview_title(args.png)
        preview_block_items(args.png)


if __name__ == "__main__":
    main()
