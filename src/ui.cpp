// =============================================================================
//  ui.cpp — the screens and cards, and the pieces they are built from
//
//  docs/UI_SPEC.md is the layout, at logical 480 x 320 coordinates; the
//  reference drawing of every piece is tools/ui-mockups.py. Every colour is a
//  compile-time render::pack() (ui.h, namespace theme). Every x and width
//  passed to a primitive is even. The HUD is in hud.cpp.
// =============================================================================
#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "content/special_art.h"
#include "content/title_art.h"
#include "hal/hal.h"
#include "render.h"
#include "sprites.h"
#include "textures.h"
#include "world.h"

namespace ui {

using namespace theme;
using render::pack;

namespace {

constexpr int W = 480;
constexpr int H = 320;

constexpr uint16_t HEART_ED = pack(0x1a, 0x10, 0x10);   // the heart's outline

int even(int v) { return v & ~1; }

// Centred on cx, on an even x, optionally shadowed (text over a picture).
void centred(int cx, int y, const char* s, uint16_t c, int scale = 1,
             bool shadow = false) {
  const int x = even(cx - render::textWidth(s, scale) / 2);
  if (shadow) render::textShadow(x, y, s, c, scale);
  else        render::text(x, y, s, c, scale);
}

// Right-aligned so the text ends at rx.
void rightText(int rx, int y, const char* s, uint16_t c, bool shadow = false) {
  const int x = even(rx - render::textWidth(s));
  if (shadow) render::textShadow(x, y, s, c);
  else        render::text(x, y, s, c);
}

// The corner insets, row by row from the edge: R4 is 4 then 2, R2 is 2.
int insets(int r, int* ins) {
  if (r >= 4) { ins[0] = 4; ins[1] = 2; return 2; }
  if (r >= 2) { ins[0] = 2; return 1; }
  return 0;
}

// The key names the HAL spells in capitals, in the sentence case the cards use.
// Anything else (W, E S, 1-9, a touch button's name) is shown as the HAL gives it.
const char* keyName(const char* k) {
  static const char* const kMap[][2] = {
    { "ENTER", "Enter" }, { "ESC", "Esc" }, { "TAB", "Tab" }, { "SPACE", "Space" },
    { "DEL", "Del" }, { "SHIFT", "Shift" }, { "FN", "Fn" }, { "BACK", "Back" },
  };
  if (!k) return "";
  for (const auto& m : kMap) if (!strcmp(k, m[0])) return m[1];
  return k;
}

bool isUpDown(const char* l)    { return l[0] == '\x18' && l[1] == '\x19' && !l[2]; }
bool isLeftRight(const char* l) { return l[0] == '\x1B' && l[1] == '\x1A' && !l[2]; }

uint8_t scale8(int v, int mul) {
  const int q = v * mul / 256;
  return (uint8_t)(q < 0 ? 0 : (q > 255 ? 255 : q));
}

// A pattern of 2 px wide cells, rowh rows tall, '.' clear, '1'..'4' pal[0..3].
void pattern(int x, int y, const char* const* rows, int n, const uint16_t* pal,
             int rowh) {
  for (int r = 0; r < n; ++r)
    for (int c = 0; rows[r][c]; ++c)
      if (rows[r][c] >= '1' && rows[r][c] <= '4')
        render::rect(x + 2 * c, y + r * rowh, 2, rowh, pal[rows[r][c] - '1']);
}

// The heal, as a heart in HEART (#f0b4a4) and HEART_HI (#fff0e8), scaled by mul.
void heart(int x, int y, int mul) {
  static const char* const kRows[] = { ".11...11.", "1221.1221", "123212221", "122222221",
                                       ".1222221.", "..12221..", "...121...", "....1...." };
  const uint16_t pal[3] = {
    HEART_ED,
    pack(scale8(0xf0, mul), scale8(0xb4, mul), scale8(0xa4, mul)),
    pack(scale8(0xff, mul), scale8(0xf0, mul), scale8(0xe8, mul)) };
  pattern(x, y, kRows, 8, pal, 2);   // 18 x 16
}

// A 16x16 or 32x32 indexed picture sampled into 24 x 24 logical pixels: twelve
// 2 px columns by 24 rows.
template <typename F>
void icon24(int x, int y, int artN, F texel) {
  for (int r = 0; r < 24; ++r) {
    const int ar = r * artN / 24;
    for (int c = 0; c < 12; ++c) {
      const int ac = c * artN / 12;
      uint16_t col;
      if (texel(ar, ac, col)) render::rect(x + 2 * c, y + r, 2, 1, col);
    }
  }
}

// A block's 16x16 item art at 12 x 12 logical pixels (six 2 px columns by 12
// rows), each sampled at its centre: the recipe book's cells.
void blockArt12(int x, int y, uint8_t mat, int mul) {
  const uint8_t (*art)[sprites::BLOCKITEM_W] = sprites::blockItemArt(mat);
  const uint8_t (*pal)[3] = sprites::blockItemPal(mat);
  for (int r = 0; r < 12; ++r) {
    const int ar = (2 * r + 1) * sprites::BLOCKITEM_H / 24;
    for (int c = 0; c < 6; ++c) {
      const uint8_t k = art[ar][(2 * c + 1) * sprites::BLOCKITEM_W / 12];
      if (k) render::rect(x + 2 * c, y + r, 2, 1,
                          pack(scale8(pal[k][0], mul), scale8(pal[k][1], mul),
                               scale8(pal[k][2], mul)));
    }
  }
}

// The star beside "New best", 14 x 13, in COIN.
void star(int x, int y) {
  static const char* const kRows[] = { "...1...", "...1...", "..111..", "1111111",
                                       ".11111.", "..111..", ".11.11.", ".1...1." };
  const uint16_t pal[1] = { COIN };
  pattern(x, y, kRows, 8, pal, 2);
}

// The board's back and OK keys, as hal::caps() names them.
const char* backKey() { return hal::caps().kBack; }
const char* okKey()   { return hal::caps().kConfirm; }

// The browser on a touch screen hands over the pad's names (web/hal_web.cpp),
// where Back is the PAUSE button: no number row, no minus and plus, and its
// CMD button in place of T.
bool touchCaps(const hal::Caps& c) { return c.kBack && !strcmp(c.kBack, "PAUSE"); }

// Text drawn a word at a time with gap px between words in place of the font's
// space. Returns the width; draws nothing when draw is false.
int gappedText(int x, int y, const char* s, uint16_t c, int gap, bool draw) {
  char word[48];
  int w = 0;
  for (const char* p = s; *p;) {
    while (*p == ' ') ++p;
    int n = 0;
    while (p[n] && p[n] != ' ' && n < (int)sizeof word - 1) { word[n] = p[n]; ++n; }
    if (!n) break;
    word[n] = 0;
    p += n;
    if (w) w += 2 + gap;   // the last glyph's own gap column, then the word gap
    if (draw) render::text(x + w, y, word, c);
    w += render::textWidth(word);
  }
  return w;
}
constexpr int CREDIT_GAP = 6;

}  // namespace

// ---- building blocks ------------------------------------------------------------

void roundRect(int x, int y, int w, int h, uint16_t c, int r) {
  int ins[2];
  const int n = insets(r, ins);
  for (int k = 0; k < n; ++k) {
    render::rect(x + ins[k], y + k, w - 2 * ins[k], 1, c);
    render::rect(x + ins[k], y + h - 1 - k, w - 2 * ins[k], 1, c);
  }
  render::rect(x, y + n, w, h - 2 * n, c);
}

void roundDim(int x, int y, int w, int h, int keep, int r) {
  int ins[2];
  const int n = insets(r, ins);
  for (int k = 0; k < n; ++k) {
    render::dim(x + ins[k], y + k, w - 2 * ins[k], 1, keep);
    render::dim(x + ins[k], y + h - 1 - k, w - 2 * ins[k], 1, keep);
  }
  render::dim(x, y + n, w, h - 2 * n, keep);
}

void roundFrame(int x, int y, int w, int h, uint16_t c, int r, int rows) {
  int ins[2];
  const int n = insets(r, ins);
  for (int q = 0; q < rows; ++q) {
    const int yy = y + q, hh = h - 2 * q;
    const int i0 = n ? ins[0] : 0;
    render::rect(x + i0, yy, w - 2 * i0, 1, c);
    render::rect(x + i0, yy + hh - 1, w - 2 * i0, 1, c);
    for (int k = 1; k <= n; ++k) {
      const int i = (k < n) ? ins[k] : 0;
      int seg = ins[k - 1] - i;
      if (seg < 2) seg = 2;
      render::rect(x + i, yy + k, seg, 1, c);
      render::rect(x + w - i - seg, yy + k, seg, 1, c);
      render::rect(x + i, yy + hh - 1 - k, seg, 1, c);
      render::rect(x + w - i - seg, yy + hh - 1 - k, seg, 1, c);
    }
    const int m = n + 1;
    render::rect(x, yy + m, 2, hh - 2 * m, c);
    render::rect(x + w - 2, yy + m, 2, hh - 2 * m, c);
  }
}

void triRight(int x, int y, int h, uint16_t c) {
  for (int k = 0; h - 4 * k > 0; ++k) render::rect(x + 2 * k, y + 2 * k, 2, h - 4 * k, c);
}

void triLeft(int x, int y, int h, uint16_t c) {
  const int n = (h + 3) / 4;
  for (int k = 0; k < n; ++k)
    render::rect(x + 2 * (n - 1 - k), y + 2 * k, 2, h - 4 * k, c);
}

void triUp(int x, int y, int w, uint16_t c) {
  const int n = (w + 3) / 4;
  for (int k = 0; k < n; ++k)
    render::rect(x + 2 * k, y + 2 * (n - 1 - k), w - 4 * k, 2, c);
}

void triDown(int x, int y, int w, uint16_t c) {
  for (int k = 0; w - 4 * k > 0; ++k) render::rect(x + 2 * k, y + 2 * k, w - 4 * k, 2, c);
}

int keyChipWidth(const char* label) {
  if (!label) return 0;
  if (isUpDown(label) || isLeftRight(label)) return 44;
  int w = render::textWidth(keyName(label)) + 12;
  if (w < 28) w = 28;
  return (w + 1) & ~1;
}

int keyChip(int x, int y, const char* label) {
  if (!label) return 0;
  const int w = keyChipWidth(label);
  roundRect(x, y, w, 20, ROW, 2);
  roundFrame(x, y, w, 20, LINE, 2);
  if (isUpDown(label)) {
    triUp(x + 8, y + 7, 12, TEXT_HI);
    triDown(x + 24, y + 7, 12, TEXT_HI);
  } else if (isLeftRight(label)) {
    triLeft(x + 10, y + 4, 12, TEXT_HI);
    triRight(x + 26, y + 4, 12, TEXT_HI);
  } else {
    const char* k = keyName(label);
    render::text(even(x + (w - render::textWidth(k)) / 2), y + 3, k, TEXT_HI);
  }
  return w;
}

void hints(int cx, int y, const Hint* p, int n, bool shadow) {
  int total = 0;
  for (int i = 0; i < n; ++i) {
    if (i) total += 20;
    total += keyChipWidth(p[i].key) + 8 + render::textWidth(p[i].action);
  }
  int x = even(cx - total / 2);
  for (int i = 0; i < n; ++i) {
    if (i) x += 20;
    x += keyChip(x, y, p[i].key) + 8;
    if (shadow) render::textShadow(x, y + 3, p[i].action, GRAY_LT);
    else        render::text(x, y + 3, p[i].action, GRAY_LT);
    x += render::textWidth(p[i].action);
  }
}

void menuRow(int x, int y, int w, const char* label, bool on, const char* value,
             bool enabled) {
  roundRect(x, y, w, 28, on ? ROW_ON : ROW);
  roundFrame(x, y, w, 28, on ? GREEN : LINE);
  if (on && enabled) triRight(x + 10, y + 9, 10, GREEN_GLOW);
  const uint16_t col = !enabled ? FAINT : (on ? TEXT_HI : GRAY_LT);
  render::text(x + 24, y + 7, label, col);
  if (value) rightText(x + w - 14, y + 7, value, col);
}

void card(int x, int y, int w, int h, const char* title) {
  roundRect(x, y, w, h, PANEL);
  roundFrame(x, y, w, h, LINE);
  if (title) centred(x + w / 2, y + 12, title, GREEN_GLOW);
}

void selectionFrame(int x, int y, int w, int h) {
  roundFrame(x, y, w, h, TEXT_HI, 4, 2);
}

void coin(int x, int y) {
  static const char* const kRows[] = { ".1111.", "123321", "132241", "122241",
                                       "124441", ".1111." };
  const uint16_t pal[4] = { COIN_ED, COIN, COIN_HI, COIN_SH };
  pattern(x, y, kRows, 6, pal, 2);   // 12 x 12
}

void cardIcon(int x, int y, uint8_t item, int mul) {
  if (item == game::ITEM_NONE) {          // the heal: a heart
    heart(x + 4, y + 4, mul);
    return;
  }
  if (game::isTool(item)) {
    const bool sword = game::toolKind(item) == game::TK_SWORD;
    const uint8_t tier = game::toolTier(item);
    const uint8_t (*art)[sprites::PICK_W] = sword ? sprites::kSword[0] : sprites::kPick[0];
    const uint8_t (*pal)[3] = sword ? sprites::kSwordTierPal[tier] : sprites::kPickTierPal[tier];
    icon24(x, y, sprites::PICK_W, [&](int r, int c, uint16_t& col) {
      const uint8_t k = art[r][c];
      if (!k) return false;
      col = pack(scale8(pal[k][0], mul), scale8(pal[k][1], mul), scale8(pal[k][2], mul));
      return true;
    });
    return;
  }
  if (game::isGood(item)) {
    const uint8_t icon = game::goodKind(item);   // Good and ItemIcon share an order
    if (icon >= special_art::ICON_COUNT) return;
    const uint8_t (*pal)[3] = special_art::kIconPal[icon];
    icon24(x, y, special_art::N, [&](int r, int c, uint16_t& col) {
      const uint8_t k = special_art::iconTexel(icon, r, c);
      if (!k) return false;
      col = pack(scale8(pal[k][0], mul), scale8(pal[k][1], mul), scale8(pal[k][2], mul));
      return true;
    });
    return;
  }
  if (game::isSpecial(item)) {
    const uint8_t kind = game::specialKind(item);
    const uint8_t (*pal)[3] = special_art::kPal[kind];
    const bool pick = special_art::usesPick(kind);
    icon24(x, y, pick ? sprites::PICK_W : special_art::N, [&](int r, int c, uint16_t& col) {
      const uint8_t k = pick ? sprites::kPick[0][r][c] : special_art::texel(kind, r, c);
      if (!k) return false;
      col = pack(scale8(pal[k][0], mul), scale8(pal[k][1], mul), scale8(pal[k][2], mul));
      return true;
    });
    return;
  }
  if (item < world::B_COUNT) {
    // The block's modeled item art, as on the hotbar and on the floor.
    const uint8_t (*art)[sprites::BLOCKITEM_W] = sprites::blockItemArt(item);
    const uint8_t (*pal)[3] = sprites::blockItemPal(item);
    icon24(x, y, sprites::BLOCKITEM_W, [&](int r, int c, uint16_t& col) {
      const uint8_t k = art[r][c];
      if (!k) return false;
      col = pack(scale8(pal[k][0], mul), scale8(pal[k][1], mul), scale8(pal[k][2], mul));
      return true;
    });
  }
}

// ---- the title's world ------------------------------------------------------------

void titleBackdrop(int keep) {
  // Night sky, #0b1118 at the top to #1c2632 at row 229.
  for (int y = 0; y < 230; ++y) {
    const int t = y * 256 / 230;
    render::rect(0, y, W, 1,
                 pack((uint8_t)(0x0b + ((0x1c - 0x0b) * t >> 8)),
                      (uint8_t)(0x11 + ((0x26 - 0x11) * t >> 8)),
                      (uint8_t)(0x18 + ((0x32 - 0x18) * t >> 8))));
  }
  static const int16_t kStars[][2] = {
    { 36, 18 }, { 92, 52 }, { 148, 10 }, { 206, 34 }, { 300, 22 }, { 352, 58 },
    { 410, 14 }, { 452, 40 }, { 20, 120 }, { 468, 112 }, { 64, 96 }, { 430, 140 } };
  for (const auto& s : kStars) render::rect(s[0], s[1], 2, 1, pack(0x6a, 0x70, 0x78));
  static const uint8_t kFar[30] = { 196, 188, 180, 180, 172, 180, 188, 196, 204, 196,
                                    188, 180, 172, 168, 172, 180, 188, 188, 196, 204,
                                    208, 200, 192, 188, 192, 200, 208, 212, 216, 220 };
  static const uint8_t kNear[30] = { 228, 224, 220, 224, 232, 236, 232, 228, 232, 238,
                                     240, 236, 232, 228, 224, 228, 232, 236, 238, 232,
                                     228, 224, 220, 216, 220, 224, 228, 232, 236, 238 };
  for (int i = 0; i < 30; ++i) render::rect(i * 16, kFar[i], 16, 240 - kFar[i], pack(0x15, 0x1e, 0x26));
  for (int i = 0; i < 30; ++i) render::rect(i * 16, kNear[i], 16, 252 - kNear[i], pack(0x0f, 0x16, 0x1a));
  render::rect(0, 252, W, 6, pack(0x2e, 0x4a, 0x26));
  render::rect(0, 258, W, H - 258, pack(0x2a, 0x1e, 0x16));
  const uint16_t seam = pack(0x22, 0x18, 0x10);
  for (int bx = 0; bx < W; bx += 16) render::rect(bx, 258, 2, H - 258, seam);
  for (int by = 274; by < H; by += 16) render::rect(0, by, W, 1, seam);
  if (keep < 256) render::dim(0, 0, W, H, keep);
}

void logo(int top) {
  // The art is stored as the board stores pixels: one entry is two logical
  // columns. Written straight into the rows of this field.
  const int x0 = even((W - title_art::W * 2) / 2);
  uint16_t pal[title_art::PAL_N];
  for (int i = 0; i < title_art::PAL_N; ++i)
    pal[i] = pack(title_art::kPal[i][0], title_art::kPal[i][1], title_art::kPal[i][2]);
  for (int r = 0; r < title_art::H; ++r) {
    const int y = top + r;
    if (y < 0 || y >= H) continue;
    uint16_t* p = render::rowPtr(y);
    if (!p) continue;
    for (int c = 0; c < title_art::W; ++c) {
      const uint8_t k = title_art::kPix[r][c];
      if (!k) continue;
      const int lx = x0 + 2 * c;
      if (lx < 0 || lx + 1 >= W) continue;
      p[render::colOf(lx)] = pal[k];
      p[render::colOf(lx + 1)] = pal[k];
    }
  }
}

// ---- boot and loading -------------------------------------------------------------

void boot(const char* board, int keep) {
  render::fill(BG);
  logo(116);
  if (board) centred(240, 226, board, FAINT);
  if (keep < 256) render::dim(0, 0, W, H, keep);
}

// One tip per load, never changing during it. Each says something true about
// the game that a player would not find out from the screen.
static const char* const kTips[] = {
  "Walls 2 high keep Mirewalkers out.",
  "Diamonds are deep. Dig down.",
  "Recipes care where blocks sit.",
  "Lava burns what falls in.",
  "A compass points the way home.",
  "The book fills the grid for you.",
  "Puffcaps burst. Keep away.",
  "Bread heals more than an apple.",
};
constexpr int TIP_N = (int)(sizeof(kTips) / sizeof(kTips[0]));
int tipCount() { return TIP_N; }

void loading(int pct, const char* stage, int tip) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  titleBackdrop();
  logo(40);
  if (stage && *stage) centred(240, 168, stage, GRAY_LT, 1, true);
  roundRect(120, 192, 240, 8, BORDER, 2);
  const int fill = even(240 * pct / 100);
  if (fill >= 4) {
    roundRect(120, 192, fill, 8, GREEN, 2);
    if (fill > 4) render::rect(122, 192, fill - 4, 1, GREEN_GLOW);
  }
  char buf[8];
  snprintf(buf, sizeof buf, "%d%%", pct);
  centred(240, 208, buf, GRAY, 1, true);
  const char* t = kTips[((tip % TIP_N) + TIP_N) % TIP_N];
  const int tw = render::textWidth("Tip") + 8 + render::textWidth(t);
  const int x = even(240 - tw / 2);
  render::textShadow(x, 290, "Tip", GREEN_GLOW);
  render::textShadow(x + render::textWidth("Tip") + 8, 290, t, GRAY_LT);
}

