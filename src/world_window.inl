// =============================================================================
//  world_window.inl -- world sizes above Small: the window cache, the pure
//  generator it is filled from, and the edit store. Included once, from
//  world.cpp, inside namespace world, after every writer it hooks.
//
//  A big world is never stored. The 96x96 grid is a window onto it: local
//  column lx holds world column lx + s_colDX[lx], local row ly holds world row
//  ly + s_rowDY[ly], and the window is 96 contiguous world columns and rows
//  starting at local (s_lx0, s_ly0). It is still a torus locally, so the far
//  seam of the window joins two world columns 96 apart; the player is kept 40
//  or more cells from it, past the fog.
//
//  Every window cell is a pure function of (seed, world x, world y), then the
//  edits replayed on top. Terrain is the Small generator's formula on periods
//  scaled to the world, which tile the world exactly, so the noise is seamless
//  on the wrap for the same reason Small's is. Structures come from a hash of
//  (seed, region): one building at most per 16x16 region, kept inside it, and
//  one natural feature at most per 4x4 cell, kept inside that. Neither can
//  reach across a boundary, so any cell can be generated alone, in any order,
//  and come out the same every time.
//
//  RAM on the board: the edit store 2048 x 5 = 10240 bytes, the deltas 384,
//  the parked frames 128, the plan caches 16 x 20 + 64 x 12 = 1088.
// =============================================================================

// ---- sizes ------------------------------------------------------------------

// The Globe is 4480 a side since 2026-12-11: four times the ground it had.
static const int16_t kSizeCells[WS_COUNT] = { 96, 256, 640, 4480 };
static const char* const kSizeName[WS_COUNT] = { "Small", "Medium", "Large", "Globe" };

int sizeCells(WorldSize ws) { return kSizeCells[(unsigned)ws < WS_COUNT ? ws : 0]; }
const char* sizeName(WorldSize ws) { return kSizeName[(unsigned)ws < WS_COUNT ? ws : 0]; }

static uint8_t s_nextSize = WS_SMALL;
static uint8_t s_size = WS_SMALL;
static int     s_S = W;                 // the world's side in cells
static int     s_lx0 = 0, s_ly0 = 0;    // local column and row the window starts at
static int     s_wx0 = 0, s_wy0 = 0;    // ...and the world column and row they hold
static bool    s_destroyed = false;     // destroyAll ran: every cell is bedrock
// The noise periods, scaled from Small's so features keep their size.
static int s_pTerrain = TERRAIN_PERIOD, s_pDetail = DETAIL_PERIOD;
static int s_pBiome = BIOME_PERIOD, s_pGrove = GROVE_PERIOD;

void setNextSize(WorldSize ws) { s_nextSize = (uint8_t)((unsigned)ws < WS_COUNT ? ws : WS_SMALL); }
WorldSize nextSize() { return (WorldSize)s_nextSize; }
WorldSize worldSize() { return (WorldSize)s_size; }
int worldCells() { return s_S; }
bool windowed() { return s_windowed; }

static void townSync();   // below: the town's local place, after the window moves

static inline int wrapS(int v) {
  v %= s_S;
  return v < 0 ? v + s_S : v;
}

int worldX(int lx) { lx = wrapX(lx); return lx + s_colDX[lx]; }
int worldY(int ly) { ly = wrapY(ly); return ly + s_rowDY[ly]; }

bool localOf(int wx, int wy, int& lx, int& ly) {
  const int kx = wrapS(wx - s_wx0), ky = wrapS(wy - s_wy0);
  if (kx >= W || ky >= H) return false;
  lx = (s_lx0 + kx) % W;
  ly = (s_ly0 + ky) % H;
  return true;
}

float worldPX(float lx) {
  const float f = floorf(lx);
  return (float)worldX((int)f) + (lx - f);
}
float worldPY(float ly) {
  const float f = floorf(ly);
  return (float)worldY((int)f) + (ly - f);
}
float worldDelta(float a, float b) {
  const float S = (float)s_S;
  float d = fmodf(b - a, S);
  if (d >  0.5f * S) d -= S;
  if (d < -0.5f * S) d += S;
  return d;
}

// Where in the window a local column or row is: 0 at the start, 95 at the end.
static inline int winCol(int lx) { int k = wrapX(lx) - s_lx0; return k < 0 ? k + W : k; }
static inline int winRow(int ly) { int k = wrapY(ly) - s_ly0; return k < 0 ? k + H : k; }

void windowReach(int lx, int ly, int& xLo, int& xHi, int& yLo, int& yHi) {
  const int kx = winCol(lx), ky = winRow(ly);
  xLo = -kx; xHi = W - 1 - kx;
  yLo = -ky; yHi = H - 1 - ky;
}

bool nearWindowEdge(float lx, float ly, int margin) {
  if (!s_windowed) return false;
  const int kx = winCol((int)floorf(lx)), ky = winRow((int)floorf(ly));
  return kx < margin || kx >= W - margin || ky < margin || ky >= H - margin;
}

// ---- the pure generator -------------------------------------------------------

static float valueNoiseS(int cx, int cy, int period, uint32_t seed) {
  const float x = (float)cx * ((float)period / (float)s_S);
  const float y = (float)cy * ((float)period / (float)s_S);
  int xi = (int)floorf(x), yi = (int)floorf(y);
  const float xf = x - (float)xi, yf = y - (float)yi;
  const float u = xf * xf * (3.0f - 2.0f * xf);
  const float v = yf * yf * (3.0f - 2.0f * yf);
  xi %= period; if (xi < 0) xi += period;
  yi %= period; if (yi < 0) yi += period;
  const int xn = (xi + 1 == period) ? 0 : xi + 1;
  const int yn = (yi + 1 == period) ? 0 : yi + 1;
  const float a = latticef(xi, yi, seed);
  const float b = latticef(xn, yi, seed);
  const float c = latticef(xi, yn, seed);
  const float d = latticef(xn, yn, seed);
  const float top = a + (b - a) * u;
  const float bot = c + (d - c) * u;
  return top + (bot - top) * v;
}

static inline float bigBiomeNoise(int wx, int wy) {
  return valueNoiseS(wx, wy, s_pBiome, (uint32_t)g_seed ^ 0xB10E5u);
}

// ---- the realms ---------------------------------------------------------------------
//
// A big world is ONE of each, laid out round its middle:
//
//                         snow land (north)
//                               |  frozen river
//        lava land (west) --- LAKE --- desert (east)
//                             island   \ river
//                               |  river
//                         forest (south)
//
// The lake is the middle of the world, with a small island in it. Three rivers
// leave it, north, east-south-east and south-south-west, and wind out through
// the lands to their far edge. Round the lake lies a ring of meadow, where the
// run starts (south shore) and the town stands. Past the meadow each quarter
// of the world is one land: the snow north, the desert east, the forest south,
// the lava land west. Their borders wobble with noise; none of them comes
// twice. The cloud banks hang over the meadow's north-east.
//
// Everything is a pure function of the world cell and the seed, like the rest
// of a big world, and scales with the world's side.

struct Lay {
  float lakeR, isleR, meadowR;   // radii from the middle, in cells
  float riverLen;                // how far a river runs from the middle
};
static Lay lay() {
  Lay l;
  const float S = (float)s_S;
  l.lakeR = S * 0.035f;
  if (l.lakeR < 14.0f) l.lakeR = 14.0f;
  l.isleR = l.lakeR * 0.22f;
  if (l.isleR < 4.0f) l.isleR = 4.0f;
  if (l.isleR > 26.0f) l.isleR = 26.0f;
  float ring = S * 0.05f;
  if (ring < 90.0f) ring = 90.0f;
  l.meadowR = l.lakeR + ring;
  l.riverLen = S * 0.46f;
  return l;
}

// The run's start: on the meadow, south of the lake.
static inline int spawnWX() { return s_S / 2; }
static inline int spawnWY() {
  const Lay l = lay();
  return wrapS(s_S / 2 + (int)(l.lakeR + (l.meadowR - l.lakeR) * 0.45f));
}

void spawnCell(int& wx, int& wy) {
  if (!s_windowed) { wx = W / 2; wy = H / 2; return; }
  wx = spawnWX(); wy = spawnWY();
}

// Squared torus distance from the world's spawn.
static inline int spawnD2(int wx, int wy) {
  int dx = wrapS(wx - spawnWX()), dy = wrapS(wy - spawnWY());
  if (dx > s_S / 2) dx -= s_S;
  if (dy > s_S / 2) dy -= s_S;
  return dx * dx + dy * dy;
}

