// =============================================================================
//  world_shoproom.inl — the secret shop, a room under the world
//
//  Included by world.cpp, inside namespace world, after the storage helpers it
//  edits (solidFill, solidClear, markSetRange). Version 4, WORKLIST 20.
//
//  The room is a 7x7 cell chamber cut below the ground, walled, ceiled and
//  ringed in B_GLOW. It is laid out in its own frame: row r runs along n, the
//  direction from the glyph wall into the room, and column c along t, across
//  it. Cell (0,0) is D, the floor cell in front of the glyph; everything else
//  is D + r*n + c*t, wrapped.
//
//  With s the ground height at D and F = s - 6 the room floor:
//
//    z      ring (r or c = -1, 7)   interior            stair column (c = 0)
//    s-1    soil                    soil                soil (D: dig it)
//    s-2    glow                    soil                D soil; r1..3 air
//    s-3    glow                    glow ceiling        D glow; r1 feet here
//    F..s-4 glow                    air                 r2 feet s-4, r3 s-5
//    F-1    glow                    masonry floor       masonry
//
//  D stays a solid pillar up to s-3, so digging its two soil blocks makes a
//  shaft two deep with the stair's first step beside it; rows 1 to 3 of
//  column 0 step down one block each to the floor at row 4. STEP_UP is one, so
//  the same stair climbs back out.
//
//  The glyph is a picture frame (seq GLYPH_SEQ) on the inner face of the wall
//  cell, one block above the floor, so a player standing at D faces it.
// =============================================================================

namespace {

ShopRoom s_room = {};

// The wall cell and its inward direction, as the village asked for it. The
// room is cut later, in generate(), once nothing else will be built over it.
struct GlyphAsk { bool on; int16_t x, y; int8_t nx, ny; };
GlyphAsk s_glyphAsk = {};

inline int glyphSide(int nx, int ny) {
  return nx < 0 ? 0 : nx > 0 ? 1 : ny < 0 ? 2 : 3;
}

}  // namespace

const ShopRoom& shopRoom() { return s_room; }

static void roomCellOf(const ShopRoom& r, int row, int col, int& x, int& y) {
  x = wrapX(r.x + row * r.nx + col * r.tx);
  y = wrapY(r.y + row * r.ny + col * r.ty);
}

bool shopCell(int row, int col, int& x, int& y) {
  if (!s_room.on) return false;
  roomCellOf(s_room, row, col, x, y);
  return true;
}

bool shopLocal(int x, int y, int& row, int& col) {
  if (!s_room.on) return false;
  const int dx = deltaXi(s_room.x, x), dy = deltaYi(s_room.y, y);
  row = dx * s_room.nx + dy * s_room.ny;
  col = dx * s_room.tx + dy * s_room.ty;
  return true;
}

bool inShopRoom(int x, int y) {
  int r, c;
  if (!shopLocal(x, y, r, c)) return false;
  return r >= 0 && r < SHOP_ROOM_N && c >= 0 && c < SHOP_ROOM_N;
}

int shopStandAt(int x, int y) {
  int r, c;
  if (!shopLocal(x, y, r, c)) return -1;
  for (int i = 0; i < SHOP_STANDS; ++i)
    if (kShopStand[i][0] == r && kShopStand[i][1] == c) return i;
  return -1;
}

void shopGlyph(int wx, int wy, int nx, int ny) {
  s_glyphAsk = GlyphAsk{ true, (int16_t)wrapX(wx), (int16_t)wrapY(wy),
                         (int8_t)nx, (int8_t)ny };
}

// Every cell of the room and its ring has ground enough over the ceiling, is
// off the landing pad generate() wipes last, and is clear of the village yard
// the run starts in.
static void setCol(int x, int y, int h, uint8_t top);   // world.cpp, below

// Set while a big world's first window is being built (world_window.inl): the
// room must then lie well inside the grid, clear of the window's seam, where
// its cells are one unbroken patch of the world.
static bool s_roomInner = false;

