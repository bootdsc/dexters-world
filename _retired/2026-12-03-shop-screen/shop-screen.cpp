// Retired 2026-12-03 (version 4, WORKLIST 20): the shop screen. The secret
// shop is a room under the world now (src/world_shoproom.inl,
// src/game_shop.inl): the portal and a dug glyph shaft both lead to it, the
// goods stand on planks and are bought by aiming at them and pressing use,
// and the HUD's stand card says the price and status. Kept for the record,
// not built. Each block names the file it came from.

// ==== src/app.cpp: screenShop ====

// The shop: rows of five, left and right walk a row, up and down change row.
void screenShop(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  ui::shopRoom();
  ui::shopCard(g.game, g.shopSel, nullptr);
  if (g.lockout) return;
  const int top = ui::SHOP_TOP, n = game::SHOP_N, low = n - top;
  const bool upper = g.shopSel < top;
  const int col = upper ? g.shopSel : g.shopSel - top;
  if (b.navLeft || b.navRight) {
    const int across = upper ? top : low;
    const int c = (col + (b.navLeft ? across - 1 : 1)) % across;
    g.shopSel = upper ? c : top + c;
    sfx::play(sfx::kMenuMove);
  }
  if (b.navUp || b.navDown) {
    // The same place on the other row, or its last item if it is shorter.
    if (upper) g.shopSel = top + (col < low ? col : low - 1);
    else       g.shopSel = col;
    sfx::play(sfx::kMenuMove);
  }
  if (cancel) {
    game::leaveShop(g.game);
    resume();
  } else if (confirm) {
    const game::BuyResult r = game::buy(g.game, game::shopKind(g.shopSel));
    sfx::play(r == game::BUY_OK || r == game::BUY_TAKEN ? sfx::kBuy
                                                        : sfx::kCraftFail);
  }
}

// ==== src/app.cpp: screenPlay, the portal opened the screen ====

  // Walked into the portal: the shop opens on its first item.
  if (ev & game::EV_PORTAL) {
    g.shopSel = 0;
    go(SCR_SHOP);
    return;
  }

// ==== src/app_internal.h: Ctx, the cursor ====

  // The shop's cursor, and the frames since the world ender went off.
  int         shopSel = 0;

// ==== src/ui.h ====

// The shop: a room of its own, items five to a row, a detail card under them.
constexpr int SHOP_TOP = 5;                       // items per row
constexpr int SHOP_Y = 34;                        // top of the first row
constexpr int SHOP_CELL_W = 80, SHOP_CELL_H = 76; // a cell; rows are 84 apart
void shopRoom();
void shopCard(const game::State& s, int sel, const char* footer);
// Where shop item i is drawn (the cell's top-left), for the cursor and a touch
// screen alike.
void shopCell(int i, int& x, int& y);
// What the shop says about one item: "Enter to buy", "Need 40 more points"...
const char* shopStatus(const game::State& s, uint8_t kind, char* buf, int n);

// ==== src/ui.cpp ====

// ---- shop -------------------------------------------------------------------------

void shopCell(int i, int& x, int& y) {
  const int row = i / SHOP_TOP, col = i % SHOP_TOP;
  x = 24 + 88 * col;
  y = SHOP_Y + 84 * row;
}

// The status line and its colour.
static const char* shopLine(const game::State& s, uint8_t kind, char* buf, int n,
                            uint16_t* col) {
  uint16_t c = TEXT;
  const char* out = "";
  switch (game::buyCheck(s, kind)) {
    case game::BUY_OK:
      snprintf(buf, (size_t)n, "%s to buy", keyName(okKey()));
      out = buf;
      break;
    case game::BUY_TAKEN:
      snprintf(buf, (size_t)n, "Owned: %s to take", keyName(okKey()));
      out = buf;
      break;
    case game::BUY_ON_BAR:
      out = "On your bar";
      c = GRAY;
      break;
    case game::BUY_POOR: {
      const uint32_t p = game::specialInfo(kind).price;
      snprintf(buf, (size_t)n, "Need %lu more points", (unsigned long)(p - s.points));
      out = buf;
      c = GRAY;
      break;
    }
    default: break;
  }
  if (col) *col = c;
  return out;
}

const char* shopStatus(const game::State& s, uint8_t kind, char* buf, int n) {
  return shopLine(s, kind, buf, n, nullptr);
}

void shopRoom() {
  // Plank wall rows 12 tall, alternating, seam rows, a seam every 64 px.
  for (int y = 0, k = 0; y < 196; y += 12, ++k) {
    render::rect(0, y, W, 12, (k & 1) ? pack(0x5a, 0x42, 0x28) : pack(0x62, 0x48, 0x2c));
    render::rect(0, y + 11, W, 1, pack(0x3a, 0x2a, 0x18));
    for (int x = (k & 1) ? 32 : 0; x < W; x += 64) render::rect(x, y, 2, 12, pack(0x3a, 0x2a, 0x18));
  }
  render::rect(0, 196, W, H - 196, pack(0x4a, 0x4a, 0x4c));
  for (int y = 196; y < H; y += 16) render::rect(0, y, W, 1, pack(0x3a, 0x3a, 0x3c));
  for (int x = 0; x < W; x += 32) render::rect(x, 196, 2, H - 196, pack(0x3a, 0x3a, 0x3c));
}

