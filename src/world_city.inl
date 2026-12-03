// Neo Tokyo and the plain village as callable builders. #included by world.cpp
// just before placeStructures, so it shares that file's static helpers
// (setCol, setSlab, markSetRange, clearArea, levelArea, placeVillage).
//
// The city (2026-12-03, v4 job B). The world stays blocks: three dark glass
// towers round an open yard, banded with lit neon and carrying block signs on
// the faces that look into the yard, a noodle stall on the yard's south side
// and a station with a raised line in the south-east corner. The line has a
// gap marked by two lit posts: the mission list asks the player to bridge it.
//
// Everything is an offset from the yard centre and fits the village's old
// 21x21 footprint, so every caller of villageAt (the start, the villagers,
// the compass home) works unchanged.
//
// Two lightnesses of neon, never hue alone: B_NEON is a light lime tube
// (luminance ~220), B_SIGN a dark magenta panel (~107).

TownKind townKind() { return s_town; }

namespace {

constexpr int CITY_SPAN = 10;

// The three towers, as offsets from the yard centre, and how each one's stair
// ring is mirrored so the stair climbs the two faces that look AWAY from the
// yard. The yard-facing faces keep the signs.
struct CityTower { int8_t dx, dy, sx, sy; };
constexpr CityTower kCityTower[3] = {
  { -7, -7, -1,  1 },
  {  7, -7,  1,  1 },
  { -7,  7, -1, -1 },
};

// The stair round a 5x5 tower, one cell out, as in placeTower.
constexpr int8_t kCityRing[24][2] = {
  {-3,-3},{-2,-3},{-1,-3},{0,-3},{1,-3},{2,-3},{3,-3},
  {3,-2},{3,-1},{3,0},{3,1},{3,2},{3,3},
  {2,3},{1,3},{0,3},{-1,3},{-2,3},{-3,3},
  {-3,2},{-3,1},{-3,0},{-3,-1},{-3,-2}
};

// Block signs: five cells across a tower face, four courses tall, '#' a lit
// sign panel. Abstract glyphs, no lettering.
const char* const kCityGlyph[3][4] = {
  { "#####", "#...#", "#.#.#", "#####" },
  { "..#..", "#####", "..#..", "#.#.#" },
  { "####.", "#..#.", "#####", "...##" },
};

// One course of one column set to mat, the rest of the column as it was.
void setCourse(int x, int y, int z, uint8_t mat) {
  if (isBedrock(x, y) || z < 1 || z >= MAX_H) return;
  const int i = idx(x, y);
  if (!((g_solid[i] >> z) & 1u)) return;
  markSetRange(i, z, z + 1, mat);
}

void cityTower(int cx, int cy, const CityTower& t, int base, int top, int which) {
  const int tx = cx + t.dx, ty = cy + t.dy;
  for (int y = ty - 2; y <= ty + 2; ++y)
    for (int x = tx - 2; x <= tx + 2; ++x) setCol(x, y, top, B_GLASS);

  // Lit bands round the edge: one low, one under the roof course. The roof
  // course itself stays glass, so the roof is a structure top like any other.
  for (int y = ty - 2; y <= ty + 2; ++y)
    for (int x = tx - 2; x <= tx + 2; ++x) {
      const bool edge = (x == tx - 2 || x == tx + 2 || y == ty - 2 || y == ty + 2);
      if (!edge) continue;
      setCourse(x, y, base + 2, B_NEON);
      setCourse(x, y, top - 2, B_NEON);
    }

  // The signs, on the two faces that look into the yard: the face toward the
  // yard on x, then the one on y. Rows run from top - 3 downward.
  const int fx = (t.dx < 0) ? tx + 2 : tx - 2;
  const int fy = (t.dy < 0) ? ty + 2 : ty - 2;
  const char* const* g = kCityGlyph[which % 3];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 5; ++c) {
      if (g[r][c] != '#') continue;
      const int z = top - 3 - r;
      setCourse(fx, ty - 2 + c, z, B_SIGN);
      setCourse(tx - 2 + c, fy, z, B_SIGN);
    }