static bool roomFits(const ShopRoom& r, int padClear) {
  const int s = (int)r.topZ;
  if (s < 8 || s > MAX_H - 1) return false;
  for (int row = -1; row <= SHOP_ROOM_N; ++row)
    for (int col = -1; col <= SHOP_ROOM_N; ++col) {
      int x, y;
      roomCellOf(r, row, col, x, y);
      if (s_roomInner && (x < 10 || x >= W - 10 || y < 10 || y >= H - 10)) return false;
      if (isBedrock(x, y)) return false;
      if (ghAt(idx(x, y)) < s - 1) return false;
      const int px = deltaXi(W / 2, x), py = deltaYi(H / 2, y);
      if (px >= -padClear && px <= padClear && py >= -padClear && py <= padClear) return false;
      if (s_vilX >= 0 && row >= 0 && row < SHOP_ROOM_N && col >= 0 && col < SHOP_ROOM_N) {
        const int vx = deltaXi(s_vilX, x), vy = deltaYi(s_vilY, y);
        if (vx >= -4 && vx <= 4 && vy >= -4 && vy <= 4) return false;
      }
    }
  return true;
}

static void cutRoom(const ShopRoom& r) {
  const int s = (int)r.topZ, F = (int)r.floorZ;
  for (int row = -1; row <= SHOP_ROOM_N; ++row)
    for (int col = -1; col <= SHOP_ROOM_N; ++col) {
      int x, y;
      roomCellOf(r, row, col, x, y);
      const int i = idx(x, y);
      const bool ring = row < 0 || col < 0 || row >= SHOP_ROOM_N || col >= SHOP_ROOM_N;
      if (ring) {
        // Glow up to the ceiling's height only: a ring cell whose ground stands
        // one short of the room's top keeps its own top block, so no lilac
        // shows on the surface.
        solidFill(i, F - 1, s - 1);
        markSetRange(i, F - 1, s - 2, B_GLOW);
        markNormalise(i);
        continue;
      }
      // The floor, the ceiling, and the air between.
      solidFill(i, F - 1, F);
      markSetRange(i, F - 1, F, B_MASONRY);
      solidFill(i, s - 3, s - 2);
      markSetRange(i, s - 3, s - 2, B_GLOW);
      solidClear(i, F, s - 3);

      if (col == 0 && row < 4) {
        // The stair: D a pillar to the ceiling, then one step down a row.
        const int feet = (row == 0) ? s - 3 : s - 2 - row;
        solidFill(i, F, feet);
        markSetRange(i, F, feet, B_MASONRY);
        if (row > 0) solidClear(i, feet, s - 1);
      }
      for (int k = 0; k < SHOP_STANDS; ++k)
        if (kShopStand[k][0] == row && kShopStand[k][1] == col) {
          solidFill(i, F, F + 1);
          markSetRange(i, F, F + 1, B_PLANK);
        }
      markNormalise(i);
    }
}

// A room with no glyph, for a world whose village could not carry one: the
// portal is then the only way in. Scanned from a seeded start so a seed always
// puts it in the same place.
static bool placeLoneRoom(uint32_t seed) {
  constexpr int PAD = SPAWN_CLEAR + 2;
  const int start = (int)((seed * 2654435761u) >> 8) % (W * H);
  for (int k = 0; k < W * H; k += 7) {
    const int j = (start + k) % (W * H);
    ShopRoom r = {};
    r.on = true;
    r.x = (int16_t)(j % W);
    r.y = (int16_t)(j / W);
    r.nx = 1; r.ny = 0; r.tx = 0; r.ty = 1;
    const int s = ghAt(idx(r.x, r.y));
    r.topZ = (uint8_t)s;
    r.floorZ = (uint8_t)(s - 6);
    if (s_vilX >= 0) {
      const int vx = deltaXi(s_vilX, r.x), vy = deltaYi(s_vilY, r.y);
      if (vx >= -22 && vx <= 22 && vy >= -22 && vy <= 22) continue;
    }
    if (!roomFits(r, PAD)) continue;
    cutRoom(r);
    s_room = r;
    return true;
  }
  return false;
}

