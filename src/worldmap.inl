// =============================================================================
//  worldmap.inl — the world map on M (hud.h, "the world map")
//
//  Included once, by hud.cpp, inside namespace ui, after its helpers.
//
//  The whole screen is the map, drawn from the world itself: inside the window
//  a big world keeps loaded, every cell as it stands, buildings and the
//  player's own work included; past the window, where the browser and the
//  host can answer (world::farField), the bare generated ground. The board
//  keeps only its window, and past it the map is blank.
//
//  The world is shown once, not tiled: it wraps round at its edges for the
//  player, but on the map it is one square, from cell 0 to the last, with a
//  dotted line round it and nothing past that line.
//
//  One sample per 2 x 2 logical pixels, 240 x 160 of them, written straight
//  into the stored rows: a few tens of thousands of cell reads a redraw, and the
//  map is a still screen, so it is redrawn only while something moves.
// =============================================================================

static const float kMapPpc[WMAP_ZOOM_N] = { 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f };

float mapPpc(int zoom) {
  return kMapPpc[zoom < 0 ? 0 : (zoom >= WMAP_ZOOM_N ? WMAP_ZOOM_N - 1 : zoom)];
}

int mapZoomMin() {
  const int S = world::worldCells();
  for (int z = 0; z < WMAP_ZOOM_N; ++z)
    if ((float)S * kMapPpc[z] >= (float)WMAP_FIT) return z;
  return WMAP_ZOOM_N - 1;
}

// The two lines of keys along the bottom, for a keyboard or for the touch pad.
// Each fits between the 8-pixel margins (test_render's test_world_map).
const char* mapHint(bool touch, int line) {
  static const char* const kKeys[2] = { "Arrows move  S D turn  + - or W A zoom",
                                        "TAB distance  ENTER you  T teleport  M back" };
  static const char* const kTouch[2] = { "Arrows move  LOOK turn  MINE BUILD zoom",
                                         "CRAFT dist OK you JUMP teleport PAUSE back" };
  return (touch ? kTouch : kKeys)[line ? 1 : 0];
}

float mapPlayerX(const game::State& s) { return world::worldPX(s.cam.px); }
float mapPlayerY(const game::State& s) { return world::worldPY(s.cam.py); }

bool mapShop(float& wx, float& wy) {
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on) return false;
  wx = world::worldPX((float)r.x + 0.5f);
  wy = world::worldPY((float)r.y + 0.5f);
  return true;
}

bool mapPortal(const game::State& s, float& wx, float& wy) {
  if (!s.portalOn) return false;
  wx = world::worldPX((float)s.portalX + 0.5f);
  wy = world::worldPY((float)s.portalY + 0.5f);
  return true;
}

// How far a world position is from the map's middle: straight across the one
// square the map shows, never round the back of the world.
static float mapDelta(float from, float to) { return to - from; }

constexpr uint16_t C_MAP_UNKNOWN = pack(0x16, 0x16, 0x1e);
constexpr uint16_t C_MAP_VOID    = pack(0x08, 0x0a, 0x14);   // past the world's edge
constexpr uint16_t C_MAP_EDGE    = pack(0xf0, 0xf0, 0xf0);
constexpr uint16_t C_MAP_RING    = pack(0xff, 0xe0, 0x66);
constexpr uint16_t C_MAP_YOU     = pack(0xff, 0x5a, 0x3c);
constexpr uint16_t C_MAP_SHOP    = pack(0xd0, 0x8c, 0xff);   // the room's glow, lilac
constexpr uint16_t C_MAP_PORTAL  = pack(0x5c, 0xe0, 0xff);

// One world cell's color: its top block, lighter the higher it stands, so the
// lie of the land reads without its colors. Black where the column is empty.
static uint16_t mapCell(int wx, int wy) {
  const int S = world::worldCells();
  if (wx < 0 || wy < 0 || wx >= S || wy >= S) return C_MAP_VOID;
  int h;
  uint8_t top;
  int lx = wx, ly = wy;
  if (!world::windowed() || world::localOf(wx, wy, lx, ly)) {
    h = (int)world::height(lx, ly);
    top = world::topMat(lx, ly);
  } else if (world::farField()) {
    world::farGround(wx, wy, h, top);
  } else {
    return C_MAP_UNKNOWN;
  }
  if (h <= 0) return C_SHADOW;
  const world::BlockInfo& b = world::info(top);
  int mul = 136 + h * 9;
  mul = mul < 100 ? 100 : (mul > 330 ? 330 : mul);
  auto sc = [mul](int v) { v = v * mul / 256; return (uint8_t)(v > 255 ? 255 : v); };
  return pack(sc(b.r), sc(b.g), sc(b.b));
}