// What stands at a world cell, before any height is worked out.
struct Spot {
  uint8_t kd;        // the land: a Kingdom
  bool    water;     // lake or river (ice in the snow land, lava in the lava land)
  bool    isle;      // the island in the lake
  float   shore;     // cells from the nearest water's edge, 0 in the water
  float   far;       // 1 over most of the world, falling to 0 at its far edge,
                     // where east meets west and north meets south: flat there
  float   coast;     // cells inland from the ocean, 99 where there is none near
  float   ridge;     // 0, or up to 1 on the crest of the mountains between lands
};

// A world this big or bigger has an ocean round its edge.
static inline bool hasOcean() { return s_S >= 600; }

static const float kRiverAng[3] = { -1.5708f, 0.3491f, 1.9199f };   // N, ESE, SSW
static const float kRiverPh[3] = { 0.7f, 2.9f, 4.6f };

static Spot spotAt(int wx, int wy) {
  wx = wrapS(wx); wy = wrapS(wy);
  const Lay l = lay();
  const uint32_t seed = (uint32_t)g_seed;
  float dx = (float)(wx - s_S / 2), dy = (float)(wy - s_S / 2);
  const float half = (float)s_S * 0.5f;
  if (dx > half) dx -= (float)s_S;
  if (dx < -half) dx += (float)s_S;
  if (dy > half) dy -= (float)s_S;
  if (dy < -half) dy += (float)s_S;
  const float r = sqrtf(dx * dx + dy * dy);
  const float n1 = valueNoiseS(wx, wy, s_pGrove, seed ^ 0x4B1Eu);
  Spot sp = { KD_NONE, false, false, 99.0f, 1.0f, 99.0f, 0.0f };
  {
    const float ax = dx < 0.0f ? -dx : dx, ay = dy < 0.0f ? -dy : dy;
    const float edge = half - (ax > ay ? ax : ay);
    if (edge < 40.0f) sp.far = edge < 4.0f ? 0.0f : (edge - 4.0f) / 36.0f;
  }

  // The ocean: everything past the coast, which wanders a little.
  if (hasOcean()) {
    const float nc = valueNoiseS(wx, wy, s_pBiome, seed ^ 0xC0A5u);
    const float coastR = (float)s_S * 0.40f * (0.93f + 0.11f * nc + 0.03f * n1);
    if (r > coastR) {
      sp.kd = KD_OCEAN;
      sp.water = true;
      sp.shore = 0.0f;
      sp.coast = 0.0f;
      return sp;
    }
    sp.coast = coastR - r;
  }

  // The lake, its island, and how far this cell is from the lake's edge.
  const float lakeEdge = l.lakeR * (0.86f + 0.28f * n1);
  const float isleEdge = l.isleR * (0.80f + 0.40f * n1);
  if (r < isleEdge) {
    sp.isle = true;
    sp.shore = isleEdge - r;
  } else if (r < lakeEdge) {
    sp.water = true;
    sp.shore = 0.0f;
  } else {
    sp.shore = r - lakeEdge;
  }

  // The three rivers: each a straight course from the lake, wound from side
  // to side by two waves.
  if (!sp.isle && !sp.water) {
    const float amp = (float)s_S * 0.013f < 12.0f ? 12.0f : (float)s_S * 0.013f;
    for (int k = 0; k < 3; ++k) {
      const float ca = cosf(kRiverAng[k]), sa = sinf(kRiverAng[k]);
      const float u = dx * ca + dy * sa;          // along the river
      if (u < l.lakeR * 0.7f || u > l.riverLen) continue;
      const float v = -dx * sa + dy * ca;         // across it
      const float fade = u < l.lakeR * 1.6f ? (u - l.lakeR * 0.7f) / (l.lakeR * 0.9f) : 1.0f;
      const float mid = fade * (amp * sinf(u * 0.011f + kRiverPh[k]) +
                                amp * 0.45f * sinf(u * 0.037f + kRiverPh[k] * 2.0f));
      float halfW = 3.5f + 1.5f * sinf(u * 0.043f + (float)k);
      if (u > l.riverLen - 24.0f) halfW *= (l.riverLen - u) / 24.0f;   // it thins out to nothing
      const float d = fabsf(v - mid) - halfW;
      if (d <= 0.0f) { sp.water = true; sp.shore = 0.0f; break; }
      if (d < sp.shore) sp.shore = d;
    }
  }

  // The land. Inside the meadow ring there is none; past it, a quarter each.
  //
  // Each land is ONE solid piece. The four borders are spokes from the middle,
  // each bent from side to side by two slow waves of the distance out, so a
  // border winds but never breaks up: no cell of one land lies inside another.
  // Along each border stands a ridge of mountains, with a pass here and there.
  const float n2 = valueNoiseS(wx, wy, s_pBiome, seed ^ 0x5EC7u);
  const float ringEdge = l.meadowR * (0.88f + 0.24f * n1);
  if (sp.coast < sp.shore) sp.shore = sp.coast;
  if (r < ringEdge) {
    if (r < lakeEdge) sp.kd = KD_LAKE;
    else if (dx > 0.0f && dy < 0.0f && r > l.lakeR + (l.meadowR - l.lakeR) * 0.35f &&
             r < l.lakeR + (l.meadowR - l.lakeR) * 0.85f && n2 > 0.35f)
      sp.kd = KD_CLOUD;
  } else {
    float a = atan2f(dy, dx) + 0.7854f;
    if (a < 0.0f) a += 6.2832f;
    if (a >= 6.2832f) a -= 6.2832f;
    float bendA = (float)s_S * 0.035f;
    if (bendA < 20.0f) bendA = 20.0f;
    if (bendA > 150.0f) bendA = 150.0f;
    const float f1 = 6.2832f / ((float)s_S * 0.20f), f2 = 6.2832f / ((float)s_S * 0.07f);
    int q = 0;
    float best = 99.0f, lat = 1.0e9f;
    for (int k = 0; k < 4; ++k) {
      const float ph = latticef(k, 7, seed ^ 0xB0D3u) * 6.2832f;
      float bend = bendA * (0.6f * sinf(r * f1 + ph) + 0.4f * sinf(r * f2 + ph * 2.3f)) / r;
      if (bend > 0.6f) bend = 0.6f;
      if (bend < -0.6f) bend = -0.6f;
      float d = a - ((float)k * 1.5708f + bend);      // how far past border k, turning
      while (d > 3.1416f) d -= 6.2832f;
      while (d < -3.1416f) d += 6.2832f;
      const float ad = d < 0.0f ? -d : d;
      if (ad * r < lat) lat = ad * r;
      if (d >= 0.0f && d < best) { best = d; q = k; }
    }
    sp.kd = q == 0 ? KD_DESERT : q == 1 ? KD_WOODS : q == 2 ? KD_LAVA : KD_ICE;

    // The ridge on the border.
    float rw = (float)s_S * 0.006f;
    if (rw < 14.0f) rw = 14.0f;
    if (rw > 30.0f) rw = 30.0f;
    if (lat < rw && !sp.water) {
      float pass = (valueNoiseS(wx, wy, s_pGrove, seed ^ 0x91D6u) - 0.30f) * (1.0f / 0.15f);
      if (pass < 0.0f) pass = 0.0f;
      if (pass > 1.0f) pass = 1.0f;
      float in = (r - ringEdge) * (1.0f / 24.0f);
      if (in > 1.0f) in = 1.0f;
      sp.ridge = (1.0f - lat / rw) * pass * in;
    }

    // Small lakes out in the lands: frozen in the snow, none in the lava.
    if (sp.kd != KD_LAVA && !sp.water && lat > rw + 8.0f && sp.shore > 14.0f &&
        r > ringEdge + 30.0f) {
      const float pn = valueNoiseS(wx, wy, s_pGrove, seed ^ 0x90D5u);
      if (pn > 0.84f) { sp.water = true; sp.shore = 0.0f; }
      else if (pn > 0.74f) {
        const float d = (0.84f - pn) * 100.0f;
        if (d < sp.shore) sp.shore = d;
      }
    }
  }
  return sp;
}

static uint8_t bigKingdom(int wx, int wy) { return spotAt(wx, wy).kd; }