// The village's request first; failing that, a room on its own.
static void buildShopRoom(uint32_t seed) {
  s_room = ShopRoom{};
  constexpr int PAD = SPAWN_CLEAR + 2;
  if (s_glyphAsk.on) {
    const GlyphAsk a = s_glyphAsk;
    ShopRoom r = {};
    r.on = true;
    r.x = (int16_t)wrapX(a.x + a.nx);
    r.y = (int16_t)wrapY(a.y + a.ny);
    r.nx = a.nx; r.ny = a.ny;
    // Across: along the wall, whichever way keeps more of the room under the
    // house -- the way the wall itself runs on from the glyph.
    const int ax = a.ny != 0 ? 1 : 0, ay = a.nx != 0 ? 1 : 0;
    const int s = ghAt(idx(r.x, r.y));
    r.topZ = (uint8_t)s;
    r.floorZ = (uint8_t)(s - 6);
    const int wallTop = ghAt(idx(a.x, a.y));
    int run = 0;
    for (int k = 1; k < 8; ++k)
      if (ghAt(idx(a.x + ax * k, a.y + ay * k)) >= wallTop - 2) ++run; else break;
    int back = 0;
    for (int k = 1; k < 8; ++k)
      if (ghAt(idx(a.x - ax * k, a.y - ay * k)) >= wallTop - 2) ++back; else break;
    const int sign = run >= back ? 1 : -1;
    r.tx = (int8_t)(ax * sign); r.ty = (int8_t)(ay * sign);
    bool ok = roomFits(r, PAD);
    if (!ok) {                       // the other way along the wall
      r.tx = (int8_t)-r.tx; r.ty = (int8_t)-r.ty;
      ok = roomFits(r, PAD);
    }
    if (!ok && s_roomInner) {
      // A big world's town stands on cut ground with the wild all round it:
      // where the land falls away under the room's place, it is filled to the
      // street's level, and the room tried again both ways.
      for (int pass = 0; pass < 2 && !ok; ++pass) {
        for (int row = -1; row <= SHOP_ROOM_N; ++row)
          for (int col = -1; col <= SHOP_ROOM_N; ++col) {
            int x, y;
            roomCellOf(r, row, col, x, y);
            const int i = idx(x, y);
            if (isBedrock(x, y) || ghAt(i) >= s - 1) continue;
            setCol(x, y, s, gtopAt(i));
          }
        ok = roomFits(r, PAD);
        if (!ok) { r.tx = (int8_t)-r.tx; r.ty = (int8_t)-r.ty; }
      }
    }
    if (ok) {
      cutRoom(r);
      s_room = r;
      // On the face that looks at D, one block up: eye level from the floor.
      addFrame(a.x, a.y, s + 1, glyphSide(a.nx, a.ny), GLYPH_SEQ);
      return;
    }
  }
  placeLoneRoom(seed);
}

// Picks the glyph's wall cell on a house the village just built: the wall that
// faces the yard, a cell of it that is whole (not the door, not the window, not
// a corner post), and the room running from it away from the yard.
static void shopHouseGlyph(int x0, int y0, int w, int d, int cx, int cy) {
  const int base = ghAt(idx(x0 + 1, y0 + 1));
  const int hx = deltaXi(cx, x0 + w / 2), hy = deltaYi(cy, y0 + d / 2);
  int wx0, wy0, ax, ay, nx, ny, len;
  if ((hy < 0 ? -hy : hy) >= (hx < 0 ? -hx : hx)) {
    // North or south of the yard: the wall facing it runs along x.
    wy0 = hy < 0 ? y0 + d - 1 : y0;
    wx0 = x0; ax = 1; ay = 0; nx = 0; ny = hy < 0 ? -1 : 1; len = w;
  } else {
    wx0 = hx < 0 ? x0 + w - 1 : x0;
    wy0 = y0; ax = 0; ay = 1; nx = hx < 0 ? -1 : 1; ny = 0; len = d;
  }
  for (int k = 1; k < len - 1; ++k) {
    const int x = wx0 + ax * k, y = wy0 + ay * k;
    if (!solidAt(x, y, base) || !solidAt(x, y, base + 3)) continue;   // door, window
    shopGlyph(x, y, nx, ny);
    return;
  }
}
