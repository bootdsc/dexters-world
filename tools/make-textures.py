#!/usr/bin/env python3
"""Generate src/textures.h from the block art below.

A real texture that costs nothing extra. A texel is one byte and an index; it
picks one of TEXELS authored colours, and render.cpp runs each of those through
the same distance/torch/daylight shading it runs a single colour through. The
inner loop is two loads either way.

The alternative — one shared noise tile modulating the brightness of a single
per-material colour — is grain rather than a surface: it carries no colour of
its own and is indexed by SCREEN ROW rather than by a position on the block's
face. An amplitude ramp of one colour cannot draw a grass side, because a grass
side is brown with a green lip on it. Two hues is the whole point.

    ./tools/make-textures.py           # rewrite src/textures.h
    ./tools/make-textures.py --show    # unpack the result and print it back

Encoding: one byte per texel, palette index 0..TEXELS-1, stored COLUMN-major as
[u][v] so a wall span — which is one column of the face, top to bottom — reads
sixteen contiguous bytes. There is no transparency: a block face is opaque.

House style for the art:
  glyphs are '0'..'7', the palette index. Low is dark, high is light, so the
  art reads as a picture of the block rather than as arbitrary symbols.
  Palette entry 0 MUST equal the material's colour in content/blocks.h's kInfo.
  It is what a block fades to at distance, what its top face is filled with,
  and what its break-particles are made of, so a texture whose entry 0 has
  drifted would make near and far versions of the same block disagree.
  The tile wraps: column 15 sits against column 0 on the next face round, and
  row 15 against row 0 of the block below. Seams show.
"""

import argparse
import re
import sys
from pathlib import Path

TEX_N = 16      # texels across a face
TEXELS = 8      # authored colours per material

# ---- palettes ---------------------------------------------------------------
#
# Entry 0 is checked against content/blocks.h at build time. The rest are free, and
# are the reason a block can have more than one hue in it.
PALETTES = {
    # entries 0..3 the grass (mid, shade, lit, deep), 4..7 the dirt under it
    "grass":   [(82,168,62),(64,140,48),(108,192,78),(46,112,40),
                (140,92,50),(116,74,40),(162,112,66),(92,58,32)],
    "dirt":    [(140,92,50),(122,80,44),(158,106,60),(104,66,36),
                (178,126,78),(130,86,46),(150,100,56),(86,56,30)],
    # boulders, darkest to lightest 7 3 1 5 0 6 2 4; 7 is the crack
    "stone":   [(128,132,138),(114,118,124),(148,152,158),(98,102,108),
                (170,174,180),(121,125,131),(138,142,148),(74,78,84)],
    # bark round a log, darkest to lightest 7 1 2 3 0 4 5 6
    "wood":    [(92,60,36),(46,29,16),(60,39,22),(76,49,28),
                (108,71,42),(124,83,50),(146,100,60),(34,21,12)],
    # leaf domes, darkest to lightest 7 3 1 0 2 4 6; 5 an olive for 2
    "leaves":  [(46,120,44),(36,96,36),(62,144,54),(26,74,28),
                (86,170,70),(90,132,48),(122,198,94),(12,40,16)],
    # dark rock with black lumps: 6 3 4 the lump dark to lit, 7 its glint,
    # 2 the crack and the shadow a lump casts
    "coal":    [(78,80,88),(94,98,106),(62,64,70),(28,28,32),
                (50,50,58),(110,114,122),(14,14,18),(132,136,148)],
    # grey rock, rust-tan nuggets: 3 0 6 the nugget dark to lit, 4 its glint,
    # 5 the crack, 7 the shadow a nugget casts
    "iron":    [(192,180,166),(122,126,132),(140,144,150),(150,112,86),
                (240,228,206),(106,110,116),(218,196,166),(82,84,90)],
    "sand":    [(228,208,148),(214,194,136),(242,224,166),(204,184,128),
                (250,236,186),(220,200,142),(234,214,154),(190,168,116)],
    "snow":    [(236,242,250),(224,232,244),(246,250,255),(208,218,236),
                (255,255,255),(230,237,248),(244,248,254),(200,212,230)],
    # brick body, darker body, lit edge, shade, highlight; 5 the lit mortar,
    # 6 the mortar in a brick's shadow, 7 the deep corner
    "brick":   [(168,96,84),(152,86,76),(190,116,100),(122,66,58),
                (214,142,122),(200,190,174),(166,156,142),(96,50,44)],
    # boards: body, grain, lit, shade, highlight, body, gap, deep shade
    "plank":   [(206,152,88),(184,132,74),(224,172,106),(166,116,60),
                (244,200,136),(196,144,82),(100,66,32),(146,100,50)],
    # dressed stone: body, body dark, lit edge, shade, highlight, body,
    # body light, joint
    "masonry": [(96,104,122),(86,94,110),(116,124,142),(66,72,88),
                (142,150,168),(90,98,116),(104,112,130),(44,48,60)],
    # A lit lamp. Entry 0 stays the amber blocks.h names for this material:
    # dark frame, warm body, and a hot core in each pane.
    "torch":   [(252,178,56),(148, 90,26),(255,226,150),(104, 60,14),
                (232,158,44),(244,198, 98),(255,246,208),(186,116,32)],
    "lava":    [(238,96,30),(214,74,22),(252,132,48),(186,56,16),
                (244,110,36),(226,86,26),(255,170,70),(160,42,12)],
    "bedrock": [(44,46,52),(36,38,44),(58,60,68),(26,28,32),
                (52,54,62),(40,42,48),(70,72,82),(16,18,22)],
    # Gems in a grey matrix: 1, 2, 7 the rock, 3..6 the gem. Entry 0 is the
    # cyan blocks.h names, kept off the face: it is the far colour.
    "diamond": [(110,232,228),(112,116,122),(136,140,146),(86,206,204),
                (156,248,244),(52,140,144),(226,255,253),(76,80,86)],
    # Neo Tokyo (2026-12-03). Dark tower glass: 1..3 the pane dark to lit, 4 the
    # sky streak, 5 the mullion, 6 its lit edge, 7 the deep joint.
    "glass":   [(40,52,70),(30,40,56),(48,62,84),(58,76,100),
                (104,128,156),(70,76,88),(98,104,118),(18,22,30)],
    # A lit neon tube, the light one (luminance ~220, between sand and snow):
    # acid lime on a dark backing. 1 the backing, 2 its rim, 3..6 glow to core.
    "neon":    [(190,255,110),(26,34,30),(48,60,52),(120,200,70),
                (160,236,94),(214,255,150),(244,255,220),(90,150,56)],
    # A lit sign panel, the dark one (luminance ~107): deep magenta. Lightness,
    # not hue, is what separates it from neon. 1 frame, 2 frame lit, 3..6 glow.
    "sign":    [(210,44,160),(40,18,36),(70,36,62),(150,28,112),
                (236,92,190),(252,170,226),(180,36,136),(112,20,84)],
    # The secret shop's wall: glowing tiles. Body, body dark, lit edge, shade,
    # highlight, the hot core, the grout, the deep corner. Read by the tile
    # pattern and its brightness, not by its hue.
    "glow":    [(176,150,232),(156,130,214),(204,184,248),(122,98,182),
                (226,212,255),(244,238,255),(64,46,104),(40,28,70)],
    # The realms' ground (2026-12-11).
    # Water: body, deeper, lighter, deepest, ripple, mid, glint, shadow.
    "water":   [(44,112,196),(36,96,178),(64,136,214),(28,78,154),
                (96,164,230),(52,122,204),(170,214,246),(20,60,128)],
    # Basalt: the lava land's rock. Near black, a little purple.
    "basalt":  [(58,50,62),(48,42,52),(72,62,76),(36,32,40),
                (90,80,96),(54,46,58),(64,56,68),(22,20,26)],
    # Magma: dark red rock, cracks running from ember to yellow.
    "magma":   [(112,44,26),(70,34,30),(52,30,32),(38,26,30),
                (214,84,24),(250,150,40),(255,214,110),(26,20,24)],
    # Ice: body, shade, light, deep, glint, mid, white, crack.
    "ice":     [(168,208,240),(148,192,230),(190,224,248),(124,170,216),
                (214,238,252),(160,202,236),(240,250,255),(100,146,198)],
}