// ---- title ----------------------------------------------------------------------

// The title no longer shows a caption (the owner keeps on-screen text to what
// does a job), so these only keep the index the boot remembers.
static constexpr int SPLASH_N = 32;
static int s_splash = -1;
int  splashIndex() { return s_splash; }
void setSplashIndex(int i) { s_splash = (i >= 0 && i < SPLASH_N) ? i : -1; }
void rerollSplash(uint32_t seed) {
  seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
  int pick = (int)(seed % (uint32_t)(SPLASH_N - 1));
  if (s_splash >= 0 && pick >= s_splash) ++pick;
  s_splash = pick;
}

void title(const char* board, uint32_t best, int sel) {
  (void)board;
  titleBackdrop();
  logo(40);
  static const char* const kRows[TITLE_ROWS] = { "Play", "Controls", "Credits" };
  for (int i = 0; i < TITLE_ROWS; ++i) menuRow(140, 148 + 36 * i, 200, kRows[i], i == sel);
  if (best) {
    char buf[24];
    snprintf(buf, sizeof buf, "Best %lu", (unsigned long)best);
    render::textShadow(16, 294, buf, GRAY);
  }
  const Hint h[] = { { hal::caps().kMove, "move" }, { okKey(), "choose" } };
  hints(330, 292, h, 2, true);
}