  // The stair: ring cell i is base + 1 + i high and stops below the roof, so
  // its last step is one under the roof course and the roof is a step up.
  for (int i = 0; i < 24; ++i) {
    const int h = base + 1 + i;
    if (h >= top) break;
    setCol(tx + kCityRing[i][0] * t.sx, ty + kCityRing[i][1] * t.sy, h, B_MASONRY);
  }
}

void cityStation(int cx, int cy, int base) {
  // The platform, one step up from the street.
  for (int dy = 4; dy <= 6; ++dy)
    for (int dx = 4; dx <= 9; ++dx) setCol(cx + dx, cy + dy, base + 1, B_MASONRY);
  // Four pillars and a glass canopy, its street edge a lit strip.
  for (int dy = 4; dy <= 6; dy += 2)
    for (int dx = 4; dx <= 9; dx += 5) setCol(cx + dx, cy + dy, base + 4, B_MASONRY);
  for (int dy = 4; dy <= 6; ++dy)
    for (int dx = 4; dx <= 9; ++dx) {
      const bool pillar = (dy != 5) && (dx == 4 || dx == 9);
      if (pillar) continue;
      setSlab(cx + dx, cy + dy, base + 4, base + 5, dy == 4 ? B_NEON : B_GLASS);
    }
  // The raised line along the south edge, on piers, with a gap in the middle
  // (dx 5..7) for the player to bridge. Two lit posts mark the gap.
  for (int dy = 8; dy <= 9; ++dy)
    for (int dx = 1; dx <= 10; ++dx) {
      if (dx >= 5 && dx <= 7) continue;
      const bool pier = (dx == 1 || dx == 4 || dx == 8 || dx == 10);
      if (pier) setCol(cx + dx, cy + dy, base + 4, B_MASONRY);
      else      setSlab(cx + dx, cy + dy, base + 3, base + 4, dy == 9 ? B_GLASS : B_MASONRY);
    }
  setCol(cx + 4, cy + 10, base + 3, B_NEON);
  setCol(cx + 8, cy + 10, base + 3, B_NEON);
}

void cityNoodleStall(int cx, int cy, int base) {
  // A plank counter on the far side, four posts, a glass canopy with a lit
  // sign along its front. Under the middle of the stall floor, two blocks
  // down, a lit glyph is buried: a mission sends the player to dig for it.
  for (int dx = -2; dx <= 2; ++dx) setCol(cx + dx, cy + 7, base + 1, B_PLANK);
  for (int dy = 5; dy <= 7; dy += 2)
    for (int dx = -2; dx <= 2; dx += 4) setCol(cx + dx, cy + dy, base + 3, B_PLANK);
  for (int dy = 5; dy <= 7; ++dy)
    for (int dx = -2; dx <= 2; ++dx) {
      if ((dy == 5 || dy == 7) && (dx == -2 || dx == 2)) continue;
      setSlab(cx + dx, cy + dy, base + 3, base + 4, dy == 5 ? B_SIGN : B_GLASS);
    }
  setCourse(cx, cy + 6, base - 2, B_SIGN);
}

}  // namespace

