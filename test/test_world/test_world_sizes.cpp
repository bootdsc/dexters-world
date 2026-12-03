// World sizes (WORKLIST 16): Medium, Large and Globe are generated on demand
// as pure functions of (seed, x, y) into the 96x96 window, which follows the
// player by 8-cell strips. Small stays the stored 96x96 world.
#include <unity.h>

#include "world.h"

#include <stdlib.h>

using namespace world;

// Every test here leaves the next world Small, so the rest of the suite
// generates exactly what it always has.
static void backToSmall() {
  setNextSize(WS_SMALL);
  generate(7);
}

static void test_small_is_the_default_and_is_not_windowed(void) {
  TEST_ASSERT_EQUAL_INT(WS_SMALL, nextSize());
  TEST_ASSERT_EQUAL_INT(96, sizeCells(WS_SMALL));
  TEST_ASSERT_EQUAL_INT(256, sizeCells(WS_MEDIUM));
  TEST_ASSERT_EQUAL_INT(640, sizeCells(WS_LARGE));
  TEST_ASSERT_EQUAL_INT(2240, sizeCells(WS_GLOBE));
  generate(9001);
  TEST_ASSERT_FALSE(windowed());
  TEST_ASSERT_EQUAL_INT(W, worldCells());
  for (int x = 0; x < W; ++x) TEST_ASSERT_EQUAL_INT(x, worldX(x));
}

// One world column's whole stack, from the window as it stands.
static void readColumn(int lx, int ly, uint8_t* out) {
  for (int z = 0; z <= MAX_H; ++z) out[z] = blockAt(lx, ly, z);
}

// For each big size: the same world cell reads the same from two different
// window positions, on both sides of the wrap, and the terrain does not jump
// at the seam any more than it does anywhere else.
static void test_every_size_generates_and_wraps_seamlessly(void) {
  for (int ws = WS_MEDIUM; ws < WS_COUNT; ++ws) {
    setNextSize((WorldSize)ws);
    generate(31337);
    TEST_ASSERT_TRUE(windowed());
    const int S = worldCells();
    TEST_ASSERT_EQUAL_INT(sizeCells((WorldSize)ws), S);

    // Window A sits on the corner where both seams cross.
    float lx, ly;
    recenter(0.5f, 0.5f, lx, ly);
    static uint8_t a[W][MAX_H + 1];
    // Row world 5, every column of the window: 48 before the seam, 48 after.
    // Recentred, the ring starts at local 0, so local x is world S - 48 + x.
    int lx0, ly5;
    TEST_ASSERT_TRUE(localOf(0, 5, lx0, ly5));
    TEST_ASSERT_EQUAL_INT(W / 2, lx0);
    for (int x = 0; x < W; ++x) {
      TEST_ASSERT_EQUAL_INT((S - W / 2 + x) % S, worldX(x));
      readColumn(x, ly5, a[x]);
    }

    // The seam is no rougher than the ground beside it, along x and along y.
    long seam = 0, inner = 0;
    int nSeam = 0, nInner = 0;
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const int nx = (x + 1) % W;
        if (worldX(nx) != (worldX(x) + 1) % S) continue;   // the window's own ring edge
        const int d = abs((int)height(x, y) - (int)height(nx, y));
        if (worldX(x) == S - 1) { seam += d; ++nSeam; } else { inner += d; ++nInner; }
      }
    TEST_ASSERT_TRUE(nSeam == H && nInner > 0);
    TEST_ASSERT_TRUE(seam * nInner <= 3 * inner * nSeam + 2 * nInner * nSeam);
    seam = inner = 0; nSeam = nInner = 0;
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
        const int ny = (y + 1) % H;
        if (worldY(ny) != (worldY(y) + 1) % S) continue;
        const int d = abs((int)height(x, y) - (int)height(x, ny));
        if (worldY(y) == S - 1) { seam += d; ++nSeam; } else { inner += d; ++nInner; }
      }
    TEST_ASSERT_TRUE(nSeam == W && nInner > 0);
    TEST_ASSERT_TRUE(seam * nInner <= 3 * inner * nSeam + 2 * nInner * nSeam);

    // Window B, 20 cells short of the seam: it overlaps A on both sides of it.
    recenter((float)(S - 20) + 0.5f, 0.5f, lx, ly);
    int checked = 0, across = 0;
    for (int k = 0; k < W; ++k) {
      const int wx = (S - W / 2 + k) % S;      // window A's column k
      int bx, by;
      if (!localOf(wx, 5, bx, by)) continue;
      uint8_t b[MAX_H + 1];
      readColumn(bx, by, b);
      for (int z = 0; z <= MAX_H; ++z) TEST_ASSERT_EQUAL_UINT8(a[k][z], b[z]);
      ++checked;
      if (wx < 20) ++across;
    }
    TEST_ASSERT_TRUE(checked >= 60);
    TEST_ASSERT_TRUE(across >= 10);    // cells past the seam were compared too
  }
  backToSmall();
}