// ---- controls ---------------------------------------------------------------------

void controlsCard(const char* footer, bool overWorld) {
  (void)footer;
  if (overWorld) render::dim(0, 0, W, H, 96);
  else           titleBackdrop(96);
  // The title at the left rather than centred: centred, it ran into the board
  // name and read as one phrase, "Controls Cardputer ADV".
  card(16, 10, 448, 300);
  render::text(32, 22, "Controls", GREEN_GLOW);
  rightText(450, 22, hal::boardName(), GRAY);

  const hal::Caps& c = hal::caps();
  const bool touch = touchCaps(c);
  struct Row { const char* key; const char* what; };
  Row rows[18];
  int n = 0;
  // Moving down the left column, acting down the right, when the board has
  // all sixteen (eight a column); with fewer the split falls where it falls.
  // On touch the bar is tapped and the pad's CMD opens the mod menu.
  rows[n++] = { c.kMove,  "Move" };
  rows[n++] = { c.kTurn,  "Turn" };
  // The pad's LOOK UP and LOOK DOWN: the short label keeps the right column
  // in place beside the wide CRAFT chip.
  if (c.kLook) rows[n++] = { c.kLook, touch ? "Up, down" : "Look up/down" };
  if (c.kRun)  rows[n++] = { c.kRun,  "Run on/off" };
  if (c.kFly)  rows[n++] = { c.kFly,  "Fly on/off" };
  if (c.kJump) rows[n++] = { c.kJump, c.kFly ? "Jump, fly up" : "Jump" };
  if (c.kDown) rows[n++] = { c.kDown, "Fly down" };
  rows[n++] = { touch ? "CMD" : "T", "Mod menu" };
  rows[n++] = { c.kAct,   "Mine" };
  rows[n++] = { c.kBuild, "Build" };
  if (touch) {
    rows[n++] = { "BAR", "Tap a slot" };
  } else {
    rows[n++] = { "1-0", "Pick a slot" };
    rows[n++] = { "- +", "Cycle items" };
  }
  if (c.kDrop) rows[n++] = { c.kDrop, "Drop" };
  rows[n++] = { c.kCraft, "Craft" };
  const bool centreOnOk = c.kCentre && c.kConfirm && !strcmp(c.kCentre, c.kConfirm);
  rows[n++] = { c.kConfirm, centreOnOk ? "OK, recenter" : "OK" };
  if (c.kCentre && !centreOnOk) rows[n++] = { c.kCentre, "Recenter" };
  rows[n++] = { c.kBack, "Pause, back" };

  // The right column at 232: "OK, recenter" then ends 12 px inside the card's
  // edge, so a label there is 12 characters at most; the left column at 20
  // keeps "Look up/down" 16 px clear of the Esc chip.
  // The last chip (20 tall) ends 8 px above the rule at 258, so the last row
  // starts at 230 or above: 182 px for per - 1 gaps, 34 at most. Six rows a
  // column take 34, the Cardputer's sixteen (eight a column) take 26.
  const int per = (n + 1) / 2;
  const int pitch = per <= 1 ? 34 : (182 / (per - 1) < 34 ? 182 / (per - 1) : 34);
  // The touch pad's names make wider chips than the keys: the right column
  // moves right until each chip is 12 px clear of the label beside it.
  int right = 232;
  for (int i = per; i < n; ++i) {
    const int need = 20 + 88 + render::textWidth(rows[i - per].what) + 12 +
                     keyChipWidth(rows[i].key) - 76;
    if (need > right) right = even(need + 1);
  }
  for (int i = 0; i < n; ++i) {
    const int bx = (i < per) ? 20 : right;
    const int y = 48 + pitch * (i < per ? i : i - per);
    keyChip(bx + 76 - keyChipWidth(rows[i].key), y, rows[i].key);
    render::text(bx + 88, y + 3, rows[i].what, TEXT);
  }
  render::rect(32, 258, 416, 1, BORDER);
  const Hint h[] = { { backKey(), "back" } };
  hints(240, 274, h, 1, false);
}