static bool placeNeoTokyo(int cx, int cy, uint32_t& rng, int drop) {
  if (!clearArea(cx - CITY_SPAN, cy - CITY_SPAN, 2 * CITY_SPAN + 1, 2 * CITY_SPAN + 1, drop))
    return false;
  const int base = levelArea(cx - CITY_SPAN, cy - CITY_SPAN, 2 * CITY_SPAN + 1, 2 * CITY_SPAN + 1);
  // Three under the street for the buried glyph, and the tallest tower's roof
  // plus headroom under the sky.
  if (base < 4 || base + 12 + HEADROOM > MAX_H) return false;

  // Streets first: the yard and the two cross streets are paved, the corners
  // between them stay whatever grows here, a little green between towers.
  for (int dy = -CITY_SPAN; dy <= CITY_SPAN; ++dy)
    for (int dx = -CITY_SPAN; dx <= CITY_SPAN; ++dx) {
      const bool street = (dx >= -3 && dx <= 3) || (dy >= -3 && dy <= 3);
      // One course of cut stone over the ground, not a masonry column: the
      // stall's glyph is dug for through it.
      if (street) setCourse(cx + dx, cy + dy, base - 1, B_MASONRY);
    }

  for (int t = 0; t < 3; ++t) {
    rng = rng * 1664525u + 1013904223u;
    const int top = base + 9 + (int)((rng >> 16) % 4u);
    cityTower(cx, cy, kCityTower[t], base, top, t);
  }
  cityStation(cx, cy, base);
  cityNoodleStall(cx, cy, base);
  // The secret shop's glyph (WORKLIST 20) on the stall's south-east post,
  // facing away from the yard: the room runs south under the street. The
  // first city built keeps the ask; a later one does not move it.
  if (!s_glyphAsk.on) shopGlyph(cx + 2, cy + 7, 0, 1);
  return true;
}

bool buildVillage(int cx, int cy, uint32_t seed, int drop, bool asTown) {
  uint32_t rng = seed ^ 0x5111A6E5u;
  cx = wrapX(cx);
  cy = wrapY(cy);
  if (!placeVillage(cx, cy, rng, drop)) return false;
  if (asTown) { s_vilX = cx; s_vilY = cy; s_town = TOWN_VILLAGE; }
  return true;
}

bool buildNeoTokyo(int cx, int cy, uint32_t seed, int drop, bool asTown) {
  uint32_t rng = seed ^ 0x70C1u;
  cx = wrapX(cx);
  cy = wrapY(cy);
  if (!placeNeoTokyo(cx, cy, rng, drop)) return false;
  if (asTown) { s_vilX = cx; s_vilY = cy; s_town = TOWN_CITY; }
  return true;
}

bool townPlace(uint8_t place, int& x, int& y, int& z) {
  if (s_vilX < 0) return false;
  const int vx = s_vilX, vy = s_vilY;
  x = vx; y = vy; z = ghAt(idx(vx, vy));
  const bool city = (s_town == TOWN_CITY);
  switch (place) {
    case PL_YARD:
      return true;
    case PL_GLYPH: {
      if (!city) return true;
      x = vx; y = wrapY(vy + 6);
      const int i = idx(x, y);
      // The glyph's course if it is still there; once mined, the floor of
      // the hole the player dug.
      z = ghAt(i);
      for (int k = 1; k < MAX_H; ++k)
        if (((g_solid[i] >> k) & 1u) && matAtIdx(i, k) == B_SIGN) { z = k; break; }
      return true;
    }
    case PL_STATION:
      if (!city) return true;
      x = wrapX(vx + 6); y = wrapY(vy + 8);   // the gap in the raised line
      z = ghAt(idx(x, y));
      return true;
    case PL_TOWER_ROOF:
      if (!city) return true;
      x = wrapX(vx + kCityTower[1].dx); y = wrapY(vy + kCityTower[1].dy);
      z = ghAt(idx(x, y));
      return true;
    case PL_FAR_TOWER: {
      // The tall cut stone farthest from the town: a keep or a castle tower.
      int best = -1;
      for (int yy = 0; yy < H; ++yy)
        for (int xx = 0; xx < W; ++xx) {
          const int i = idx(xx, yy);
          if (ghAt(i) < GROUND + 8 || gtopAt(i) != B_MASONRY) continue;
          const int dx = deltaXi(vx, xx), dy = deltaYi(vy, yy);
          if (dx >= -CITY_SPAN - 2 && dx <= CITY_SPAN + 2 &&
              dy >= -CITY_SPAN - 2 && dy <= CITY_SPAN + 2) continue;
          const int d = dx * dx + dy * dy;
          if (d > best) { best = d; x = xx; y = yy; z = ghAt(i); }
        }
      if (best < 0) { x = wrapX(vx + W / 2); y = wrapY(vy + H / 2); z = ghAt(idx(x, y)); }
      return true;
    }
    default:
      return false;
  }
}