// A filled triangle, scanned a logical row at a time in spans two pixels wide
// at even columns, so the board and the browser draw the same shape.
static void mapTri(float ax, float ay, float bx, float by, float cx, float cy, uint16_t col) {
  const float xs[3] = { ax, bx, cx }, ys[3] = { ay, by, cy };
  float y0 = ys[0], y1 = ys[0];
  for (int i = 1; i < 3; ++i) { if (ys[i] < y0) y0 = ys[i]; if (ys[i] > y1) y1 = ys[i]; }
  for (int y = (int)floorf(y0); y <= (int)ceilf(y1); ++y) {
    const float fy = (float)y + 0.5f;
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 3; ++i) {
      const int j = (i + 1) % 3;
      const float ya = ys[i], yb = ys[j];
      if ((fy < ya && fy < yb) || (fy > ya && fy > yb) || ya == yb) continue;
      const float x = xs[i] + (xs[j] - xs[i]) * (fy - ya) / (yb - ya);
      if (x < lo) lo = x;
      if (x > hi) hi = x;
    }
    if (lo > hi) continue;
    const int x0 = even((int)floorf(lo)), x1 = even((int)ceilf(hi) + 1);
    if (x1 > x0) render::rect(x0, y, x1 - x0, 1, col);
  }
}