// ---- credits ----------------------------------------------------------------------

const char* const kCreditLine = "Designed by Bootdsc, encabulated by Claude.";

void credits() {
  titleBackdrop(150);
  centred(240, 84, "DEXTER'S WORLD", GREEN_GLOW, 2);
  gappedText(even(240 - creditLineWidth() / 2), 146, kCreditLine, TEXT, CREDIT_GAP, true);
  centred(240, 170, "Based on Card Craft by REZOR (MIT license)", GRAY_LT);
  centred(240, 212, "Made for Dexter", TEXT);
}

int creditLineWidth() { return gappedText(0, 0, kCreditLine, TEXT, CREDIT_GAP, false); }

// ---- menus ------------------------------------------------------------------------

void Menu::open(const char* title, const MenuItem* items, int count) {
  title_ = title;
  items_ = items;
  count_ = count > MAX_ROWS ? MAX_ROWS : count;
  index_ = 0;
  hints_ = nullptr;
  hintN_ = 0;
}

void Menu::move(int delta) {
  if (count_ <= 0) return;
  index_ = ((index_ + delta) % count_ + count_) % count_;
}

void Menu::draw(const char* footer) const {
  (void)footer;
  if (!items_) return;
  render::dim(0, 0, W, H, 96);
  const int n = count_;
  // Eight rows (the browser's Settings with the Minimap row) pitch at 29, not
  // 32, and the card loses 8 rows of margin, or it would run off the panel.
  const int pitch = n > 7 ? 29 : 32;
  const int body = 28 * n + (pitch - 28) * (n - 1);
  const int h = body + (n > 7 ? 76 : 84);
  const int top = even((H - h) / 2);
  // 288 wide (UI_SPEC 4.6): its own footer, "[up/down] move [Enter] choose",
  // is 262 px in font5x14 and ran out of the first draft's 232.
  card(96, top, 288, h, title_);
  for (int i = 0; i < n; ++i)
    menuRow(108, top + (n > 7 ? 36 : 40) + pitch * i, 264, items_[i].label, i == index_, items_[i].value,
            items_[i].enabled);
  if (hints_) {
    hints(240, top + (n > 7 ? 46 : 52) + body, hints_, hintN_, false);
    return;
  }
  const Hint hh[] = { { hal::caps().kMove, "move" }, { okKey(), "choose" } };
  hints(240, top + (n > 7 ? 46 : 52) + body, hh, 2, false);
}