// The land sets the biome: what grows, and what the scatter is.
static uint8_t bigBiome(int wx, int wy) {
  switch (bigKingdom(wx, wy)) {
    case KD_ICE:    return BIOME_TUNDRA;
    case KD_WOODS:  return BIOME_FOREST;
    case KD_LAVA:   return BIOME_DESERT;
    case KD_DESERT: return BIOME_DESERT;
    default:        return BIOME_PLAINS;
  }
}

// The ground height and top material of a world cell before anything is built
// on it: each land its own shape, the water cut one block into it, the landing
// pad folded in.
static int bigGround(int wx, int wy, uint8_t& top) {
  wx = wrapS(wx); wy = wrapS(wy);
  const uint32_t seed = (uint32_t)g_seed;
  const Spot sp = spotAt(wx, wy);
  const uint8_t kd = sp.kd;

  if (sp.water) {
    // Water lies a block below its banks. Through the snow land it is ice, to
    // walk on; through the lava land it is lava.
    if (kd == KD_ICE)  { top = B_ICE; return GROUND; }
    if (kd == KD_LAVA) { top = B_LAVA; return GROUND - 1; }
    top = B_WATER;
    return GROUND - 1;
  }
  if (sp.coast < 3.0f) { top = B_SAND; return GROUND; }   // the beach
  if (sp.isle) {
    top = sp.shore < 2.5f ? (uint8_t)B_SAND : (uint8_t)B_GRASS;
    return GROUND + (sp.shore > 7.0f ? 1 : 0);
  }
  uint8_t surface = B_GRASS;
  float amp = 0.30f, rough = 0.25f;
  switch (kd) {
    case KD_ICE:    surface = B_SNOW;   amp = 0.78f; rough = 0.45f; break;
    case KD_DESERT: surface = B_SAND;   amp = 0.34f; rough = 0.08f; break;
    case KD_LAVA:   surface = B_BASALT; amp = 0.86f; rough = 0.55f; break;
    case KD_WOODS:  surface = B_GRASS;  amp = 0.0f;  rough = 0.0f;  break;
    default: break;
  }
  if (spawnD2(wx, wy) <= SPAWN_CLEAR * SPAWN_CLEAR) { top = surface; return GROUND; }

  const float n = valueNoiseS(wx, wy, s_pTerrain, seed) * (1.0f - rough)
                + valueNoiseS(wx, wy, s_pDetail, seed ^ 0x9e3779b9u) * rough;
  int rise = 0;
  if (amp > 0.0f && n > FLAT_BELOW) {
    const float t = (n - FLAT_BELOW) * (1.0f / (1.0f - FLAT_BELOW));
    rise = 1 + (int)(powf(t, RISE_CURVE) * amp * (float)(MAX_H - GROUND - 1));
  }
  // The land comes down to the water: flat at the edge, its full height ten
  // cells back.
  if (sp.shore < 10.0f) rise = (int)((float)rise * sp.shore * 0.1f);
  // ... and down to nothing at the far edge of the world, so the two sides
  // that meet there meet level.
  if (sp.far < 1.0f) rise = (int)((float)rise * sp.far);
  top = surface;

  // The mountains between the lands: bare rock, no snow cap, the same on
  // both sides of the border.
  if (sp.ridge > 0.0f) {
    float rr = sp.ridge * 20.0f +
               (valueNoiseS(wx, wy, s_pDetail, seed ^ 0x91D7u) - 0.5f) * 5.0f * sp.ridge;
    if (sp.shore < 10.0f) rr *= sp.shore * 0.1f;
    rr *= sp.far;
    const int ri = (int)rr;
    if (ri >= 2) {
      top = kd == KD_LAVA ? (uint8_t)B_BASALT : (uint8_t)B_STONE;
      int h = GROUND + (ri > rise ? ri : rise);
      return h > MAX_H ? MAX_H : h;
    }
  }

  if (kd == KD_LAVA) {
    // Terraces, not slopes: the rock stands in steps three blocks high.
    if (rise > 2) rise = rise / 3 * 3;
    // Veins of lava wind through it, banked with magma; pools lie on the flats.
    const float vein = valueNoiseS(wx, wy, s_pDetail * 2, seed ^ 0x1A7Bu);
    const float off = fabsf(vein - 0.5f);
    if (off < 0.016f && rise <= 6 && sp.far >= 1.0f) { top = B_LAVA; return GROUND - 1; }
    if (off < 0.034f && rise <= 6) { top = B_MAGMA; return GROUND; }
    if (rise == 0 && sp.far >= 1.0f && valueNoiseS(wx, wy, s_pDetail, seed ^ 0x1A7Au) < 0.30f) {
      top = B_LAVA;
      return GROUND - 1;
    }
    if (rise == 0 && latticef(wx, wy, seed ^ 0x3A63u) < 0.10f) top = B_MAGMA;
    return GROUND + rise;
  }
  if (kd == KD_ICE) {
    // Frozen ponds on the flats; the rest is snow to the top.
    if (rise == 0 && valueNoiseS(wx, wy, s_pDetail, seed ^ 0x1CE5u) < 0.27f) top = B_ICE;
    return GROUND + rise;
  }
  if (kd == KD_DESERT) {
    // Mesas: flat-topped red rock standing out of the dunes, in two steps.
    const float m = valueNoiseS(wx, wy, s_pGrove, seed ^ 0x3E5Au);
    if (m > 0.74f && sp.shore >= 10.0f && sp.far >= 1.0f) {
      top = B_BRICK;
      return GROUND + (m > 0.80f ? 9 : 5);
    }
    return GROUND + rise;
  }
  if (sp.shore < 2.0f && kd != KD_WOODS) top = B_SAND;   // a strip of beach
  int h = GROUND + rise;
  if (h > MAX_H) h = MAX_H;
  if (rise >= 16)      top = B_STONE;
  else if (rise >= 10) top = B_STONE;
  else if (rise >= 4)  top = (latticef(wx, wy, seed ^ 0xD1D7u) < 0.4f) ? B_DIRT : surface;
  return h;
}
static inline int bigHeight(int wx, int wy) { uint8_t t; return bigGround(wx, wy, t); }

// ---- the far terrain ----------------------------------------------------------
//
// bigGround, cached for the rays past the window: 1024 x 1024 cells indexed by
// world position modulo 1024, each tagged with which 1024-cell tile of the world
// it holds (the Globe is 2240 across) and the cache's generation, so a new
// world, a load or the world ender empties it by moving the generation on.
// 4 MB, so the browser and the host only; the board stops at its window.
#if !defined(ESP_PLATFORM)
constexpr int FAR_N = 1024;
static uint8_t  s_farH[FAR_N * FAR_N];
static uint8_t  s_farTop[FAR_N * FAR_N];
static uint16_t s_farTag[FAR_N * FAR_N];
static uint8_t  s_farGen = 1;

// What stands on a far cell: a tree, a spire, a building, the town or the
// player's own work, as one column. Defined after the plans and the edits.
static void farObjects(int wx, int wy, int& h, uint8_t& top);

static void farForget() {
  if (++s_farGen == 0) {
    for (int i = 0; i < FAR_N * FAR_N; ++i) s_farTag[i] = 0;
    s_farGen = 1;
  }
}

bool farField() { return s_windowed && !s_destroyed; }

void farGround(int wx, int wy, int& h, uint8_t& top) {
  wx = wrapS(wx); wy = wrapS(wy);
  const int i = (wy & (FAR_N - 1)) * FAR_N + (wx & (FAR_N - 1));
  const uint16_t tag = (uint16_t)((s_farGen << 8) | ((wx >> 10) << 4) | (wy >> 10));
  if (s_farTag[i] != tag) {
    uint8_t t = B_BEDROCK;
    int fh = bigGround(wx, wy, t);
    farObjects(wx, wy, fh, t);
    s_farH[i] = (uint8_t)fh;
    s_farTop[i] = t;
    s_farTag[i] = tag;
  }
  h = s_farH[i];
  top = s_farTop[i];
}
#else
static void farForget() {}
bool farField() { return false; }
void farGround(int, int, int& h, uint8_t& top) { h = 0; top = B_BEDROCK; }
#endif

// ---- buildings: one per 16x16 region at most ----------------------------------

constexpr int SLOT = 16;
constexpr int NAT  = 4;
enum : uint8_t { BK_NONE, BK_HOUSE, BK_RUIN, BK_TOWER };