void worldMap(const game::State& s, const MapView& v) {
  Logical lu;
  const float ppc = mapPpc(v.zoom);
  const float ca = cosf(v.ang), sa = sinf(v.ang);
  const float inv = 1.0f / ppc;

  // The ground: sample row by row, the world position stepping along a row.
  static uint16_t line[WMAP_W / 2];
  for (int y = 0; y < WMAP_H; y += 2) {
    const bool f0 = render::inField(y), f1 = render::inField(y + 1);
    if (!f0 && !f1) continue;
    const float dy = (float)(y + 1 - WMAP_H / 2);
    float wx = v.cx + ((float)(1 - WMAP_W / 2) * ca - dy * sa) * inv;
    float wy = v.cy + ((float)(1 - WMAP_W / 2) * sa + dy * ca) * inv;
    const float sx = 2.0f * ca * inv, sy = 2.0f * sa * inv;
    for (int i = 0; i < WMAP_W / 2; ++i) {
      line[i] = mapCell((int)floorf(wx), (int)floorf(wy));
      wx += sx; wy += sy;
    }
    for (int r = y; r < y + 2; ++r) {
      uint16_t* p = render::rowPtr(r);
      if (!p) continue;
      for (int c = 0; c < render::FB_W; ++c) p[c] = line[(c << render::XSHIFT) >> 1];
    }
  }

  // World to screen, for the edge, the ring and the player.
  auto toScreen = [&](float wx, float wy, float& sx, float& sy) {
    const float ox = mapDelta(v.cx, wx), oy = mapDelta(v.cy, wy);
    sx = (float)(WMAP_W / 2) + (ox * ca + oy * sa) * ppc;
    sy = (float)(WMAP_H / 2) + (-ox * sa + oy * ca) * ppc;
  };
  const float pwx = mapPlayerX(s), pwy = mapPlayerY(s);
  float px, py;
  toScreen(pwx, pwy, px, py);

  // The world's edge, dotted, every 4 pixels along each side.
  {
    const float S = (float)world::worldCells();
    const float cx[4] = { 0, S, S, 0 }, cy[4] = { 0, 0, S, S };
    for (int e = 0; e < 4; ++e) {
      float ax, ay, bx, by;
      toScreen(cx[e], cy[e], ax, ay);
      toScreen(cx[(e + 1) % 4], cy[(e + 1) % 4], bx, by);
      const float len = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
      int n = (int)(len / 4.0f);
      n = n < 1 ? 1 : (n > 4000 ? 4000 : n);
      for (int k = 0; k <= n; ++k) {
        const float t = (float)k / (float)n;
        const int x = even((int)floorf(ax + (bx - ax) * t)), y = (int)floorf(ay + (by - ay) * t);
        if (x < 0 || x >= WMAP_W - 1 || y < 0 || y >= WMAP_H - 1) continue;
        render::rect(x, y, 2, 2, C_MAP_EDGE);
      }
    }
  }

  // How far the view reaches, as a ring round the player.
  const float R = v.reach * ppc;
  if (R >= 4.0f) {
    int n = (int)(6.2831853f * R / 3.0f);
    n = n < 24 ? 24 : (n > 1440 ? 1440 : n);
    for (int k = 0; k < n; ++k) {
      const float a = 6.2831853f * (float)k / (float)n;
      const int x = even((int)floorf(px + cosf(a) * R)), y = (int)floorf(py + sinf(a) * R);
      if (x < 0 || x >= WMAP_W - 1 || y < 0 || y >= WMAP_H - 1) continue;
      render::rect(x, y, 2, 2, C_MAP_RING);
    }
  }

  // The shop's way in and the portal, if placed: a diamond with its name,
  // kept on the screen's edge like the arrow when it is off the screen, so
  // the map always says which way the shop is. Drawn under the arrow.
  auto marker = [&](float wx, float wy, uint16_t col, const char* name) {
    float mx, my;
    toScreen(wx, wy, mx, my);
    const float m = 10.0f;
    if (mx < m) mx = m;
    if (mx > (float)WMAP_W - m) mx = (float)WMAP_W - m;
    if (my < WMAP_TOP + m) my = WMAP_TOP + m;
    if (my > (float)WMAP_BOTTOM - m) my = (float)WMAP_BOTTOM - m;
    for (int k = 0; k < 2; ++k) {
      const float r = k ? 6.0f : 8.0f;
      const uint16_t c = k ? col : C_SHADOW;
      mapTri(mx - r, my, mx + r, my, mx, my - r, c);
      mapTri(mx - r, my, mx + r, my, mx, my + r, c);
    }
    const int w = tw(name);
    const int lx = mx + 12.0f + (float)w <= (float)(WMAP_W - 4) ? (int)mx + 12 : (int)mx - 12 - w;
    tshadow(lx, (int)my - 7, name, col);
  };
  {
    float wx, wy;
    if (mapShop(wx, wy)) marker(wx, wy, C_MAP_SHOP, "Shop");
    if (mapPortal(s, wx, wy)) marker(wx, wy, C_MAP_PORTAL, "Portal");
  }

  // The player: an arrow the way the view faces, kept on the screen's edge
  // when the map has been moved away, so it can always be found.
  {
    float ax = px, ay = py;
    const float m = 14.0f;
    if (ax < m) ax = m;
    if (ax > (float)WMAP_W - m) ax = (float)WMAP_W - m;
    if (ay < WMAP_TOP + m) ay = WMAP_TOP + m;
    if (ay > (float)WMAP_BOTTOM - m) ay = (float)WMAP_BOTTOM - m;
    const float fx = s.cam.dx * ca + s.cam.dy * sa, fy = -s.cam.dx * sa + s.cam.dy * ca;
    const float qx = -fy, qy = fx;   // across the arrow
    auto arrow = [&](float k, uint16_t col) {
      mapTri(ax + fx * 11.0f * k, ay + fy * 11.0f * k,
             ax - fx * 7.0f * k + qx * 8.0f * k, ay - fy * 7.0f * k + qy * 8.0f * k,
             ax - fx * 3.0f * k, ay - fy * 3.0f * k, col);
      mapTri(ax + fx * 11.0f * k, ay + fy * 11.0f * k,
             ax - fx * 3.0f * k, ay - fy * 3.0f * k,
             ax - fx * 7.0f * k - qx * 8.0f * k, ay - fy * 7.0f * k - qy * 8.0f * k, col);
    };
    arrow(1.45f, C_SHADOW);
    arrow(1.0f, C_MAP_YOU);
  }

  // At the closest zoom, the cell in the middle is where T puts the player:
  // a box round it, square to the map.
  if (v.zoom == WMAP_ZOOM_N - 1) {
    const int cx = WMAP_W / 2, cy = WMAP_H / 2;
    for (int k = 0; k < 2; ++k) {
      const uint16_t col = k ? C_TEXT_HI : C_SHADOW;
      const int o = k ? 0 : 2;   // the shadow copy, down and right
      render::rect(cx - 12 + o, cy - 1 + o, 8, 2, col);
      render::rect(cx + 4 + o, cy - 1 + o, 8, 2, col);
      render::rect(cx - 2 + o, cy - 12 + o, 2, 8, col);
      render::rect(cx - 2 + o, cy + 4 + o, 2, 8, col);
    }
  }

  // The words: what this is and where, along the top; the keys along the
  // bottom. Each band darkens the map under it.
  render::dim(0, 0, WMAP_W, WMAP_TOP, 90);
  render::dim(0, WMAP_BOTTOM, WMAP_W, WMAP_H - WMAP_BOTTOM, 90);
  char buf[96];
  snprintf(buf, sizeof buf, "World map  %s %d", world::sizeName(world::worldSize()),
           world::worldCells());
  tplain(8, 4, buf, C_TEXT_HI);
  snprintf(buf, sizeof buf, "You %d, %d", (int)floorf(pwx), (int)floorf(pwy));
  tright(WMAP_W - 8, 4, buf, C_TEXT_HI, false);
  // Whole numbers only: the board's printf has no floating point.
  if (ppc >= 1.0f) snprintf(buf, sizeof buf, "Zoom %dx", (int)(ppc + 0.5f));
  else             snprintf(buf, sizeof buf, "Zoom 1/%d", (int)(1.0f / ppc + 0.5f));
  tplain(8, 22, buf, C_TEXT);
  if (v.dist > 0) snprintf(buf, sizeof buf, "Draw distance %d", v.dist);
  else            snprintf(buf, sizeof buf, "Draw distance Auto (%d)", (int)(v.reach + 0.5f));
  tright(WMAP_W - 8, 22, buf, C_MAP_RING, false);

  const bool touch = hal::caps().kFly == nullptr;
  tplain(8, WMAP_BOTTOM + 4, mapHint(touch, 0), C_TEXT);
  tplain(8, WMAP_BOTTOM + 22, mapHint(touch, 1), C_TEXT);
  if (v.note && *v.note) {
    const int w = tw(v.note), x = even(WMAP_W / 2 - w / 2);
    rdim(x - 10, WMAP_BOTTOM - 28, even(w + 20), 22, 70);
    tplain(x, WMAP_BOTTOM - 24, v.note, C_YELLOW);
  }
}