// ---- the pause card and the Settings card ------------------------------------------

int pauseItems(MenuItem* items, uint8_t* rows) {
  static const char* const kLabel[PAUSE_ROWS] = {
    "Resume", "Settings", "Mod menu", "Controls", "New world", "Quit to title" };
  for (int i = 0; i < PAUSE_ROWS; ++i) {
    items[i] = MenuItem{ kLabel[i], nullptr, true, nullptr };
    rows[i] = (uint8_t)i;
  }
  return PAUSE_ROWS;
}

static const int kDistSteps[DIST_STEP_N] = { 0, 12, 16, 20, 24, 28, 32, 40 };
int distStepAt(int i) { return kDistSteps[i < 0 ? 0 : (i >= DIST_STEP_N ? DIST_STEP_N - 1 : i)]; }

int distStep(int d, int delta, bool wrap) {
  if (delta > 0) {
    for (int i = 0; i < DIST_STEP_N; ++i) if (kDistSteps[i] > d) return kDistSteps[i];
    return wrap ? kDistSteps[0] : kDistSteps[DIST_STEP_N - 1];
  }
  if (delta < 0) {
    for (int i = DIST_STEP_N - 1; i >= 0; --i) if (kDistSteps[i] < d) return kDistSteps[i];
    return wrap ? kDistSteps[DIST_STEP_N - 1] : kDistSteps[0];
  }
  return d;
}