struct SlotPlan {
  int16_t sx = -1, sy = -1;
  uint8_t kind = BK_NONE;
  uint8_t x0, y0, w, d;           // footprint in the region; a tower's centre is x0, y0
  uint8_t base, top;              // the platform, and a tower's roof
  uint8_t side, doorAt, doorW;
  uint8_t gaps, gx[2], gy[2];     // a ruin's knocked-out courses
};
#if !defined(ESP_PLATFORM)
constexpr int SLOT_CACHE = 8192;   // the far view asks about every region in sight
#else
constexpr int SLOT_CACHE = 16;
#endif
// On the heap, made once at start-up: as a plain array its default values
// would be megabytes of the program file.
static SlotPlan* const s_slotCache = new SlotPlan[SLOT_CACHE];

static inline uint32_t regionHash(int a, int b, uint32_t salt) {
  return hash32((uint32_t)a * 0x9E3779B1u ^ hash32((uint32_t)b * 0x85EBCA77u ^ salt)
                ^ (uint32_t)g_seed);
}

// Clear of the landing pad, and level enough: the same tests clearArea makes,
// on the pure heights. Returns the platform height levelArea would cut, or -1.
static int planLevel(int wx0, int wy0, int w, int d, int drop) {
  int lo = MAX_H, hi = 0, sum = 0;
  const int keep = (SPAWN_CLEAR + 2) * (SPAWN_CLEAR + 2);
  for (int y = wy0; y < wy0 + d; ++y)
    for (int x = wx0; x < wx0 + w; ++x) {
      if (spawnD2(x, y) <= keep) return -1;
      const int h = bigHeight(x, y);
      if (h < lo) lo = h;
      if (h > hi) hi = h;
      sum += h;
    }
  if (hi - lo > drop) return -1;
  const int n = w * d;
  return (sum + n / 2) / n;
}

static const SlotPlan& slotPlan(int sx, int sy) {
  SlotPlan& p = s_slotCache[((unsigned)sx * 73856093u ^ (unsigned)sy * 19349663u) & (SLOT_CACHE - 1)];
  if (p.sx == sx && p.sy == sy) return p;
  p = SlotPlan{};
  p.sx = (int16_t)sx; p.sy = (int16_t)sy;
  uint32_t rng = regionHash(sx, sy, 0x5107A11u) | 1u;
  auto next = [&rng](uint32_t n) {
    rng = rng * 1664525u + 1013904223u;
    return (int)((rng >> 16) % n);
  };
  const int roll = next(100);
  const int wx = sx * SLOT, wy = sy * SLOT;
  // Nothing is built where the region touches water, ice, lava or a mesa.
  for (int qy = 0; qy <= SLOT; qy += 4)
    for (int qx = 0; qx <= SLOT; qx += 4) {
      uint8_t t0;
      bigGround(wx + qx, wy + qy, t0);
      if (t0 == B_WATER || t0 == B_LAVA || t0 == B_MAGMA || t0 == B_ICE || t0 == B_BRICK) return p;
    }
  if (roll < 10 || (roll >= 10 && roll < 18)) {
    const bool house = roll < 10;
    const int w = 5 + next(2);
    const int d = 5 + next(2);
    // Inside the region with the margin each one clears: two for a house,
    // whose eave overhangs, one for a ruin.
    const int m = house ? 2 : 1;
    const int x0 = m + next((uint32_t)(SLOT - 2 * m - w + 1));
    const int y0 = m + next((uint32_t)(SLOT - 2 * m - d + 1));
    const int base = planLevel(wx + x0 - m, wy + y0 - m, w + 2 * m, d + 2 * m, 4);
    if (base < 2 || base + 5 > MAX_H) return p;
    p.kind = house ? BK_HOUSE : BK_RUIN;
    p.x0 = (uint8_t)x0; p.y0 = (uint8_t)y0; p.w = (uint8_t)w; p.d = (uint8_t)d;
    p.base = (uint8_t)base;
    p.side = (uint8_t)next(4);
    if (house) {
      p.doorW = 1;
      p.doorAt = (uint8_t)(1 + next((uint32_t)((p.side < 2 ? w : d) - 2)));
    } else {
      p.doorW = (uint8_t)(1 + next(2));
      p.doorAt = (uint8_t)(1 + next((uint32_t)((p.side < 2 ? w : d) - p.doorW - 1)));
      p.gaps = (uint8_t)(1 + next(2));
      for (int g = 0; g < p.gaps; ++g) {
        p.gx[g] = (uint8_t)(x0 + 1 + next((uint32_t)(w - 2)));
        p.gy[g] = (uint8_t)(next(2) ? y0 : y0 + d - 1);
      }
    }
  } else if (roll < 26) {
    const int cx = 4 + next(8), cy = 4 + next(8);
    const int base = planLevel(wx + cx - 4, wy + cy - 4, 9, 9, 5);
    if (base < 2) return p;
    const int top = base + 9 + next(3);
    if (top + 2 > MAX_H) return p;
    p.kind = BK_TOWER;
    p.x0 = (uint8_t)cx; p.y0 = (uint8_t)cy;
    p.base = (uint8_t)base; p.top = (uint8_t)top;
  }
  return p;
}

static const int8_t kTowerRing[24][2] = {
  {-3,-3},{-2,-3},{-1,-3},{0,-3},{1,-3},{2,-3},{3,-3},
  {3,-2},{3,-1},{3,0},{3,1},{3,2},{3,3},
  {2,3},{1,3},{0,3},{-1,3},{-2,3},{-3,3},
  {-3,2},{-3,1},{-3,0},{-3,-1},{-3,-2}
};

// What a building puts in one cell. h is the cell's ground before it.
static void buildCell(const SlotPlan& p, int ox, int oy, int lx, int ly, int wx, int wy,
                      int h) {
  const uint8_t surface = surfaceOf(bigBiome(wx, wy));
  if (p.kind == BK_TOWER) {
    const int dx = ox - p.x0, dy = oy - p.y0;
    if (dx < -4 || dx > 4 || dy < -4 || dy > 4) return;
    if (h != p.base) setCol(lx, ly, p.base, surface);
    if (dx >= -2 && dx <= 2 && dy >= -2 && dy <= 2) {
      const bool edge = dx == -2 || dx == 2 || dy == -2 || dy == 2;
      setCol(lx, ly, edge ? p.top + (((wx + wy) & 1) ? 2 : 0) : p.top, B_MASONRY);
      return;
    }
    for (int i = 0; i < 24; ++i) {
      if (kTowerRing[i][0] != dx || kTowerRing[i][1] != dy) continue;
      const int sh = p.base + 1 + i;
      if (sh < p.top) setCol(lx, ly, sh, B_MASONRY);
      break;
    }
    return;
  }

  const bool house = p.kind == BK_HOUSE;
  const int m = house ? 2 : 1;
  const int x0 = p.x0, y0 = p.y0, w = p.w, d = p.d;
  if (ox < x0 - m || ox >= x0 + w + m || oy < y0 - m || oy >= y0 + d + m) return;
  if (h != p.base) setCol(lx, ly, p.base, surface);
  const int wallTop = p.base + 4;
  const int fx = ox - x0, fy = oy - y0;
  const bool inside = fx >= 0 && fx < w && fy >= 0 && fy < d;
  const bool ex = fx == 0 || fx == w - 1, ey = fy == 0 || fy == d - 1;
  bool door = false;
  if (inside && (ex || ey)) {
    const int wall  = (fy == 0) ? 0 : (fy == d - 1) ? 1 : (fx == 0) ? 2 : 3;
    const int along = (wall < 2) ? fx : fy;
    door = !(ex && ey) && wall == p.side && along >= p.doorAt && along < p.doorAt + p.doorW;
    if (house) {
      if (ex && ey) setCol(lx, ly, wallTop, B_WOOD);
      else if (door) setSlab(lx, ly, p.base + HEADROOM, wallTop + 1, B_PLANK);
      else if (along == ((wall < 2) ? w : d) / 2) setCol(lx, ly, p.base + 2, B_PLANK);
      else setCol(lx, ly, wallTop, B_PLANK);
    } else if (!door) {
      bool gap = false;
      for (int g = 0; g < p.gaps; ++g) gap |= (ox == p.gx[g] && oy == p.gy[g]);
      setCol(lx, ly, gap ? p.base + 2 : wallTop, B_BRICK);
    }
  }
  if (house) {
    // The roof and its eave, one ring past the walls; not over the door,
    // whose lintel already carries it.
    if (!door && fx >= -1 && fx <= w && fy >= -1 && fy <= d)
      setSlab(lx, ly, wallTop, wallTop + 1, B_BRICK);
  } else if (fx >= 1 && fx < w - 1 && fy >= 1 && fy < d - 1) {
    setSlab(lx, ly, wallTop, wallTop + 1, B_BRICK);
  }
}

