// =============================================================================
//  hud_juice.inl — the v4 toys on the HUD: the minimap, the juice timers and
//  the hat worn
//
//  Included by hud.cpp after drawSlot (it uses that file's helpers).
// =============================================================================

// ---- the minimap ---------------------------------------------------------------
//
// 32 by 32 cells round the player, 2 px a cell, north (-y) up, in the right
// corner under the compass. Each cell is its top block's color, lighter the
// higher it stands against the player's feet, so the shape of the land reads
// without its colors. The player is a white square with a dark rim and a dot
// ahead of it; the map compass's mark is a white X.

constexpr int MAP_CELLS = 32, MAP_PX = 2;
constexpr int MAP_X = 408, MAP_Y = 76, MAP_W = MAP_CELLS * MAP_PX;

static void drawMinimap(const game::State& s) {
  if (!minimap()) return;
  rdim(MAP_X - 4, MAP_Y - 4, MAP_W + 8, MAP_W + 8, 96);
  const int px = (int)floorf(s.cam.px), py = (int)floorf(s.cam.py);
  const int feet = (int)s.feetZ;
  for (int r = 0; r < MAP_CELLS; ++r) {
    const int y = MAP_Y + r * MAP_PX;
    if (!render::inField(y) && !render::inField(y + 1)) continue;
    const int wy = world::wrapY(py + r - MAP_CELLS / 2);
    for (int c = 0; c < MAP_CELLS; ++c) {
      const int wx = world::wrapX(px + c - MAP_CELLS / 2);
      const int h = (int)world::height(wx, wy);
      uint16_t col;
      if (h == 0) {
        col = C_SHADOW;
      } else {
        const world::BlockInfo& b = world::info(world::topMat(wx, wy));
        int mul = 220 + (h - feet) * 14;
        mul = mul < 110 ? 110 : (mul > 330 ? 330 : mul);
        auto sc = [mul](int v) { v = v * mul / 256; return (uint8_t)(v > 255 ? 255 : v); };
        col = pack(sc(b.r), sc(b.g), sc(b.b));
      }
      render::rect(MAP_X + c * MAP_PX, y, MAP_PX, MAP_PX, col);
    }
  }
  // The mark, if it is on the map.
  if (s.markOn) {
    const int dx = (int)floorf(world::deltaX((float)px + 0.5f, (float)s.markX + 0.5f));
    const int dy = (int)floorf(world::deltaY((float)py + 0.5f, (float)s.markY + 0.5f));
    const int c = dx + MAP_CELLS / 2, r = dy + MAP_CELLS / 2;
    if (c >= 1 && c < MAP_CELLS - 1 && r >= 1 && r < MAP_CELLS - 1) {
      const int mx = MAP_X + c * MAP_PX, my = MAP_Y + r * MAP_PX;
      for (int k = -2; k <= 3; ++k) {
        render::rect(mx + k, my + k, 1, 1, C_TEXT_HI);
        render::rect(mx + 1 - k, my + k, 1, 1, C_TEXT_HI);
      }
    }
  }
  // The player, and which way he faces.
  const int cx = MAP_X + MAP_W / 2, cy = MAP_Y + MAP_W / 2;
  render::rect(cx - 3, cy - 3, 6, 6, C_SHADOW);
  render::rect(cx - 2, cy - 2, 4, 4, C_TEXT_HI);
  const int fx = cx + (int)floorf(s.cam.dx * 7.0f + 0.5f);
  const int fy = cy + (int)floorf(s.cam.dy * 7.0f + 0.5f);
  render::rect(fx - 2, fy - 2, 4, 4, C_SHADOW);
  render::rect(fx - 1, fy - 1, 2, 2, C_TEXT_HI);
}

// ---- the juice timers ----------------------------------------------------------
//
// Each juice working, its bottle and the seconds left, stacked up the left
// edge above the hat slot, clear of the held item in the right corner. The
// bottle's label symbol tells them apart.

static void drawJuices(const game::State& s) {
  int y = BAR_Y - 30;
  for (uint8_t k = game::SI_JUICE_SPEED; k <= game::SI_JUICE_TINY; ++k) {
    const uint16_t t = game::juiceLeft(s, k);
    if (!t) continue;
    itemIcon(6, y, game::specialId(k));
    char buf[8];
    snprintf(buf, sizeof buf, "%u", (unsigned)((t + game::TICK_HZ - 1) / game::TICK_HZ));
    tshadow(28, y + 6, buf, t < 5 * game::TICK_HZ ? C_YELLOW : C_TEXT_HI);
    y -= 28;
  }
}

// ---- the hat -------------------------------------------------------------------
//
// The hat worn, in a slot of its own left of the hotbar.

static void drawHat(const game::State& s) {
  if (s.hat == 0 || s.hat >= game::HAT_N) return;
  const int x = BAR_X - BAR_SLOT - 8;
  rdim(x, BAR_Y, BAR_SLOT, BAR_SLOT, 110);
  uint16_t lut[special_art::PAL_N];
  packPal(special_art::kHatPal[s.hat - 1], special_art::PAL_N, 256, lut);
  const uint8_t hat = s.hat;
  artIcon(x + 4, BAR_Y + 4, special_art::N, lut,
          [hat](int v, int u) { return special_art::hatTexel(hat, v, u); });
}