float turnScale(int i) {
  static const float kScale[TURN_STEP_N] = { 0.75f, 1.0f, 1.35f };
  return kScale[i < 0 ? 0 : (i >= TURN_STEP_N ? TURN_STEP_N - 1 : i)];
}

int turnStep(int i, int delta, bool wrap) {
  const int j = i + delta;
  if (j < 0) return wrap ? TURN_STEP_N - 1 : 0;
  if (j >= TURN_STEP_N) return wrap ? 0 : TURN_STEP_N - 1;
  return j;
}

int settingsItems(const SettingsView& v, MenuItem* items, uint8_t* rows) {
  static char dist[12], pics[12], tracks[12];   // room for any int
  static const char* const kTurn[TURN_STEP_N] = { "Slow", "Normal", "Fast" };
  int n = 0;
  auto row = [&](const char* label, SettingRow r, const char* value) {
    items[n] = MenuItem{ label, nullptr, true, value };
    rows[n] = (uint8_t)r;
    ++n;
  };
  row("Sound", SR_SOUND, v.sound ? "On" : "Off");
  row("Music", SR_MUSIC, v.music ? "On" : "Off");
  if (v.dist > 0) snprintf(dist, sizeof dist, "%d", v.dist);
  row("Draw distance", SR_DIST, v.dist > 0 ? dist : "Auto");
  row("Turn speed", SR_TURN, kTurn[turnStep(v.turn, 0, false)]);
  row("Minimap", SR_MINIMAP, v.map ? "On" : "Off");
  if (v.showDiag && !v.files) row("Diagnostics", SR_DIAG, v.diag ? "On" : "Off");
  if (v.files) {
    snprintf(pics, sizeof pics, "%d", v.pictures);
    row("Your pictures", SR_PICTURES, v.pictures > 0 ? pics : "None");
    snprintf(tracks, sizeof tracks, "%d", v.tracks);
    row("Your music", SR_OWN_MUSIC, v.tracks > 0 ? tracks : "Off");
  }
  row("Back", SR_BACK, nullptr);
  return n;
}