// ---- nature: one feature per 4x4 cell at most -------------------------------------

enum : uint8_t { NK_NONE, NK_TREE, NK_CACTUS, NK_SNAG, NK_BOULDER, NK_SPIRE };

struct NaturePlan {
  int16_t gx = -1, gy = -1;
  uint8_t kind = NK_NONE;
  uint8_t ax = 0, ay = 0;     // the anchor, 1 or 2 into the cell
  uint8_t a = 0;              // tree: logs; cactus, snag: top; spire: height
  uint8_t pine = 0;
  uint8_t arm[4] = {0, 0, 0, 0};   // cactus arms (0/1), spire shoulder tops (0 none)
  uint8_t mat = B_STONE;      // what a boulder or a spire is made of
};
#if !defined(ESP_PLATFORM)
constexpr int NAT_CACHE = 65536;
#else
constexpr int NAT_CACHE = 64;
#endif
static NaturePlan* const s_natCache = new NaturePlan[NAT_CACHE];

static const NaturePlan& naturePlan(int gx, int gy) {
  NaturePlan& p = s_natCache[((unsigned)gx * 73856093u ^ (unsigned)gy * 19349663u) & (NAT_CACHE - 1)];
  if (p.gx == gx && p.gy == gy) return p;
  p = NaturePlan{};
  p.gx = (int16_t)gx; p.gy = (int16_t)gy;
  // A building's region has no scatter in it at all.
  if (slotPlan(gx * NAT / SLOT, gy * NAT / SLOT).kind != BK_NONE) return p;
  uint32_t rng = regionHash(gx, gy, 0x7EE5u) | 1u;
  auto next = [&rng](uint32_t n) {
    rng = rng * 1664525u + 1013904223u;
    return (int)((rng >> 16) % n);
  };
  p.ax = (uint8_t)(1 + next(2));
  p.ay = (uint8_t)(1 + next(2));
  const int wx = gx * NAT + p.ax, wy = gy * NAT + p.ay;
  const int keep = SPAWN_CLEAR + 2;
  if (spawnD2(wx, wy) <= keep * keep) return p;
  const uint8_t biome = bigBiome(wx, wy);
  const Spot spot = spotAt(wx, wy);
  const uint8_t kd = spot.kd;
  const int roll = next(100);
  if (spot.water || spot.ridge > 0.1f || spot.coast < 3.0f) return p;
  {
    uint8_t t0;
    bigGround(wx, wy, t0);
    if (t0 == B_LAVA || t0 == B_MAGMA || t0 == B_ICE || t0 == B_BRICK) return p;
  }
  p.mat = kd == KD_LAVA ? (uint8_t)B_BASALT : (kd == KD_ICE ? (uint8_t)B_ICE : (uint8_t)B_STONE);
  const float grove = valueNoiseS(wx, wy, s_pGrove, (uint32_t)g_seed ^ 0x7A3Eu);
  const float gate = (biome == BIOME_FOREST) ? 0.36f : 0.56f;
  uint8_t kind = NK_NONE;
  if (spot.isle)
    kind = roll < 30 ? NK_TREE : NK_NONE;
  else if (kd == KD_LAVA)
    // Burnt snags and a great many spires: the lava land is a forest of rock.
    kind = roll < 8 ? NK_SNAG : roll < 34 ? NK_SPIRE : roll < 44 ? NK_BOULDER : NK_NONE;
  else if (kd == KD_ICE)
    // Pines in their groves, spikes of ice between them.
    kind = (grove >= 0.5f && roll < 45) ? NK_TREE
         : roll < 14 ? NK_SPIRE : roll < 19 ? NK_BOULDER : NK_NONE;
  else if (kd == KD_WOODS)
    kind = roll < 85 ? NK_TREE : NK_NONE;
  else switch (biome) {
    case BIOME_DESERT:
      kind = roll < 35 ? NK_CACTUS : roll < 40 ? NK_BOULDER : roll < 41 ? NK_SPIRE : NK_NONE;
      break;
    case BIOME_TUNDRA:
      kind = (grove >= gate && roll < 60) ? NK_TREE
           : roll < 15 ? NK_SNAG : roll < 22 ? NK_BOULDER : roll < 24 ? NK_SPIRE : NK_NONE;
      break;
    case BIOME_FOREST:
      kind = (grove >= gate && roll < 70) ? NK_TREE
           : roll < 10 ? NK_BOULDER : roll < 10 ? NK_SPIRE : NK_NONE;
      break;
    default:
      kind = (grove >= gate && roll < 60) ? NK_TREE
           : roll < 8 ? NK_BOULDER : roll < 10 ? NK_SPIRE : NK_NONE;
      break;
  }
  if (kind == NK_NONE) return p;

  int hs[3][3], lo = MAX_H, hi = 0;
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      const int h = bigHeight(wx + dx, wy + dy);
      hs[dy + 1][dx + 1] = h;
      if (h < lo) lo = h;
      if (h > hi) hi = h;
    }
  const int h0 = hs[1][1];
  static const int kD[4][2] = { {1,0},{-1,0},{0,1},{0,-1} };
  switch (kind) {
    case NK_TREE:
      if (h0 != GROUND) return p;
      p.pine = biome == BIOME_TUNDRA;
      p.a = (uint8_t)((p.pine ? 6 : 4) + next(2) + (kd == KD_WOODS ? 3 : 0));
      break;
    case NK_CACTUS:
      if (h0 != GROUND) return p;
      p.a = (uint8_t)(GROUND + 4 + next(3));
      for (int i = 0; i < 4; ++i)
        p.arm[i] = (uint8_t)(next(100) < 38 && hs[1 + kD[i][1]][1 + kD[i][0]] == GROUND);
      break;
    case NK_SNAG:
      if (h0 != GROUND) return p;
      p.a = (uint8_t)(GROUND + 5 + next(2));
      break;
    case NK_BOULDER:
      if (hi - lo > 1) return p;
      break;
    case NK_SPIRE: {
      if (hi - lo > 2) return p;
      const int h = 5 + next(4);
      p.a = (uint8_t)h;
      for (int i = 0; i < 4; ++i) {
        rng = rng * 1664525u + 1013904223u;
        if ((rng >> 16) % 100u >= 50u) continue;
        p.arm[i] = (uint8_t)(h0 + 2 + (int)((rng >> 8) % (uint32_t)(h / 2)));
      }
      break;
    }
    default: return p;
  }
  p.kind = kind;
  return p;
}

static const int8_t kRing8[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };

static void natureCell(const NaturePlan& p, int dx, int dy, int lx, int ly, int h) {
  if (dx < -1 || dx > 1 || dy < -1 || dy > 1) return;
  const bool centre = dx == 0 && dy == 0;
  int ring = -1;
  for (int i = 0; i < 8 && !centre; ++i)
    if (kRing8[i][0] == dx && kRing8[i][1] == dy) ring = i;
  switch (p.kind) {
    case NK_TREE: {
      const int trunkTop = GROUND + p.a;
      if (centre) {
        setCol(lx, ly, trunkTop, B_WOOD);
        setSlab(lx, ly, trunkTop, trunkTop + 1, B_LEAVES);
        return;
      }
      const int skirt = p.pine ? trunkTop - 3 : trunkTop - 2;
      const int top = p.pine ? trunkTop - 1 : ((ring < 4) ? trunkTop + 1 : trunkTop);
      int base = skirt;
      if (h + HEADROOM > base) base = h + HEADROOM;
      if (base < top) setSlab(lx, ly, base, top, B_LEAVES);
      return;
    }
    case NK_CACTUS:
      if (centre) setCol(lx, ly, p.a, B_LEAVES);
      else if (ring < 4 && p.arm[ring]) setSlab(lx, ly, p.a - 2, p.a - 1, B_LEAVES);
      return;
    case NK_SNAG:
      if (centre) setCol(lx, ly, p.a, B_WOOD);
      return;
    case NK_BOULDER: {
      const int d2 = dx * dx + dy * dy;
      setCol(lx, ly, h + (d2 == 0 ? 3 : (d2 <= 1 ? 2 : 1)), p.mat);
      return;
    }
    case NK_SPIRE:
      if (centre) setCol(lx, ly, h + p.a, p.mat);
      else if (ring < 4 && p.arm[ring]) setCol(lx, ly, p.arm[ring], p.mat);
      return;
    default: return;
  }
}

