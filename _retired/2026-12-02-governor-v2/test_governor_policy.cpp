// The frame-time governor's policy (render/governor.h), driven by a fake clock:
// a frame costs a fixed part plus a part per cell of draw distance, so the
// policy has to find the distance that keeps the mean period at or under
// 50 ms (20 fps) and every stretch under 66.7 ms (15 fps).
static void test_governor_policy(void) {
  using render::Governor;
  auto cost = [](float dist, uint32_t base, uint32_t perCell) {
    return (uint32_t)(base + perCell * dist);
  };
  // Two boards that cannot hold 40 cells. 10 ms plus 1.1 ms a cell is fast at
  // the start (28.7 ms at 17) and too slow at 40 (54 ms): the governor climbs
  // while it is under 45 ms and stops there. 40 ms plus 0.7 ms a cell is too
  // slow at the start (51.9 ms): it drops until the mean is held.
  struct Model { uint32_t base, perCell; float lo, hi; };
  for (const Model& m : { Model{ 10000, 1100, 31.5f, 32.5f },
                          Model{ 40000,  700, 13.0f, 15.0f } }) {
    Governor g;
    float lastFog = g.fog;
    double tail = 0; int tailN = 0;
    for (int f = 0; f < 3000; ++f) {
      g.step(cost(g.dist, m.base, m.perCell));
      TEST_ASSERT_TRUE(g.dist >= Governor::FLOOR && g.dist <= Governor::CEIL);
      const float df = g.fog - lastFog;
      TEST_ASSERT_TRUE(df <= 0.2501f && df >= -0.2501f);      // nothing pops
      lastFog = g.fog;
      if (f >= 2000) { tail += cost(g.dist, m.base, m.perCell); ++tailN; }
    }
    printf("GOVERNOR %u us + %u us a cell: settles at %.1f cells, fog %.2f,"
           " mean period %.0f us\n", (unsigned)m.base, (unsigned)m.perCell,
           (double)g.dist, (double)g.fog, tail / tailN);
    TEST_ASSERT_TRUE(tail / tailN <= 50000.0);
    TEST_ASSERT_TRUE(g.dist >= m.lo && g.dist <= m.hi);
    TEST_ASSERT_EQUAL_FLOAT(g.dist, g.fog);
  }
  // A fast board climbs half a cell per 16 fast frames to the ceiling, the fog
  // a quarter cell a frame behind it.
  {
    Governor g;
    int frames = 0;
    while (g.dist < Governor::CEIL && frames < 10000) { g.step(20000); ++frames; }
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.dist);
    TEST_ASSERT_EQUAL_INT((int)((Governor::CEIL - Governor::START) / Governor::RISE)
                          * Governor::FAST_N, frames);
    for (int f = 0; f < 100; ++f) g.step(20000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.dist);
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.fog);
  }
  // A slow board drops a cell per 8 slow frames, never below the floor; the
  // first period is "none yet" and changes nothing.
  {
    Governor g;
    g.step(0);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    for (int f = 0; f < 7; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - 1.0f, g.dist);
    for (int f = 0; f < 7; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - 1.0f, g.dist);  // a fresh window
    for (int f = 0; f < 1000; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::FLOOR, g.dist);
    TEST_ASSERT_EQUAL_FLOAT(Governor::FLOOR, g.fog);
  }
  // In between (45..50 ms) it holds still.
  {
    Governor g;
    for (int f = 0; f < 1000; ++f) g.step(47000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  }
  // Under 15 fps: three frames in a row over 62.5 ms drop two cells at once,
  // without waiting for the window, and the fog closes to a cell past the stop.
  // Two such frames and a normal one do nothing.
  {
    Governor g;
    g.step(70000); g.step(70000); g.step(47000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    g.step(70000); g.step(70000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    g.step(70000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - 2.0f, g.dist);
    TEST_ASSERT_TRUE(g.fog <= g.dist + 1.0f);
  }
}