const Hint* settingsHints(uint8_t row, int* n) {
  static Hint h[2];
  const bool value = row == SR_SOUND || row == SR_MUSIC || row == SR_DIST || row == SR_TURN ||
                     row == SR_DIAG || row == SR_MINIMAP;
  h[0] = Hint{ hal::caps().kMove, "move" };
  h[1] = value ? Hint{ hal::caps().kTurn, "change" } : Hint{ okKey(), "choose" };
  *n = 2;
  return h;
}

SettingAct settingsPress(SettingsView& v, uint8_t row, int step, bool confirm) {
  if (!step && !confirm) return SA_NONE;
  // OK moves a stepped value forward, round to the start after the last.
  const int dir = step ? step : 1;
  const bool wrap = step == 0;
  switch (row) {
    case SR_SOUND: v.sound = !v.sound; return SA_CHANGED;
    case SR_MUSIC: v.music = !v.music; return SA_CHANGED;
    case SR_DIST: {
      const int d = distStep(v.dist, dir, wrap);
      if (d == v.dist) return SA_NONE;
      v.dist = d;
      return SA_CHANGED;
    }
    case SR_TURN: {
      const int t = turnStep(v.turn, dir, wrap);
      if (t == v.turn) return SA_NONE;
      v.turn = t;
      return SA_CHANGED;
    }
    case SR_DIAG:
      if (!v.showDiag) return SA_NONE;
      v.diag = !v.diag;
      return SA_CHANGED;
    case SR_MINIMAP: v.map = !v.map; return SA_CHANGED;
    case SR_PICTURES:
      return confirm ? SA_PICK_PICTURES : SA_NONE;
    case SR_OWN_MUSIC:
      // OK picks a list; with one playing, OK or a step turns it off.
      if (v.tracks > 0) return SA_MUSIC_OFF;
      return confirm ? SA_PICK_MUSIC : SA_NONE;
    case SR_BACK:
      return confirm ? SA_BACK : SA_NONE;
    default:
      return SA_NONE;
  }
}

// ---- death ------------------------------------------------------------------------

void deathCard(const game::State& s, uint32_t best, bool isRecord) {
  render::dim(0, 0, W, H, 72);
  card(100, 52, 280, 216);
  centred(240, 66, "You died", TEXT_HI, 2);
  char buf[40];
  snprintf(buf, sizeof buf, "Fell on night %u", (unsigned)s.night);
  centred(240, 106, buf, GRAY_LT);
  snprintf(buf, sizeof buf, "%lu", (unsigned long)game::score(s));
  centred(240, 130, buf, GREEN_GLOW, 2);
  centred(240, 162, "score", GRAY);
  if (isRecord) {
    const int tw = 14 + 8 + render::textWidth("New best");
    const int x = even(240 - tw / 2);
    star(x, 187);
    render::text(x + 22, 186, "New best", TEXT_HI);
  } else {
    snprintf(buf, sizeof buf, "Best %lu", (unsigned long)best);
    centred(240, 186, buf, GRAY);
  }
  // One control (UI_SPEC 4.7); a bed the player slept in wakes him there.
  menuRow(160, 220, 160, s.hasBed ? "Wake at bed" : "Try again", true);
}

// ---- craft ------------------------------------------------------------------------