// ---- the edit store ---------------------------------------------------------------
//
// One entry a block: the key is the world cell and z, the value the material
// put there or EDIT_AIR for a block taken out. Open addressing homed by the
// column alone, so every edit of a column sits in one probe run and a strip
// regenerates by walking that run. Deletion shifts back, so there are no
// tombstones to fill the table.
#if defined(__EMSCRIPTEN__) || !defined(ARDUINO)
constexpr int EDIT_CAP = 65536;
#else
constexpr int EDIT_CAP = 2048;
#endif
constexpr uint8_t EDIT_AIR = 0xFF;
static uint32_t s_editKey[EDIT_CAP];
static uint8_t  s_editVal[EDIT_CAP];
static int s_editN = 0, s_editDrop = 0, s_evictAt = 0;

int editCount() { return s_editN; }
int editCap() { return EDIT_CAP; }
int editsDropped() { return s_editDrop; }

static inline uint32_t editCell(int wx, int wy) {
  return 0x80000000u | ((uint32_t)wx << 17) | ((uint32_t)wy << 5);
}
static inline int editHome(uint32_t cellKey) {
  return (int)(hash32(cellKey) & (uint32_t)(EDIT_CAP - 1));
}

static void editsClear() {
  if (s_editN) memset(s_editKey, 0, sizeof s_editKey);
  s_editN = 0;
  s_editDrop = 0;
  s_evictAt = 0;
}

static void editErase(int k) {
  int i = k;
  for (;;) {
    s_editKey[i] = 0;
    int j = i;
    for (;;) {
      j = (j + 1) & (EDIT_CAP - 1);
      if (!s_editKey[j]) { --s_editN; return; }
      const int h = editHome(s_editKey[j] & ~31u);
      // Moves back unless its home lies cyclically in (i, j].
      const bool stays = (i <= j) ? (h > i && h <= j) : (h > i || h <= j);
      if (stays) continue;
      s_editKey[i] = s_editKey[j];
      s_editVal[i] = s_editVal[j];
      i = j;
      break;
    }
  }
}

// One entry kept somewhere the window is not, so its room goes to an edit the
// player can see. False when every entry is inside the window.
static bool editEvict() {
  for (int n = 0; n < EDIT_CAP; ++n) {
    const int k = (s_evictAt + n) & (EDIT_CAP - 1);
    const uint32_t key = s_editKey[k];
    if (!key) continue;
    int lx, ly;
    if (localOf((int)((key >> 17) & 0xFFF), (int)((key >> 5) & 0xFFF), lx, ly)) continue;
    editErase(k);
    s_evictAt = k;
    ++s_editDrop;
    return true;
  }
  return false;
}

static void editPut(int wx, int wy, int z, uint8_t v) {
  const uint32_t cell = editCell(wx, wy);
  const uint32_t key = cell | (uint32_t)z;
  int k = editHome(cell);
  while (s_editKey[k]) {
    if (s_editKey[k] == key) { s_editVal[k] = v; return; }
    k = (k + 1) & (EDIT_CAP - 1);
  }
  // Kept below seven eighths full, where a probe run stays short.
  if (s_editN >= EDIT_CAP - EDIT_CAP / 8) {
    if (!editEvict()) { ++s_editDrop; return; }
    k = editHome(cell);
    while (s_editKey[k]) k = (k + 1) & (EDIT_CAP - 1);
  }
  s_editKey[k] = key;
  s_editVal[k] = v;
  ++s_editN;
}

static void editReplay(int i, int wx, int wy) {
  if (!s_editN) return;
  const uint32_t cell = editCell(wx, wy);
  bool any = false;
  for (int k = editHome(cell); s_editKey[k]; k = (k + 1) & (EDIT_CAP - 1)) {
    if ((s_editKey[k] & ~31u) != cell) continue;
    const int z = (int)(s_editKey[k] & 31u);
    if (s_editVal[k] == EDIT_AIR) {
      solidClear(i, z, z + 1);
    } else {
      solidFill(i, z, z + 1);
      markSetRange(i, z, z + 1, s_editVal[k]);
    }
    any = true;
  }
  if (any) markNormalise(i);
}

static void snapCol(int i, ColSnap& sn) {
  sn.solid = g_solid[i];
  for (int z = 0; z < MAX_H; ++z)
    sn.mat[z] = ((sn.solid >> z) & 1u) ? matAtIdx(i, z) : (uint8_t)EDIT_AIR;
}

static void noteCol(int i, const ColSnap& sn) {
  const int lx = i % W, ly = i / W;
  const int wx = lx + s_colDX[lx], wy = ly + s_rowDY[ly];
  const uint32_t now = g_solid[i];
  for (int z = 1; z < MAX_H; ++z) {
    const bool was = (sn.solid >> z) & 1u, is = (now >> z) & 1u;
    const uint8_t m = is ? matAtIdx(i, z) : (uint8_t)EDIT_AIR;
    if (was != is || (is && m != sn.mat[z])) editPut(wx, wy, z, m);
  }
}

// ---- the far view's objects ---------------------------------------------------------
//
// Past the window the world is drawn from farGround, one column a cell. So
// that nothing appears out of bare ground as the window reaches it, the
// column carries what stands there: a tree is its trunk with leaves on top
// (raycast.cpp draws leaves over wood), a cactus, snag, boulder or spire its
// own height, a house or a tower a block of its footprint, and anything in
// the edit store (the town, the player's building) its highest block.
#if !defined(ESP_PLATFORM)
static void farObjects(int wx, int wy, int& h, uint8_t& top) {
  const SlotPlan& sp = slotPlan(wx / SLOT, wy / SLOT);
  if (sp.kind != BK_NONE) {
    const int ox = wx % SLOT, oy = wy % SLOT;
    if (sp.kind == BK_TOWER) {
      if (ox >= sp.x0 - 2 && ox <= sp.x0 + 2 && oy >= sp.y0 - 2 && oy <= sp.y0 + 2) {
        h = sp.top; top = B_MASONRY;
      }
    } else if (ox >= sp.x0 && ox < sp.x0 + sp.w && oy >= sp.y0 && oy < sp.y0 + sp.d) {
      const bool rim = ox == sp.x0 || ox == sp.x0 + sp.w - 1 || oy == sp.y0 || oy == sp.y0 + sp.d - 1;
      if (sp.kind == BK_HOUSE) { h = sp.base + 5; top = rim ? (uint8_t)B_PLANK : (uint8_t)B_BRICK; }
      else if (rim) { h = sp.base + 4; top = B_BRICK; }
    }
  } else {
    const NaturePlan& np = naturePlan(wx / NAT, wy / NAT);
    const int dx = wx % NAT - np.ax, dy = wy % NAT - np.ay;
    if (np.kind != NK_NONE && dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) {
      const bool centre = dx == 0 && dy == 0;
      switch (np.kind) {
        case NK_TREE:    if (centre) { h = GROUND + np.a + 1; top = B_LEAVES; } break;
        case NK_CACTUS:  if (centre) { h = np.a; top = B_LEAVES; } break;
        case NK_SNAG:    if (centre) { h = np.a; top = B_WOOD; } break;
        case NK_BOULDER: h += centre ? 3 : ((dx == 0 || dy == 0) ? 2 : 1); top = np.mat; break;
        case NK_SPIRE:   if (centre) { h += np.a; top = np.mat; } break;
        default: break;
      }
    }
  }
  // The edit store: the highest block put on this column, if it stands
  // above what is there.
  if (s_editN) {
    const uint32_t cell = editCell(wx, wy);
    for (int k = editHome(cell); s_editKey[k] != 0; k = (k + 1) & (EDIT_CAP - 1)) {
      if ((s_editKey[k] & ~31u) != cell || s_editVal[k] == EDIT_AIR) continue;
      const int z = (int)(s_editKey[k] & 31u);
      if (z + 1 > h) { h = z + 1; top = s_editVal[k]; }
    }
  }
  if (h > MAX_H) h = MAX_H;
}
#endif

// ---- filling the window ---------------------------------------------------------------