void shopCard(const game::State& s, int sel, const char* footer) {
  (void)footer;
  char buf[48];
  render::textShadow(24, 10, "Shop", GREEN_GLOW);
  snprintf(buf, sizeof buf, "%lu", (unsigned long)s.points);
  const int pw = render::textWidth(buf);
  rightText(456, 10, buf, TEXT_HI, true);
  coin(456 - pw - 16, 11);

  for (int i = 0; i < game::SHOP_N; ++i) {
    const uint8_t kind = game::shopKind(i);
    const game::BuyResult br = game::buyCheck(s, kind);
    const bool owned = br == game::BUY_TAKEN || br == game::BUY_ON_BAR;
    const bool can = br == game::BUY_OK || owned;
    int x, y;
    shopCell(i, x, y);
    roundDim(x, y, SHOP_CELL_W, SHOP_CELL_H, 96);
    cardIcon(x + 28, y + 10, game::specialId(kind), can ? 256 : 110);
    const char b = special_art::badge(kind);
    if (b) {
      const char t[2] = { b, 0 };
      render::textShadow(x + 52, y + 24, t, TEXT_HI);
    }
    render::rect(x + 8, y + 40, 64, 4, pack(0x96, 0x70, 0x3c));
    render::rect(x + 8, y + 44, 64, 2, pack(0x46, 0x32, 0x18));
    if (owned) {
      centred(x + 40, y + 54, "Owned", GRAY_LT, 1, true);
    } else {
      snprintf(buf, sizeof buf, "%lu", (unsigned long)game::specialInfo(kind).price);
      const int tw = 12 + 4 + render::textWidth(buf);
      const int px = even(x + 40 - tw / 2);
      coin(px, y + 55);
      render::textShadow(px + 16, y + 54, buf, br == game::BUY_OK ? TEXT_HI : GRAY);
    }
    if (i == sel) selectionFrame(x - 2, y - 2, SHOP_CELL_W + 4, SHOP_CELL_H + 4);
  }

  if (sel >= 0 && sel < game::SHOP_N) {
    const uint8_t kind = game::shopKind(sel);
    card(24, 206, 432, 70);
    centred(240, 214, game::specialInfo(kind).name, TEXT_HI);
    centred(240, 232, game::specialInfo(kind).line, GRAY_LT);
    uint16_t col = TEXT;
    const char* st = shopLine(s, kind, buf, sizeof buf, &col);
    centred(240, 250, st, col);
  }
  render::dim(0, 284, W, 36, 96);
  const Hint h[] = { { hal::caps().kTurn, "pick" }, { okKey(), "buy" }, { backKey(), "leave" } };
  hints(240, 292, h, 3, true);
}

// ==== src/game.h ====

// Back from the shop: the portal stays disarmed until the player steps off it.
void leaveShop(State& s);

// ==== src/game_mod.inl ====

void leaveShop(State& s) {
  s.portalArmed = false;
  // He walks out of the portal facing away from it: in front of him is the
  // world, and the portal is one turn behind him to go back in.
  s.angle += 3.14159265f;
  raycast::setAngle(s.cam, s.angle);
  s.actHeld = s.buildHeld = true;   // the key that left the shop does nothing
}

// ==== test/test_game/test_game.cpp ====

// Placing the spawner puts a portal down; walking into it opens the shop
// once, and not again until he steps out and back in.
static void test_the_portal_opens_the_shop(void) {
  State s = fresh();
  lookDown(s);
  selectSlot(s, SLOT_N - 1);
  TEST_ASSERT_EQUAL_UINT8(specialId(SI_SHOP), heldItem(s));
  Input none, act; act.act = true;
  run(s, none, 2);
  TEST_ASSERT_TRUE(s.aimValid);
  TEST_ASSERT_TRUE(run(s, act, 3) & EV_PLACE);
  TEST_ASSERT_TRUE(s.portalOn);
  TEST_ASSERT_TRUE(s.portalArmed);
  TEST_ASSERT_EQUAL_UINT8(specialId(SI_SHOP), s.slot[SLOT_N - 1]);   // kept

  s.cam.px = (float)s.portalX + 0.5f;
  s.cam.py = (float)s.portalY + 0.5f;
  TEST_ASSERT_TRUE(run(s, none, 2) & EV_PORTAL);
  TEST_ASSERT_FALSE(run(s, none, 30) & EV_PORTAL);   // standing in it
  // He walks out facing away from the portal, so it does not fill his view.
  const float dx = s.cam.dx, dy = s.cam.dy;
  leaveShop(s);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -dx, s.cam.dx);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -dy, s.cam.dy);
  TEST_ASSERT_FALSE(run(s, none, 30) & EV_PORTAL);   // still in it, turned
  s.cam.px += 2.0f;
  run(s, none, 2);
  s.cam.px -= 2.0f;
  TEST_ASSERT_TRUE(run(s, none, 2) & EV_PORTAL);
}

// ==== test/test_render/test_render.cpp, scene list ====

    { "shop",     [] { ui::shopRoom(); ui::shopCard(s_g, 6, nullptr); } },