void craftCard(const game::State& s, const char* footer) {
  (void)footer;
  render::dim(0, 0, W, H, 128);
  card(96, 12, 288, 236, "Craft");
  for (int i = 0; i < game::GRID_N; ++i) {
    const int cx = 124 + 46 * (i % 2), cy = 50 + 46 * (i / 2);
    roundRect(cx, cy, 40, 40, ROW, 2);
    roundFrame(cx, cy, 40, 40, LINE, 2);
    if (s.grid[i] < world::B_COUNT) cardIcon(cx + 8, cy + 8, s.grid[i]);
    if (i == s.gridSel) selectionFrame(cx - 2, cy - 2, 44, 44);
  }
  triRight(226, 85, 16, GRAY_LT);

  const uint8_t r = game::matchGrid(s.grid);
  const bool afford = (r != game::R_NONE) && game::canAffordGrid(s);
  roundRect(254, 69, 48, 48, ROW, 2);
  if (afford) roundFrame(254, 69, 48, 48, TEXT_HI, 2, 2);
  else        roundFrame(254, 69, 48, 48, LINE, 2);
  if (r != game::R_NONE) {
    const game::RecipeInfo& ri = game::recipeInfo(r);
    cardIcon(266, 81, ri.outItem, afford ? 256 : 110);
    const unsigned q = ri.outItem == game::ITEM_NONE ? ri.heal : ri.outQty;
    if (q > 1) {
      char buf[8];
      snprintf(buf, sizeof buf, "x%u", q);
      render::text(306, 99, buf, afford ? TEXT : GRAY);
    }
  }
  if (s.gridSel == game::GRID_FOCUS_OUT) selectionFrame(250, 65, 56, 56);

  char line[48];
  if (r != game::R_NONE) {
    if (afford) {
      centred(240, 140, game::recipeInfo(r).name, TEXT_HI);
    } else {
      snprintf(line, sizeof line, "%s: need more", game::recipeInfo(r).name);
      centred(240, 140, line, GRAY);
    }
  } else {
    const uint8_t loose = game::matchLoose(s.grid);
    if (loose != game::R_NONE) {
      snprintf(line, sizeof line, "%s: wrong shape", game::recipeInfo(loose).name);
      centred(240, 140, line, GRAY_LT);
    } else {
      centred(240, 140, "No recipe", GRAY);
    }
  }
  menuRow(140, 170, 200, "Recipes", s.gridSel == game::GRID_FOCUS_BOOK);
  const Hint h[] = { { okKey(), "make" }, { backKey(), "back" } };
  hints(240, 214, h, 2, false);
}

// ---- recipes ----------------------------------------------------------------------

void recipeBook(const game::State& s, int sel, const char* footer) {
  (void)footer;
  const int n = (int)game::R_COUNT;
  if (sel < 0) sel = 0;
  if (sel >= n) sel = n - 1;
  render::dim(0, 0, W, H, 128);
  card(40, 12, 400, 244);
  centred(240, 20, "Recipes", GREEN_GLOW);
  char buf[32];
  snprintf(buf, sizeof buf, "%d/%d", sel + 1, n);
  rightText(424, 20, buf, GRAY);

  int first = sel - BOOK_ROWS / 2;
  if (first > n - BOOK_ROWS) first = n - BOOK_ROWS;
  if (first < 0) first = 0;
  for (int k = 0; k < BOOK_ROWS && first + k < n; ++k) {
    const int ri = first + k;
    const game::RecipeInfo& r = game::recipeInfo((uint8_t)ri);
    const bool on = ri == sel;
    const bool can = game::canCraft(s, (uint8_t)ri);
    const int y = 44 + 30 * k;
    roundRect(52, y, 372, 28, on ? ROW_ON : ROW, 2);
    if (on) roundFrame(52, y, 372, 28, GREEN, 2);
    // The 2x2 grid as each block's item art, 12 x 12 at a 14 pitch; an empty
    // cell is its outline.
    for (int c = 0; c < game::GRID_N; ++c) {
      const int cx = 60 + 14 * (c % 2), cy = y + 2 + 12 * (c / 2);
      if (r.cells[c] < world::B_COUNT)
        blockArt12(cx, cy, r.cells[c], can ? 256 : 110);
      else
        roundFrame(cx, cy, 12, 12, LINE, 0);
    }
    triRight(92, y + 9, 10, can ? GRAY_LT : FAINT);
    cardIcon(106, y + 2, r.outItem, can ? 256 : 110);
    int tx = 140;
    const unsigned q = r.outItem == game::ITEM_NONE ? r.heal : r.outQty;
    const uint16_t nameCol = !can ? GRAY : (on ? TEXT_HI : TEXT);
    if (q > 1) {
      snprintf(buf, sizeof buf, "x%u", q);
      render::text(tx, y + 7, buf, nameCol);
      tx += render::textWidth(buf) + 8;
    }
    render::text(tx, y + 7, r.name, nameCol);
  }
  if (first > 0) triUp(428, 46, 8, GREEN_GLOW);
  if (first + BOOK_ROWS < n) triDown(428, 218, 8, GREEN_GLOW);
  const Hint h[] = { { okKey(), "fill the grid" }, { backKey(), "back" } };
  hints(240, 230, h, 2, false);
}

// ---- shop -------------------------------------------------------------------------

void shopCell(int i, int& x, int& y) {
  i %= SHOP_PAGE;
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
  // The page, when there is more than one: "Page 1 of 3" by the title.
  const int pages = (game::SHOP_N + SHOP_PAGE - 1) / SHOP_PAGE;
  const int page = sel >= 0 && sel < game::SHOP_N ? sel / SHOP_PAGE : 0;
  if (pages > 1) {
    snprintf(buf, sizeof buf, "Page %d of %d", page + 1, pages);
    render::textShadow(24 + render::textWidth("Shop") + 16, 10, buf, GRAY_LT);
  }

  const int end = (page + 1) * SHOP_PAGE < game::SHOP_N ? (page + 1) * SHOP_PAGE : game::SHOP_N;
  for (int i = page * SHOP_PAGE; i < end; ++i) {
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

// ---- the empty grid ---------------------------------------------------------------

void goneCard() {
  render::dim(0, 0, W, H, 128);
  card(40, 92, 400, 136, "The world is gone");
  centred(240, 136, "Start again on the same island.", GRAY_LT);
  menuRow(160, 176, 160, "Restart", true);
}

}  // namespace ui