// The cloud kingdom's floating banks: snow slabs well above the tallest tree,
// thicker in the middle of a bank. Climb a pillar to walk on them.
constexpr int CLOUD_BASE = GROUND + 11;
static void cloudCell(int lx, int ly, int wx, int wy, int h) {
  const float n = valueNoiseS(wx, wy, s_pGrove, (uint32_t)g_seed ^ 0xC10Du);
  if (n < 0.58f) return;
  const int lift = (int)(latticef(wx / 8, wy / 8, (uint32_t)g_seed ^ 0xC10Eu) * 4.0f);
  const int base = CLOUD_BASE + lift - (n > 0.68f ? 1 : 0);
  const int top = CLOUD_BASE + lift + 1 + (n > 0.74f ? 1 : 0);
  if (base <= h + HEADROOM) return;
  setSlab(lx, ly, base, top, B_SNOW);
}

// The cloud kingdom, seen from below: a ring of cloud high over the lake,
// round the island. Flying the chicken up to it is the way in (game_ride.inl).
static void kingdomCloudCell(int lx, int ly, int wx, int wy) {
  const Lay l = lay();
  const float dx = (float)(wx - s_S / 2), dy = (float)(wy - s_S / 2);
  const float r = sqrtf(dx * dx + dy * dy);
  if (r < l.lakeR * 0.30f || r > l.lakeR * 0.62f) return;
  if (valueNoiseS(wx, wy, s_pDetail, (uint32_t)g_seed ^ 0xC1D0u) < 0.35f) return;
  setSlab(lx, ly, 26, 28, B_SNOW);
}

static void genCell(int lx, int ly) {
  const int wx = lx + s_colDX[lx], wy = ly + s_rowDY[ly];
  if (s_destroyed) { setTerrain(lx, ly, 1, B_BEDROCK); return; }
  uint8_t top;
  const int h = bigGround(wx, wy, top);
  setTerrain(lx, ly, h, top);
  const SlotPlan& sp = slotPlan(wx / SLOT, wy / SLOT);
  if (sp.kind != BK_NONE) {
    buildCell(sp, wx % SLOT, wy % SLOT, lx, ly, wx, wy, h);
  } else {
    const NaturePlan& np = naturePlan(wx / NAT, wy / NAT);
    if (np.kind != NK_NONE)
      natureCell(np, wx % NAT - np.ax, wy % NAT - np.ay, lx, ly, h);
    const uint8_t kd = bigKingdom(wx, wy);
    if (kd == KD_CLOUD) cloudCell(lx, ly, wx, wy, h);
    else if (kd == KD_LAKE) kingdomCloudCell(lx, ly, wx, wy);
  }
  editReplay(idx(lx, ly), wx, wy);
}

// Frames hang on cells, and a cell leaving the window takes its frame along to
// a parking list in world coordinates; it is hung again when the cell returns.
static Frame s_park[FRAMES_MAX];

static void parkFrames(bool cols, int k0) {
  for (int i = 0; i < s_frameN; ) {
    const Frame& f = s_frames[i];
    const int k = cols ? winCol(f.x) : winRow(f.y);
    if (k < k0 || k >= k0 + 8) { ++i; continue; }
    Frame p = f;
    p.x = (int16_t)worldX(f.x);
    p.y = (int16_t)worldY(f.y);
    s_park[s_parkN++] = p;
    s_frames[i] = s_frames[--s_frameN];
  }
  rebuildFrameBloom();
}

static void unparkFrames() {
  for (int i = 0; i < s_parkN; ) {
    int lx, ly;
    if (!localOf(s_park[i].x, s_park[i].y, lx, ly)) { ++i; continue; }
    Frame f = s_park[i];
    f.x = (int16_t)lx;
    f.y = (int16_t)ly;
    s_frames[s_frameN++] = f;
    s_park[i] = s_park[--s_parkN];
  }
  rebuildFrameBloom();
}

static void resetMiningIn(bool cols, int k0) {
  if (s_mineX < 0) return;
  const int k = cols ? winCol(s_mineX) : winRow(s_mineY);
  if (k >= k0 && k < k0 + 8) { s_mineX = s_mineY = s_mineZ = -1; s_effort = 0; }
}

// Regenerates the eight window columns starting at window index k0 so they
// hold world columns wx .. wx + 7.
static void regenCols(int k0, int wx) {
  parkFrames(true, k0);
  resetMiningIn(true, k0);
  for (int k = 0; k < 8; ++k) {
    const int lx = (s_lx0 + k0 + k) % W;
    s_colDX[lx] = (int16_t)(wrapS(wx + k) - lx);
  }
}
static void regenRows(int k0, int wy) {
  parkFrames(false, k0);
  resetMiningIn(false, k0);
  for (int k = 0; k < 8; ++k) {
    const int ly = (s_ly0 + k0 + k) % H;
    s_rowDY[ly] = (int16_t)(wrapS(wy + k) - ly);
  }
}

bool windowFollow(float px, float py) {
  if (!s_windowed) return false;
  const float dx = deltaX((float)((s_lx0 + W / 2) % W), px);
  const float dy = deltaY((float)((s_ly0 + H / 2) % H), py);
  bool cols = true;
  int k0;
  if (dx >= 8.0f) {          // east: the westmost strip becomes the new east end
    regenCols(0, s_wx0 + W);
    k0 = 0; s_lx0 = (s_lx0 + 8) % W; s_wx0 = wrapS(s_wx0 + 8);
  } else if (dx <= -8.0f) {  // west: the eastmost strip becomes the new west end
    regenCols(W - 8, s_wx0 - 8);
    k0 = W - 8; s_lx0 = (s_lx0 + W - 8) % W; s_wx0 = wrapS(s_wx0 - 8);
  } else if (dy >= 8.0f) {
    regenRows(0, s_wy0 + H);
    cols = false; k0 = 0; s_ly0 = (s_ly0 + 8) % H; s_wy0 = wrapS(s_wy0 + 8);
  } else if (dy <= -8.0f) {
    regenRows(H - 8, s_wy0 - 8);
    cols = false; k0 = H - 8; s_ly0 = (s_ly0 + H - 8) % H; s_wy0 = wrapS(s_wy0 - 8);
  } else {
    return false;
  }
  // The strip's cells, by their local index: which window index they now have
  // does not matter to genCell, only the delta set above.
  const int first = cols ? (k0 == 0 ? (s_lx0 + W - 8) % W : s_lx0)
                         : (k0 == 0 ? (s_ly0 + H - 8) % H : s_ly0);
  for (int k = 0; k < 8; ++k) {
    const int l = (first + k) % W;
    if (cols) for (int ly = 0; ly < H; ++ly) genCell(l, ly);
    else      for (int lx = 0; lx < W; ++lx) genCell(lx, l);
  }
  unparkFrames();
  townSync();
  rebuildLight();
  return true;
}

static void fillWindow(bool report) {
  for (int lx = 0; lx < W; ++lx) s_colDX[lx] = (int16_t)(wrapS(s_wx0 + winCol(lx)) - lx);
  for (int ly = 0; ly < H; ++ly) s_rowDY[ly] = (int16_t)(wrapS(s_wy0 + winRow(ly)) - ly);
  for (int ly = 0; ly < H; ++ly) {
    if (report && (ly & 7) == 7) progress(2 + 88 * (ly + 1) / H);
    for (int lx = 0; lx < W; ++lx) genCell(lx, ly);
  }
}

void recenter(float wx, float wy, float& lx, float& ly) {
  if (!s_windowed) { lx = wrapPX(wx); ly = wrapPY(wy); return; }
  // Every frame parks first: the whole window is about to be new.
  for (int i = 0; i < s_frameN; ++i) {
    Frame p = s_frames[i];
    p.x = (int16_t)worldX(p.x);
    p.y = (int16_t)worldY(p.y);
    s_park[s_parkN++] = p;
  }
  s_frameN = 0;
  s_mineX = s_mineY = s_mineZ = -1;
  s_effort = 0;
  const float fx = floorf(wx), fy = floorf(wy);
  s_lx0 = s_ly0 = 0;
  s_wx0 = wrapS((int)fx - W / 2);
  s_wy0 = wrapS((int)fy - H / 2);
  fillWindow(false);
  unparkFrames();
  townSync();
  rebuildLight();
  lx = (float)(W / 2) + (wx - fx);
  ly = (float)(H / 2) + (wy - fy);
}