// Steps the player one cell at a time in local space and lets the window
// follow, strip by strip, as the game does every tick.
static void walk(float& px, float py, int cells, int dir) {
  for (int i = 0; i < cells; ++i) {
    px = wrapPX(px + (float)dir);
    while (windowFollow(px, py)) {}
  }
}

static void test_edits_survive_the_window_moving_away_and_back(void) {
  setNextSize(WS_MEDIUM);
  generate(4242);
  float px, py;
  recenter(100.5f, 100.5f, px, py);
  int tx, ty;
  TEST_ASSERT_TRUE(localOf(103, 100, tx, ty));
  const uint8_t before = height(tx, ty);
  TEST_ASSERT_TRUE(place(tx, ty, B_PLANK));
  TEST_ASSERT_TRUE(place(tx, ty, B_PLANK));
  const uint8_t built = height(tx, ty);
  TEST_ASSERT_EQUAL_UINT8(before + 2, built);
  // And one column dug down by one.
  int mx, my;
  TEST_ASSERT_TRUE(localOf(97, 100, mx, my));
  const uint8_t mBefore = height(mx, my);
  uint8_t dm = 0, db = 0;
  bool done = false;
  for (int i = 0; i < 4000 && !done; ++i) done = mineTop(mx, my, 255, dm, db);
  TEST_ASSERT_TRUE(done);
  const uint8_t mined = height(mx, my);
  TEST_ASSERT_TRUE(mined < mBefore);
  TEST_ASSERT_TRUE(editCount() > 0);

  // 200 cells east: the edited columns leave the window and are regenerated
  // over by other world cells.
  walk(px, py, 200, +1);
  TEST_ASSERT_EQUAL_INT((100 + 200) % 256, (int)worldPX(px));
  TEST_ASSERT_FALSE(localOf(103, 100, tx, ty));
  TEST_ASSERT_FALSE(localOf(97, 100, mx, my));
  // ... and back.
  walk(px, py, 200, -1);
  TEST_ASSERT_TRUE(localOf(103, 100, tx, ty));
  TEST_ASSERT_TRUE(localOf(97, 100, mx, my));
  TEST_ASSERT_EQUAL_UINT8(built, height(tx, ty));
  TEST_ASSERT_EQUAL_UINT8(B_PLANK, blockAt(tx, ty, built - 1));
  TEST_ASSERT_EQUAL_UINT8(mined, height(mx, my));

  // A jump across the world and back (teleport) keeps them too.
  recenter(230.5f, 30.5f, px, py);
  TEST_ASSERT_FALSE(localOf(103, 100, tx, ty));
  recenter(100.5f, 100.5f, px, py);
  TEST_ASSERT_TRUE(localOf(103, 100, tx, ty));
  TEST_ASSERT_EQUAL_UINT8(built, height(tx, ty));
  TEST_ASSERT_TRUE(localOf(97, 100, mx, my));
  TEST_ASSERT_EQUAL_UINT8(mined, height(mx, my));
  TEST_ASSERT_EQUAL_INT(0, editsDropped());

  // A new world forgets them.
  generate(4242);
  recenter(100.5f, 100.5f, px, py);
  TEST_ASSERT_TRUE(localOf(103, 100, tx, ty));
  TEST_ASSERT_EQUAL_UINT8(before, height(tx, ty));
  backToSmall();
}

// The window moving strip by strip and a fresh window at the same place read
// the same world.
static void test_a_followed_window_matches_a_fresh_one(void) {
  setNextSize(WS_LARGE);
  generate(99);
  float px, py;
  recenter(600.5f, 320.5f, px, py);
  walk(px, py, 90, +1);           // across the wrap at 640
  const int wcx = (int)worldPX(px), wcy = (int)worldPY(py);
  TEST_ASSERT_EQUAL_INT((600 + 90) % 640, wcx);
  static uint8_t h1[W * H];
  static int16_t wxs[W], wys[H];
  for (int x = 0; x < W; ++x) wxs[x] = (int16_t)worldX(x);
  for (int y = 0; y < H; ++y) wys[y] = (int16_t)worldY(y);
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) h1[y * W + x] = height(x, y);
  recenter((float)wcx + 0.5f, (float)wcy + 0.5f, px, py);
  int same = 0;
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      int bx, by;
      if (!localOf(wxs[x], wys[y], bx, by)) continue;
      TEST_ASSERT_EQUAL_UINT8(h1[y * W + x], height(bx, by));
      ++same;
    }
  TEST_ASSERT_TRUE(same > W * H / 2);
  backToSmall();
}

void runWorldSizeTests() {
  RUN_TEST(test_small_is_the_default_and_is_not_windowed);
  RUN_TEST(test_every_size_generates_and_wraps_seamlessly);
  RUN_TEST(test_edits_survive_the_window_moving_away_and_back);
  RUN_TEST(test_a_followed_window_matches_a_fresh_one);
}