# ---- the faces -----------------------------------------------------------
#
# 2026-12-01 rewrite. The faces are built from structure, not from per-texel
# noise: plates of rock split by cracks, bark ridges, courses of brick, boards
# with grain, leaf clumps. Every raised shape is lit from above-left, the light
# the figures in make-sprites.py use: its upper-left edge a step lighter, its
# lower-right edge a step darker, and a crack or gap shades the texel below
# and right of it. Variation inside a shape comes from smooth noise several
# texels in period, so a face reads calm close up and as one colour at
# distance. All of it tiles: every distance and every noise sample wraps at 16.

import random as _random

N = 16


def _wrap(v):
    return v % N


def _smooth(seed, period=8, octaves=2):
    """Tileable value noise, 0..1, as a 16x16 [v][u] grid."""
    rnd = _random.Random(seed)
    out = [[0.0] * N for _ in range(N)]
    amp, tot = 1.0, 0.0
    p = period
    for _ in range(octaves):
        g = max(1, N // p)
        lat = [[rnd.random() for _ in range(g)] for _ in range(g)]
        for y in range(N):
            for x in range(N):
                fx, fy = x / p, y / p
                x0, y0 = int(fx) % g, int(fy) % g
                x1, y1 = (x0 + 1) % g, (y0 + 1) % g
                tx, ty = fx - int(fx), fy - int(fy)
                tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
                a = lat[y0][x0] * (1 - tx) + lat[y0][x1] * tx
                b = lat[y1][x0] * (1 - tx) + lat[y1][x1] * tx
                out[y][x] += amp * (a * (1 - ty) + b * ty)
        tot += amp
        amp *= 0.5
        p = max(2, p // 2)
    return [[v / tot for v in row] for row in out]


def _cells(seed, n):
    """Voronoi plates on the torus: the plate id of each texel."""
    rnd = _random.Random(seed)
    pts = [(rnd.uniform(0, N), rnd.uniform(0, N)) for _ in range(n)]
    ids = [[0] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            ds = []
            for i, (px, py) in enumerate(pts):
                dx = min(abs(x + 0.5 - px), N - abs(x + 0.5 - px))
                dy = min(abs(y + 0.5 - py), N - abs(y + 0.5 - py))
                ds.append((dx * dx + dy * dy * 1.3, i))
            ds.sort()
            ids[y][x] = ds[0][1]
    return ids


def _grid():
    return [[0] * N for _ in range(N)]


def _emboss(ids):
    """crack where the up or left neighbour is another plate, shade just inside
    the down-right border, lit just inside the up-left one."""
    kind = [[None] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            me = ids[y][x]
            up, lf = ids[_wrap(y - 1)][x], ids[y][_wrap(x - 1)]
            dn, rt = ids[_wrap(y + 1)][x], ids[y][_wrap(x + 1)]
            if up != me or lf != me:
                kind[y][x] = "crack"
            elif dn != me or rt != me:
                kind[y][x] = "shade"
    for y in range(N):
        for x in range(N):
            if kind[y][x] is None:
                if kind[_wrap(y - 1)][x] == "crack" or kind[y][_wrap(x - 1)] == "crack":
                    kind[y][x] = "lit"
    return kind


def _rows(grid):
    return "\n".join("".join(str(v) for v in row) for row in grid)


def _rock(seed, plates, crack, shade, mid, mid2, lit, hi):
    """Plates of rock split by dark cracks, each plate lit from above-left."""
    kind = _emboss(_cells(seed, plates))
    nz = _smooth(seed + 7, 4, 2)
    g = _grid()
    for y in range(N):
        for x in range(N):
            k = kind[y][x]
            if k == "crack":
                g[y][x] = crack
            elif k == "shade":
                g[y][x] = shade
            elif k == "lit":
                g[y][x] = hi if nz[y][x] > 0.45 else lit
            else:
                v = nz[y][x]
                g[y][x] = mid2 if v < 0.38 else (lit if v > 0.70 else mid)
    return g


# ---- modeled relief (2026-12-02) ---------------------------------------------
#
# The method make-sprites.py models the villagers with, applied to a face: a
# height or a normal per texel, lit by the same light, cut into the palette's
# ramp. A ramp is a list of palette indices from darkest to lightest.
#
# Convention: x grows right and y grows DOWN the face, as the rows are written.
# A surface z = h(x, y) has the normal (-dh/dx, -dh/dy, 1). The light sits up,
# left and toward the viewer, so a normal with negative x and y is lit.
# Worked example: the upper-left slope of a dome centred at (8, 8), at texel
# (6, 6), has dh/dx > 0 and dh/dy > 0, so its normal is (-, -, 1) and it faces
# the light; the lower-right slope at (10, 10) faces away. _check_light holds
# the code to that.
import math

_L = (-0.58, -0.66, 0.48)
_LN = math.sqrt(sum(c * c for c in _L))
_LX, _LY, _LZ = (c / _LN for c in _L)


def _lit(nx, ny, nz):
    """Lambert against the sprites' light, -1..1."""
    n = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
    return (nx * _LX + ny * _LY + nz * _LZ) / n


def _check_light():
    h = [[max(0.0, 9.0 - ((x - 8) ** 2 + (y - 8) ** 2) * 0.25) for x in range(N)] for y in range(N)]
    sh = _relief(h, 1.0)
    assert sh[6][6] > sh[8][8] > sh[10][10], "light convention: up-left must be lit"


def _relief(h, gain):
    """Shading of a wrapped height field, -1..1 per texel."""
    out = [[0.0] * N for _ in range(N)]
    for y in range(N):
        for x in range(N):
            dx = (h[y][_wrap(x + 1)] - h[y][_wrap(x - 1)]) * 0.5 * gain
            dy = (h[_wrap(y + 1)][x] - h[_wrap(y - 1)][x]) * 0.5 * gain
            out[y][x] = _lit(-dx, -dy, 1.0)
    return out


def _pick(ramp, t):
    """The ramp entry for tone t (a float, 0 = darkest), clamped."""
    k = int(round(t))
    return ramp[0 if k < 0 else (len(ramp) - 1 if k >= len(ramp) else k)]


def _tor(a, c):
    """Signed offset of a from c on the 16-texel torus."""
    d = (a - c) % N
    return d - N if d >= N / 2 else d


def _nuggets(g, lumps, ramp, glint, shadow):
    """Raised lumps of ore: each a dome of radius r about (cx, cy), lit through
    ramp (darkest first), a glint on the texel that faces the light most, and a
    one-texel shadow cast down-right onto the rock beside it."""
    mine = {}
    for (cx, cy, r) in lumps:
        best, at = -2.0, None
        for y in range(N):
            for x in range(N):
                sx, sy = _tor(x + 0.5, cx), _tor(y + 0.5, cy)
                d2 = sx * sx + sy * sy
                if d2 > r * r:
                    continue
                l = _lit(sx, sy, math.sqrt(r * r - d2))
                t = (l + 0.15) / 1.0 * (len(ramp) - 1)
                g[y][x] = _pick(ramp, t)
                mine[(x, y)] = True
                if l > best:
                    best, at = l, (x, y)
        if at:
            g[at[1]][at[0]] = glint
    for (x, y) in list(mine):
        s = (_wrap(x + 1), _wrap(y + 1))
        if s not in mine:
            g[s[1]][s[0]] = shadow
    return g


def _ore(g, seed, spots, shade, mid, lit, hi, size=(2, 3)):
    """Lumps of ore: lit on the upper left, shaded on the lower right."""
    rnd = _random.Random(seed)
    for (cx, cy) in spots:
        w = rnd.choice(size)
        h = rnd.choice(size)
        cells = []
        for dy in range(h):
            for dx in range(w):
                if dx in (0, w - 1) and dy in (0, h - 1) and w > 2 and h > 2:
                    continue
                cells.append((cx + dx, cy + dy))
        for (x, y) in cells:
            g[_wrap(y)][_wrap(x)] = mid
        for (x, y) in cells:
            if (x - 1, y) not in cells or (x, y - 1) not in cells:
                g[_wrap(y)][_wrap(x)] = lit
            if (x + 1, y) not in cells or (x, y + 1) not in cells:
                g[_wrap(y)][_wrap(x)] = shade
        x0, y0 = cells[0]
        g[_wrap(y0)][_wrap(x0)] = hi
    return g


def tex_grass():
    g = _grid()
    nz = _smooth(11, 4, 2)
    depth = [3 + (1 if nz[0][x] > 0.5 else 0) + (1 if x in (2, 3, 9, 13) else 0) for x in range(N)]
    for y in range(N):
        for x in range(N):
            v = nz[y][x]
            g[y][x] = 5 if v < 0.36 else (6 if v > 0.68 else 4)
    for x in range(N):
        d = depth[x]
        for y in range(d):
            g[y][x] = 2 if y == 0 else (0 if y < d - 1 else 1)
        g[d][x] = 3                                   # the lip's shade on the dirt
        if x % 4 == 1:
            g[0][x] = 0
    for x, y in ((3, 9), (11, 12), (7, 14), (13, 8)):
        g[y][x] = 6; g[y][_wrap(x + 1)] = 4; g[_wrap(y + 1)][_wrap(x + 1)] = 7
    for x, y in ((1, 11), (9, 10), (14, 13), (5, 7)):
        g[y][x] = 7
    return g


def tex_grass_top():
    g = _grid()
    nz = _smooth(21, 8, 2)
    for y in range(N):
        for x in range(N):
            g[y][x] = 1 if nz[y][x] < 0.40 else (2 if nz[y][x] > 0.66 else 0)
    # tufts: a dark root and a lit blade above-left of it
    for x, y in ((2, 3), (9, 1), (13, 6), (5, 9), (11, 12), (1, 14), (7, 5), (15, 10)):
        g[y][x] = 3
        g[_wrap(y - 1)][x] = 2
        g[_wrap(y - 1)][_wrap(x - 1)] = 2
        g[y][_wrap(x + 1)] = 1
    return g


def tex_dirt():
    g = _grid()
    nz = _smooth(31, 8, 2)
    for y in range(N):
        for x in range(N):
            v = nz[y][x]
            g[y][x] = 1 if v < 0.34 else (6 if v > 0.70 else (5 if v < 0.48 else 0))
    for x, y in ((2, 2), (10, 5), (5, 11), (13, 13), (8, 15)):
        g[y][x] = 4; g[y][_wrap(x + 1)] = 2; g[_wrap(y + 1)][x] = 2
        g[_wrap(y + 1)][_wrap(x + 1)] = 7
    for x, y in ((6, 4), (14, 9), (1, 7), (11, 10), (3, 14)):
        g[y][x] = 3
    return g


def tex_stone():
    """Boulder relief: Voronoi plates on the torus, each one raised in the
    middle and sloping into the crack round it, lit as a height field. The
    plates are irregular and several to a face, so stone ground reads as one
    rough surface rather than a pillow per block."""
    seed, n = 41, 5
    rnd = _random.Random(seed)                     # the points _cells uses
    pts = [(rnd.uniform(0, N), rnd.uniform(0, N)) for _ in range(n)]
    ids = _cells(seed, n)
    kind = _emboss(ids)
    nz = _smooth(47, 8, 2)
    rad = [0.5] * n
    for y in range(N):
        for x in range(N):
            px, py = pts[ids[y][x]]
            d = math.hypot(_tor(x + 0.5, px), _tor(y + 0.5, py)) + 0.5
            rad[ids[y][x]] = max(rad[ids[y][x]], d)
    flat = _lit(0.0, 0.0, 1.0)
    ramp = [7, 3, 1, 5, 0, 6, 2, 4]
    g = _grid()
    for y in range(N):
        for x in range(N):
            k = kind[y][x]
            if k == "crack":
                g[y][x] = 7
                continue
            i = ids[y][x]
            sx = _tor(x + 0.5, pts[i][0]) / rad[i]
            sy = _tor(y + 0.5, pts[i][1]) / rad[i]
            dz = math.sqrt(max(0.08, 1.0 - sx * sx - sy * sy))
            t = 4.1 + (_lit(sx, sy, dz) - flat) * 3.6 + (nz[y][x] - 0.5) * 1.0
            t += 1.1 if k == "lit" else (-0.8 if k == "shade" else 0.0)
            g[y][x] = _pick(ramp, t)
    return g


def tex_wood():
    """Bark round a log. The face is a cylinder seen side on, so the whole
    face is shaded across u: dark at both vertical edges where the trunk turns
    away, brightest left of centre where it faces the light. Over that, bark
    ridges split by deep furrows that wander, each ridge lit on its left wall
    and shaded on its right, and broken into plates by short cross cracks.
    Rows wrap, so a trunk of stacked blocks reads as one log."""
    nz = _smooth(51, 8, 2)
    wan = [_smooth(52 + i, 8, 1) for i in range(4)]
    base = [1.0, 5.0, 9.0, 13.0]
    # the cylinder: a light more frontal than the sprites' so the peak sits
    # left of centre, not on the left edge; nz ** 0.6 darkens both rims.
    cyl = []
    for u in range(N):
        xx = (u + 0.5) / 8.0 - 1.0
        zz = math.sqrt(max(0.0, 1.0 - xx * xx))
        lam = max(0.0, -0.36 * xx + 0.93 * zz) * zz ** 0.6
        cyl.append(0.8 + 5.4 * lam)
    ramp = [7, 1, 2, 3, 0, 4, 5, 6]
    g = _grid()
    cracks = {(0, 3), (0, 11), (1, 7), (2, 1), (2, 13), (3, 9)}
    for y in range(N):
        fs = [_wrap(int(round(b + (wan[i][y][0] - 0.5) * 2.6))) for i, b in enumerate(base)]
        for x in range(N):
            dl = min((x - f) % N for f in fs)
            dr = min((f - x) % N for f in fs)
            t = cyl[x] + (nz[y][x] - 0.5) * 0.9
            if dl == 0:
                t = cyl[x] - 3.0
            elif dl == 1:
                t += 1.0
            elif dr == 1:
                t -= 1.0
            # which ridge, counted from the furrow at its left
            ridge = max(range(4), key=lambda i: -((x - fs[i]) % N))
            for (ri, cy) in cracks:
                if ri == ridge and dl > 0:
                    if y == cy:
                        t = cyl[x] - 2.2
                    elif y == _wrap(cy + 1):
                        t += 0.8
                    elif y == _wrap(cy - 1):
                        t -= 0.8
            g[y][x] = _pick(ramp, t)
    return g


def tex_wood_top():
    """End grain: the sawn top of the log (2026-12-02). A rim of bark round the
    square, lit along its top and left and shaded along its bottom and right,
    and inside it growth rings about the pith: pale bands split by thin dark
    late-wood lines, the outer (sap) wood paler than the heart. The rings are
    a rounded square, between a circle and the face's own edge, so they fill
    the face as a log's end fills a block, and smooth noise pushes them a
    little out of true. One check, a drying crack, runs out from the pith,
    shading the texel below and right of it. The bark ramp is the only palette
    the material has, so the rings use its light end. Each block is its own
    log end, so the tile does not need to wrap."""
    nz = _smooth(53, 8, 2)
    ramp = [7, 1, 2, 3, 0, 4, 5, 6]                # darkest to lightest
    tone = {v: i for i, v in enumerate(ramp)}
    g = _grid()
    for y in range(N):
        for x in range(N):
            if x in (0, N - 1) or y in (0, N - 1):
                lit_edge = (y == 0 or x == 0) and not (y == N - 1 or x == N - 1)
                t = 2.6 if lit_edge else 1.0
                g[y][x] = _pick(ramp, t + (nz[y][x] - 0.5) * 1.6)
                continue
            # Rounder rings at a 2.2 texel pitch read as rings; squarer or
            # tighter ones read as a maze (four looks tried side by side).
            dx, dy = abs(x + 0.5 - 8.0), abs(y + 0.5 - 8.0)
            r = (dx ** 2.4 + dy ** 2.4) ** (1.0 / 2.4) + (nz[y][x] - 0.5) * 0.7
            if r < 0.9:
                g[y][x] = 3                        # the pith
                continue
            early = 7.0 if r >= 4.6 else 6.0       # sapwood paler than heart
            g[y][x] = _pick(ramp, early - 3.0 if (r % 2.2) < 0.8 else early)
    for (x, y) in ((9, 6), (10, 5), (11, 4)):
        g[y][x] = 1
        sx, sy = _wrap(x + 1), _wrap(y + 1)
        if g[sy][sx] != 1 and 0 < sx < N - 1 and 0 < sy < N - 1:
            g[sy][sx] = _pick(ramp, tone[g[sy][sx]] - 1)
    return g


def tex_leaves():
    """Domed clumps of leaves. Each clump is a dome lit by the sprites' light,
    its rim darker where it turns under, and a clump sitting lower than its
    neighbour up and left lies in that neighbour's shadow. Between the clumps
    the gaps go deep. Clumps wrap round the face, so a canopy is continuous."""
    clumps = [(3.0, 3.5, 3.3, 0.6), (10.5, 2.0, 3.0, 0.0), (14.5, 8.5, 3.2, 0.4),
              (6.5, 9.5, 3.4, 0.9), (1.0, 13.0, 2.8, 0.2), (11.0, 13.5, 3.0, 0.7),
              (9.0, 6.5, 2.4, 0.1), (15.5, 15.0, 2.2, 0.0)]
    olive = {2, 5}
    ramp = [7, 3, 1, 0, 2, 4, 6]
    z = [[-9.0] * N for _ in range(N)]
    who = [[-1] * N for _ in range(N)]
    tone = [[0.0] * N for _ in range(N)]
    for i, (cx, cy, r, lift) in enumerate(clumps):
        for y in range(N):
            for x in range(N):
                sx, sy = _tor(x + 0.5, cx), _tor(y + 0.5, cy)
                d2 = sx * sx + sy * sy
                if d2 > r * r:
                    continue
                hz = math.sqrt(r * r - d2)
                if hz + lift <= z[y][x]:
                    continue
                z[y][x] = hz + lift
                who[y][x] = i
                l = _lit(sx, sy, hz)
                t = 1.9 + (l + 0.1) * 4.6
                if d2 > (0.8 * r) ** 2:
                    t -= 0.9
                tone[y][x] = t
    g = _grid()
    for y in range(N):
        for x in range(N):
            i = who[y][x]
            if i < 0:
                g[y][x] = 7
                continue
            t = tone[y][x]
            ux, uy = _wrap(x - 1), _wrap(y - 1)
            if who[uy][ux] not in (-1, i) and z[uy][ux] > z[y][x] + 0.6:
                t -= 1.6
            k = _pick(ramp, t)
            if k == 2 and i in olive:
                k = 5
            g[y][x] = k
    return g


def tex_coal():
    g = _rock(71, 4, 2, 0, 1, 1, 5, 5)
    return _nuggets(g, [(2.5, 2.5, 2.3), (10.5, 4.0, 2.0), (4.5, 10.5, 2.1),
                        (12.5, 12.0, 2.4)], [6, 3, 4], 7, 2)


def tex_iron():
    g = _rock(81, 5, 5, 5, 1, 1, 2, 2)
    return _nuggets(g, [(3.0, 3.0, 1.8), (11.0, 2.0, 1.6), (7.0, 9.0, 1.9),
                        (13.0, 11.5, 1.7), (2.0, 13.0, 1.6)], [3, 0, 6], 4, 7)


def tex_sand():
    g = _grid()
    nz = _smooth(91, 8, 2)
    for y in range(N):
        for x in range(N):
            ph = (y + 5.0 * nz[y][x]) % 5
            g[y][x] = 2 if ph < 1 else (0 if ph < 2.6 else (5 if ph < 3.8 else 1))
    for x, y in ((3, 4), (12, 9), (7, 13), (14, 2)):
        g[y][x] = 7
    for x, y in ((9, 6), (1, 10), (11, 15)):
        g[y][x] = 4
    return g


def tex_snow():
    g = _grid()
    nz = _smooth(101, 8, 2)
    for y in range(N):
        for x in range(N):
            v = nz[y][x]
            g[y][x] = 3 if v < 0.25 else (1 if v < 0.40 else (6 if v > 0.72 else 0))
    for x, y in ((4, 3), (12, 7), (7, 12), (14, 14)):
        g[y][x] = 4
    return g


def tex_brick():
    """Courses four texels tall, bricks eight long, half-bond. Each brick is a
    raised block with a hard bevel: a highlight along its top and left, a deep
    shade along its bottom and right, its own body tone, and the mortar under
    and right of it in its shadow."""
    g = _grid()
    nz = _smooth(111, 4, 2)
    for y in range(N):
        course, row = y // 4, y % 4
        off = 4 if course % 2 else 0
        for x in range(N):
            bx = (x + off) % 8
            piece = (course * 2 + (x + off) // 8) % 4
            if row == 3 or bx == 7:
                # the joint: shadowed right under and right of a brick
                # (the brick shifted one down and right), lit only at the two
                # joint texels no brick sits up-left of
                g[y][x] = 5 if (row == 3 and bx == 0) or (bx == 7 and row == 0) else 6
            elif row == 0:
                g[y][x] = 4 if bx < 6 else 0
            elif bx == 0:
                g[y][x] = 2
            elif row == 2 or bx == 6:
                g[y][x] = 7 if (row == 2 and bx == 6) else 3
            else:
                body = 1 if piece in (1, 3) else 0
                g[y][x] = 1 if nz[y][x] < 0.30 else body
    return g


def tex_plank():
    """Four boards, three texels each and a gap; joints staggered; grain.
    Each board is a raised slat: its top row a highlight, its bottom row in
    deep shade, the board end right of a joint lit and the end left of it
    shaded, and a grain streak along the middle row."""
    g = _grid()
    nz = _smooth(121, 8, 2)
    joints = {0: 11, 1: 4, 2: 14, 3: 7}
    for y in range(N):
        board, row = y // 4, y % 4
        j = joints[board]
        for x in range(N):
            if row == 3 or x == j:
                g[y][x] = 6
            elif x == _wrap(j + 1):
                g[y][x] = 4 if row < 2 else 2
            elif x == _wrap(j - 1):
                g[y][x] = 7 if row > 0 else 3
            elif row == 0:
                g[y][x] = 4 if nz[y][x] > 0.45 else 2
            elif row == 2:
                g[y][x] = 7 if nz[y][x] < 0.55 else 3
            else:
                g[y][x] = 0 if nz[y][x] > 0.42 else 5
        if row == 1:
            s = (board * 5 + 3) % N
            for k in range(5):
                if g[y][_wrap(s + k)] in (0, 5):
                    g[y][_wrap(s + k)] = 1
    for board, j in joints.items():
        y = board * 4 + 1
        g[y][_wrap(j + 2)] = 6
        g[y][_wrap(j - 2)] = 6
    return g


def tex_masonry():
    """Dressed stone: bevelled blocks eight texels square, half-bond. The
    bevel is a chamfer: a highlight along each block's top, a lit left edge,
    a deep shade along its bottom and right, darker still in the bottom-right
    corner, and each block a slightly different body tone."""
    g = _grid()
    nz = _smooth(131, 4, 2)
    for y in range(N):
        for x in range(N):
            off = 4 if (y // 8) % 2 else 0
            bx, by = (x + off) % 8, y % 8
            piece = ((x + off) // 8 + (y // 8)) % 2
            if bx == 7 or by == 7:
                g[y][x] = 7
            elif by == 0 and bx < 6:
                g[y][x] = 4
            elif bx == 0 and by < 6:
                g[y][x] = 2
            elif bx == 6 and by == 6:
                g[y][x] = 7
            elif bx == 6 or by == 6:
                g[y][x] = 3
            else:
                v = nz[y][x]
                if piece:
                    g[y][x] = 1 if v < 0.35 else (0 if v > 0.6 else 5)
                else:
                    g[y][x] = 5 if v < 0.3 else (6 if v > 0.55 else 0)
    return g


def tex_torch():
    """A lamp: dark frame, four panes, a hot core in each."""
    g = _grid()
    for y in range(N):
        for x in range(N):
            if x in (0, 15) or y in (0, 15):
                g[y][x] = 3
            elif x in (7, 8) or y in (7, 8):
                g[y][x] = 7 if (x in (7, 8) and y in (7, 8)) else 1
            else:
                px = (x - 1) if x < 7 else (x - 9)
                py = (y - 1) if y < 7 else (y - 9)
                d = abs(px - 2.5) + abs(py - 2.5)
                g[y][x] = 6 if d < 1.2 else (2 if d < 2.4 else (5 if d < 3.6 else (0 if d < 4.6 else 4)))
    return g


def tex_lava():
    g = _grid()
    nz = _smooth(141, 8, 2)
    nz2 = _smooth(142, 4, 1)
    for y in range(N):
        for x in range(N):
            v = nz[y][x] * 0.7 + nz2[y][x] * 0.3
            g[y][x] = (7 if v < 0.28 else 3 if v < 0.36 else 1 if v < 0.46 else 5 if v < 0.54
                       else 0 if v < 0.62 else 4 if v < 0.70 else 2 if v < 0.78 else 6)
    return g


def tex_bedrock():
    return _rock(151, 7, 7, 3, 0, 1, 2, 6)


def tex_diamond():
    g = _rock(161, 5, 7, 1, 2, 2, 2, 2)
    # four cut gems standing proud of the rock, each a rhombus of four facets:
    # the one facing up-left lit, the two side ones mid, the lower-right one
    # dark, a glint on the lit facet, and a one-texel shadow down-right.
    gem = set()
    for cx, cy in ((3, 3), (11, 2), (6, 10), (13, 12)):
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                if abs(dx) + abs(dy) > 2:
                    continue
                x, y = _wrap(cx + dx), _wrap(cy + dy)
                gem.add((x, y))
                if dx <= 0 and dy <= 0 and (dx, dy) != (0, 0):
                    k = 4
                elif dx >= 0 and dy >= 0 and (dx, dy) != (0, 0):
                    k = 5
                else:
                    k = 3
                g[y][x] = k
        g[_wrap(cy - 1)][_wrap(cx - 1)] = 6
    for (x, y) in list(gem):
        s = (_wrap(x + 1), _wrap(y + 1))
        if s not in gem:
            g[s[1]][s[0]] = 7
    return g


def tex_glass():
    """Curtain-wall glass: four panes in a dark frame, a sky streak running
    down-left across each pane, darker toward the bottom of the pane."""
    g = _grid()
    for y in range(N):
        for x in range(N):
            px, py = x % 8, y % 8
            if px == 7 or py == 7:
                g[y][x] = 7
            elif px == 0 or py == 0:
                g[y][x] = 6 if (px == 0 and py == 0) else 5
            else:
                streak = (px + py) in (5, 6) or (px + py) == 10
                if streak:
                    g[y][x] = 4 if (px + py) != 10 else 3
                else:
                    g[y][x] = 2 if py < 3 else (0 if py < 5 else 1)
    return g


def tex_neon():
    """Two lit tubes across a dark backing: core, glow and halo, with the
    brackets that hold them."""
    g = _grid()
    for y in range(N):
        for x in range(N):
            d = min(abs(y - 4), abs(y - 11))
            if d == 0:
                g[y][x] = 6
            elif d == 1:
                g[y][x] = 5 if (x % 8) else 4
            elif d == 2:
                g[y][x] = 3
            else:
                g[y][x] = 2 if x in (0, 15) or y in (0, 15) else (7 if d == 3 else 1)
    return g


def tex_sign():
    """A lit sign panel: a frame, and a block glyph drawn in hot magenta."""
    g = _grid()
    glyph = ["................",
             "................",
             "..##########....",
             "..#........#....",
             "..#.######.#....",
             "..#.#....#.#....",
             "..#.#.##.#.#....",
             "..#.#.##.#.#....",
             "..#.#....#.#....",
             "..#.######.#....",
             "..#........#....",
             "..##########.##.",
             ".............##.",
             "..........####..",
             "................",
             "................"]
    for y in range(N):
        for x in range(N):
            if x in (0, 15) or y in (0, 15):
                g[y][x] = 2 if (x == 0 or y == 0) else 1
            elif glyph[y][x] == "#":
                g[y][x] = 5 if (x + y) % 5 else 4
            else:
                near = any(glyph[(y + dy) % N][(x + dx) % N] == "#"
                           for dx in (-1, 0, 1) for dy in (-1, 0, 1))
                g[y][x] = 0 if near else (3 if (x + y) % 2 else 6)
    return g


def tex_glow():
    """The shop wall: four bevelled tiles eight texels square, dark grout
    between them, and in each tile a hot diamond core ringed by body."""
    g = _grid()
    for y in range(N):
        for x in range(N):
            bx, by = x % 8, y % 8
            if bx == 7 or by == 7:
                g[y][x] = 6
            elif bx == 6 and by == 6:
                g[y][x] = 7
            elif by == 0 or bx == 0:
                g[y][x] = 4 if (by == 0 and bx == 0) else 2
            elif bx == 6 or by == 6:
                g[y][x] = 3
            else:
                d = abs(bx - 3) + abs(by - 3)
                g[y][x] = 5 if d <= 1 else (4 if d == 2 else (0 if d == 3 else 1))
    return g


def tex_water():
    # Long soft ripples running across the face, a few glints on their crests.
    g = _grid()
    nz = _smooth(301, 8, 2)
    nz2 = _smooth(302, 16, 1)
    for y in range(N):
        for x in range(N):
            v = nz[y][x] * 0.55 + nz2[(y * 2) % N][x] * 0.45
            g[y][x] = (7 if v < 0.24 else 3 if v < 0.34 else 1 if v < 0.45 else 0 if v < 0.56
                       else 5 if v < 0.66 else 2 if v < 0.76 else 4 if v < 0.86 else 6)
    return g


def tex_basalt():
    return _rock(311, 6, 7, 3, 0, 1, 2, 4)


def tex_magma():
    # Plates of dark rock; the cracks between them are lit, hottest at the
    # middle of a crack.
    g = _grid()
    nz = _smooth(321, 8, 2)
    nz2 = _smooth(322, 4, 1)
    for y in range(N):
        for x in range(N):
            v = nz[y][x] * 0.65 + nz2[y][x] * 0.35
            d = abs(v - 0.5)
            g[y][x] = (6 if d < 0.012 else 5 if d < 0.030 else 4 if d < 0.052 else 0 if d < 0.085
                       else 1 if d < 0.16 else 2 if d < 0.24 else 3 if d < 0.34 else 7)
    return g


def tex_ice():
    # Smooth, with a few long pale streaks and the odd dark crack.
    g = _grid()
    nz = _smooth(331, 16, 1)
    nz2 = _smooth(332, 8, 2)
    for y in range(N):
        for x in range(N):
            v = nz[y][(x + y) % N] * 0.6 + nz2[y][x] * 0.4
            g[y][x] = (7 if v < 0.20 else 3 if v < 0.30 else 1 if v < 0.42 else 0 if v < 0.56
                       else 5 if v < 0.66 else 2 if v < 0.78 else 4 if v < 0.90 else 6)
    return g


MAKERS = {
    "grass": tex_grass, "dirt": tex_dirt, "stone": tex_stone, "wood": tex_wood,
    "leaves": tex_leaves, "coal": tex_coal, "iron": tex_iron, "sand": tex_sand,
    "snow": tex_snow, "brick": tex_brick, "plank": tex_plank, "masonry": tex_masonry,
    "torch": tex_torch, "lava": tex_lava, "bedrock": tex_bedrock, "diamond": tex_diamond,
    "glass": tex_glass, "neon": tex_neon, "sign": tex_sign,
    "glow": tex_glow,
    "water": tex_water, "basalt": tex_basalt, "magma": tex_magma, "ice": tex_ice,
}

TEXTURES = {name: _rows(f()) for name, f in MAKERS.items()}
TOP_TEXTURES = {"grass": _rows(tex_grass_top()), "wood": _rows(tex_wood_top())}


# The order they are emitted in, which must match world::Block.
ORDER = ["grass", "dirt", "stone", "wood", "leaves", "coal", "iron", "sand",
         "snow", "brick", "plank", "masonry", "torch", "lava", "bedrock",
         "diamond", "glass", "neon", "sign",
         "glow", "water", "basalt", "magma", "ice"]


def parse(name, art):
    """ASCII art -> [v][u] indices, validating shape and glyphs as it goes."""
    rows = [ln.strip() for ln in art.strip().splitlines()]
    if len(rows) != TEX_N:
        sys.exit(f"{name}: {len(rows)} rows, expected {TEX_N}")
    grid = []
    for y, row in enumerate(rows):
        if len(row) != TEX_N:
            sys.exit(f"{name}: row {y} is {len(row)} wide, expected {TEX_N}")
        out = []
        for x, ch in enumerate(row):
            if not ch.isdigit() or int(ch) >= TEXELS:
                sys.exit(f"{name}: row {y} col {x}: '{ch}' is not 0..{TEXELS - 1}")
            out.append(int(ch))
        grid.append(out)
    return grid


def check_entry0(root):
    """Palette entry 0 has to be the material's colour in content/blocks.h.

    It is what the block fades to at distance, what fills its top face, and
    what its break-particles are made of. If it drifts, near and far versions
    of the same block stop agreeing and nothing in the build would say so.
    """
    # The table moved from world.cpp to content/blocks.h; read whichever has it.
    table = None
    for rel in (("src", "content", "blocks.h"), ("src", "world.cpp")):
        f = root.joinpath(*rel)
        if f.exists():
            table = re.search(r"kInfo\[B_COUNT\]\s*=\s*\{(.*?)\n\};", f.read_text(), re.S)
            if table:
                break
    if not table:
        sys.exit("could not find kInfo[] in src/content/blocks.h or src/world.cpp")
    found = {}
    for m in re.finditer(r'\{\s*"(\w+)",\s*(\d+),\s*(\d+),\s*(\d+),', table.group(1)):
        found[m.group(1)] = (int(m.group(2)), int(m.group(3)), int(m.group(4)))
    bad = []
    for name in ORDER:
        want = found.get(name)
        if want is None:
            sys.exit(f"{name} is not in the kInfo table")
        if PALETTES[name][0] != want:
            bad.append(f"  {name}: entry 0 is {PALETTES[name][0]}, kInfo says {want}")
    if bad:
        sys.exit("palette entry 0 has drifted from world.cpp:\n" + "\n".join(bad))


def emit(root):
    check_entry0(root)
    grids = {n: parse(n, TEXTURES[n]) for n in ORDER}
    tops = [n for n in ORDER if n in TOP_TEXTURES]
    top_grids = {n: parse(n + " (top)", TOP_TEXTURES[n]) for n in tops}

    L = []
    L.append("// GENERATED by tools/make-textures.py — do not edit by hand.")
    L.append("//")
    L.append("// One byte per texel, an index into the material's palette below.")
    L.append("// Stored COLUMN-major as [material][u][v]: a wall span is one column of")
    L.append("// the face read top to bottom, so this makes it sixteen contiguous bytes.")
    L.append("#pragma once")
    L.append("")
    L.append("#include <stdint.h>")
    L.append("")
    L.append("namespace textures {")
    L.append("")
    L.append(f"constexpr int TEX_N  = {TEX_N};   // texels across a face")
    L.append(f"constexpr int TEXELS = {TEXELS};   // authored colours per material")
    L.append("")
    L.append("// Palette entry 0 is the material's colour from world.cpp's kInfo table;")
    L.append("// the generator refuses to run if the two have drifted apart.")
    L.append(f"static const uint8_t kTexPal[{len(ORDER)}][TEXELS][3] = {{")
    for name in ORDER:
        entries = ", ".join("{%3d,%3d,%3d}" % c for c in PALETTES[name])
        L.append(f"  {{ {entries} }},   // {name}")
    L.append("};")
    L.append("")
    L.append(f"static const uint8_t kTexel[{len(ORDER)}][TEX_N][TEX_N] = {{")
    for name in ORDER:
        g = grids[name]
        L.append(f"  {{  // {name}")
        for u in range(TEX_N):
            col = ",".join(str(g[v][u]) for v in range(TEX_N))
            L.append(f"    {{ {col} }},")
        L.append("  },")
    L.append("};")
    L.append("")
    L.append("// Top faces, for the materials whose top is not their side.")
    L.append("//")
    L.append("// kTopOf indexes kTopTexel, or is TOP_NONE where the material's own tile")
    L.append("// serves both. Sparse on purpose: a second tile for every material would")
    L.append("// double the texel table, and the texels live in SRAM because reading them")
    L.append("// from flash cost milliseconds a frame.")
    L.append(f"constexpr int TOP_N    = {len(tops)};")
    L.append("constexpr uint8_t TOP_NONE = 255;")
    if tops:
        L.append(f"static const uint8_t kTopTexel[TOP_N][TEX_N][TEX_N] = {{")
        for name in tops:
            g = top_grids[name]
            L.append(f"  {{  // {name}")
            for u in range(TEX_N):
                col = ",".join(str(g[v][u]) for v in range(TEX_N))
                L.append(f"    {{ {col} }},")
            L.append("  },")
        L.append("};")
    else:
        L.append("static const uint8_t kTopTexel[1][TEX_N][TEX_N] = {};")
    idx = {n: i for i, n in enumerate(tops)}
    entries = ", ".join(
        (str(idx[n]) if n in idx else "TOP_NONE") for n in ORDER)
    L.append(f"static const uint8_t kTopOf[{len(ORDER)}] = {{ {entries} }};")
    L.append("")
    L.append("// The mean colour of each face, over its 256 texels: a far level of detail")
    L.append("// for a renderer that draws distant blocks as one colour. Entry 0 of the")
    L.append("// palette is the material's own colour; this is what its face averages to.")
    L.append(f"static const uint8_t kTexAvg[{len(ORDER)}][3] = {{")
    for name in ORDER:
        r, g, b = mean_rgb(name, grids[name])
        L.append(f"  {{ {r:3d}, {g:3d}, {b:3d} }},   // {name}")
    L.append("};")
    if tops:
        L.append("static const uint8_t kTopAvg[TOP_N][3] = {")
        for name in tops:
            r, g, b = mean_rgb(name, top_grids[name])
            L.append(f"  {{ {r:3d}, {g:3d}, {b:3d} }},   // {name} (top)")
        L.append("};")
    L.append("")
    L.append("}  // namespace textures")
    L.append("")

    out = root / "src" / "textures.h"
    out.write_text("\n".join(L))
    print(f"wrote {out} — {len(ORDER)} materials, "
          f"{(len(ORDER) + len(tops)) * TEX_N * TEX_N} texels "          f"({len(tops)} top faces), "
          f"{(len(ORDER) + len(tops)) * TEX_N * TEX_N + len(ORDER) * TEXELS * 3} bytes of flash")


def mean_rgb(name, grid):
    pal = PALETTES[name]
    n = TEX_N * TEX_N
    return tuple(round(sum(pal[grid[v][u]][c] for v in range(TEX_N) for u in range(TEX_N)) / n)
                 for c in range(3))


def preview(root, outdir):
    """Each face tiled 2x2 at 6x, so seams and calmness both show."""
    from PIL import Image
    Z, T = 6, 2
    cell = TEX_N * Z * T + 8
    cols = 6
    names = ORDER + [n + " (top)" for n in ORDER if n in TOP_TEXTURES]
    rows = (len(names) + cols - 1) // cols
    im = Image.new("RGB", (cols * cell, rows * cell), (30, 32, 38))
    px = im.load()
    for k, nm in enumerate(names):
        base = nm.split(" ")[0]
        g = parse(nm, TOP_TEXTURES[base] if nm.endswith("(top)") else TEXTURES[base])
        pal = PALETTES[base]
        ox, oy = (k % cols) * cell + 4, (k // cols) * cell + 4
        for y in range(TEX_N * Z * T):
            for x in range(TEX_N * Z * T):
                v = g[(y // Z) % TEX_N][(x // Z) % TEX_N]
                px[ox + x, oy + y] = pal[v]
    outdir.mkdir(parents=True, exist_ok=True)
    im.save(outdir / "textures.png")
    print(f"wrote {outdir / 'textures.png'}")


def show():
    for name in ORDER:
        g = parse(name, TEXTURES[name])
        print(f"\n{name}:")
        for row in g:
            print("    " + "".join(str(v) for v in row))
        if name in TOP_TEXTURES:
            print(f"{name} (top):")
            for row in parse(name + " (top)", TOP_TEXTURES[name]):
                print("    " + "".join(str(v) for v in row))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--show", action="store_true",
                    help="print the parsed art back instead of writing the header")
    ap.add_argument("--png", default=None, help="also write a preview sheet here")
    ap.add_argument("--out", default=None, help="repository root")
    a = ap.parse_args()
    root = Path(a.out) if a.out else Path(__file__).resolve().parent.parent
    _check_light()
    if a.show:
        show()
    else:
        emit(root)
    if a.png:
        preview(root, Path(a.png))


if __name__ == "__main__":
    main()