// ---- the town in a big world --------------------------------------------------
//
// Where the edit store is roomy (the browser and the host, not the board) a
// big world gets the same town Small has: Neo Tokyo beside the spawn, with the
// noodle stall, the glyph and the shop room under it. It is built once, on the
// first window, by the Small builders, and every block of it is put in the
// edit store, so it comes back with its cells like anything else the player
// built. The yard and the room are remembered in world coordinates (s_home);
// s_vilX, s_vilY and s_room are their local places while the window holds
// them whole, and off (-1, on false) while it does not.
struct TownHome {
  int16_t  vwx = -1, vwy = -1;   // the yard's middle, world cell
  ShopRoom room = {};            // x, y are the world cell of room cell (0,0)
};
static TownHome s_home;

bool canHoldTown() { return EDIT_CAP >= 16384; }

static void townSync() {
  if (!s_windowed) return;
  int lx, ly, qx, qy;
  s_vilX = s_vilY = -1;
  if (s_home.vwx >= 0 && localOf(s_home.vwx, s_home.vwy, lx, ly) &&
      localOf(s_home.vwx - 11, s_home.vwy - 11, qx, qy) &&
      localOf(s_home.vwx + 11, s_home.vwy + 11, qx, qy)) {
    s_vilX = lx; s_vilY = ly;
  }
  s_room = s_home.room;
  const ShopRoom& h = s_home.room;
  if (h.on && localOf(h.x, h.y, lx, ly) &&
      localOf(h.x - h.nx - h.tx, h.y - h.ny - h.ty, qx, qy) &&
      localOf(h.x + 7 * (h.nx + h.tx), h.y + 7 * (h.ny + h.ty), qx, qy)) {
    s_room.x = (int16_t)lx; s_room.y = (int16_t)ly;
  } else {
    s_room.on = false;
  }
}

bool shopHome(int& wx, int& wy) {
  if (!s_windowed) {
    if (!s_room.on) return false;
    wx = s_room.x; wy = s_room.y;
    return true;
  }
  if (!s_home.room.on) return false;
  wx = s_home.room.x; wy = s_home.room.y;
  return true;
}

// Builds the town on the first window, which the spawn is the middle of, and
// files it as edits. A spot is tried on each side of the spawn, nearest
// first, on gentle ground and then on steeper.
static uint8_t s_townParts = 0;   // castle*100 + villages*10 + towers, for the tests
int townParts() { return s_townParts; }

static void bigTown(uint32_t seed) {
  s_townParts = 0;
  if (!canHoldTown()) return;
  static ColSnap* snap = nullptr;
  if (!snap) snap = new ColSnap[W * H];
  for (int i = 0; i < W * H; ++i) snapCol(i, snap[i]);
  uint32_t rng = seed ^ 0xB10CC0DEu;
  static const int8_t kTry[][2] = {
    // South, east and west of the spawn first: the shop room runs south from
    // the town's stall, and north of the spawn it would run under the pad.
    { 0, 19 }, { 19, 0 }, { -19, 0 }, { 17, 17 }, { -17, 17 }, { 0, 27 }, { 27, 0 },
    { -27, 0 }, { 24, 24 }, { -24, 24 }, { 0, -30 }, { 20, -24 }, { -20, -24 },
    { 28, -12 }, { -28, -12 },
  };
  static const int kDrop[] = { 5, 9, 14, 24 };
  for (int drop : kDrop) {
    for (const auto& t : kTry) {
      const int x = W / 2 + t[0], y = H / 2 + t[1];
      if (placeNeoTokyo(x, y, rng, drop)) { s_vilX = x; s_vilY = y; s_town = TOWN_CITY; break; }
    }
    if (s_vilX >= 0) break;
  }
  // Still nowhere: every cell beside the spawn, any ground at all.
  for (int dy = -30; dy <= 30 && s_vilX < 0; dy += 3)
    for (int dx = -30; dx <= 30 && s_vilX < 0; dx += 3) {
      if (dx > -19 && dx < 19 && dy > -19 && dy < 19) continue;
      const int x = W / 2 + dx, y = H / 2 + dy;
      if (placeNeoTokyo(x, y, rng, MAX_H)) { s_vilX = x; s_vilY = y; s_town = TOWN_CITY; }
    }
  if (s_vilX < 0) return;
  s_roomInner = true;
  buildShopRoom(seed);
  s_roomInner = false;
  // The rest of the town, round the city: a castle, up to three villages and
  // three watch towers, on rings out from the city, clear of the landing pad
  // and of the shop room under the ground.
  {
    int nVil = 0, nCas = 0, nTow = 0;
    auto okSpot = [&](int x, int y, int span) {
      if (x - span < 4 || y - span < 4 || x + span > W - 5 || y + span > H - 5) return false;
      const int sx = x - W / 2, sy = y - H / 2;
      const int keep = span + SPAWN_CLEAR + 3;
      if (sx > -keep && sx < keep && sy > -keep && sy < keep) return false;
      if (s_room.on) {
        const int rx = x - s_room.x, ry = y - s_room.y;
        const int rk = span + 14;
        if (rx > -rk && rx < rk && ry > -rk && ry < rk) return false;
      }
      return true;
    };
    for (int pass = 0; pass < 2; ++pass) {
      const int drop = pass ? 12 : 6;
      for (int ring = 16; ring <= 44; ring += 4)
        for (int k = 0; k < 16; ++k) {
          const float a = (float)k * 0.3927f + (float)ring * 0.21f;
          const int x = s_vilX + (int)(cosf(a) * (float)ring);
          const int y = s_vilY + (int)(sinf(a) * (float)ring);
          if (nCas < 1 && okSpot(x, y, 8) && placeCastle(x - 6, y - 6, 13, rng)) { ++nCas; continue; }
          if (nVil < 3 && okSpot(x, y, 11) && placeVillage(x, y, rng, drop)) { ++nVil; continue; }
          if (nTow < 3 && okSpot(x, y, 4) && placeTower(x, y, rng)) ++nTow;
        }
    }
    s_townParts = (uint8_t)(nCas * 100 + nVil * 10 + nTow);
  }
  for (int i = 0; i < W * H; ++i) noteCol(i, snap[i]);
  s_home.vwx = (int16_t)worldX(s_vilX);
  s_home.vwy = (int16_t)worldY(s_vilY);
  s_home.room = s_room;
  if (s_room.on) {
    s_home.room.x = (int16_t)worldX(s_room.x);
    s_home.room.y = (int16_t)worldY(s_room.y);
  }
}

static void slotCachesClear() {
  for (int i = 0; i < SLOT_CACHE; ++i) s_slotCache[i] = SlotPlan{};
  for (int i = 0; i < NAT_CACHE; ++i) s_natCache[i] = NaturePlan{};
}

static void windowReset() {
  s_windowed = false;
  for (int i = 0; i < W; ++i) s_colDX[i] = 0;
  for (int i = 0; i < H; ++i) s_rowDY[i] = 0;
  s_size = WS_SMALL;
  s_S = W;
  s_lx0 = s_ly0 = s_wx0 = s_wy0 = 0;
  s_parkN = 0;
  s_destroyed = false;
  s_home = TownHome{};
  editsClear();
  slotCachesClear();
  farForget();
}

static int scaledPeriod(int p) { return (p * s_S + W / 2) / W; }

static void windowPeriods() {
  s_pTerrain = scaledPeriod(TERRAIN_PERIOD);
  s_pDetail  = scaledPeriod(DETAIL_PERIOD);
  s_pBiome   = scaledPeriod(BIOME_PERIOD);
  s_pGrove   = scaledPeriod(GROVE_PERIOD);
}

static bool generateBig(uint32_t seed) {
  (void)seed;                 // g_seed is already this; the plans read it
  if (s_nextSize == WS_SMALL) return false;
  s_size = s_nextSize;
  s_S = kSizeCells[s_size];
  s_windowed = true;
  windowPeriods();
  farForget();
  // The world's spawn, its middle, lands on the window's middle.
  s_lx0 = s_ly0 = 0;
  s_wx0 = wrapS(spawnWX() - W / 2);
  s_wy0 = wrapS(spawnWY() - H / 2);
  fillWindow(true);
  progress(90);
  bigTown(seed);
  townSync();
  progress(92);
  rebuildLight();
  progress(96);
  return true;
}

static void windowDestroyed() {
  s_destroyed = true;
  farForget();
  editsClear();
  s_parkN = 0;
}

// After a live reload: the plans are caches, rebuilt on demand from the seed.
static void windowAfterLoad() {
  if (s_size >= WS_COUNT) s_size = WS_SMALL;
  s_S = kSizeCells[s_size];
  windowPeriods();
  slotCachesClear();
  farForget();
  if (s_parkN < 0 || s_parkN > FRAMES_MAX) s_parkN = 0;
}
