// =============================================================================
//  hud.cpp — the in-play HUD, see hud.h and docs/UI_SPEC.md sections 5 and 7
//
//  Logical pixels throughout, every x and width even. Built from render::rect,
//  render::dim and the text calls only; no new primitive.
//
//  Three seams are marked ADAPTER below, each a few lines to change when the
//  part behind it lands:
//    - the game's data (quests, compass, milestones, goods): readGame() and
//      the item helpers under it;
//    - the font: the 5x14 font at scale 1 fills the 10 x 14 cell;
//    - the units: Logical sets render::setUnit(1) while the HUD draws.
// =============================================================================
#include "hud.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <Arduino.h>   // millis(): the board's core, or the host and web stand-ins

#include "console.h"
#include "content/special_art.h"
#include "hal/hal.h"
#include "raycast.h"
#include "render.h"
#include "sprites.h"
#include "world.h"

#ifdef ARDUINO
#include <esp_system.h>   // esp_get_free_heap_size
#endif

namespace ui {

using render::pack;

static_assert(render::W == HUD_W && render::H == HUD_ROWS,
              "the HUD is laid out on the 480x320 logical canvas");

// ---- palette (UI_SPEC 2.1) ---------------------------------------------------
constexpr uint16_t C_GRAY       = pack(0x8a, 0x8a, 0x8a);
constexpr uint16_t C_GRAY_LT    = pack(0xb0, 0xb0, 0xb0);
constexpr uint16_t C_TEXT       = pack(0xd0, 0xd0, 0xd0);
constexpr uint16_t C_TEXT_HI    = pack(0xe0, 0xe0, 0xe0);
constexpr uint16_t C_GREEN_GLOW = pack(0x7d, 0xcf, 0x7d);
constexpr uint16_t C_YELLOW     = pack(0xff, 0xe0, 0x66);
constexpr uint16_t C_SHADOW     = pack(0x00, 0x00, 0x00);
constexpr uint16_t C_HEART      = pack(0xf0, 0xb4, 0xa4);
constexpr uint16_t C_HEART_HI   = pack(0xff, 0xf0, 0xe8);
constexpr uint16_t C_HEART_ED   = pack(0x1a, 0x10, 0x10);
constexpr uint16_t C_HEART_MT   = pack(0x3a, 0x2c, 0x2a);
constexpr uint16_t C_HEART_MT_ED = pack(0x6a, 0x5a, 0x58);
constexpr uint16_t C_COIN       = pack(0xec, 0xba, 0x38);
constexpr uint16_t C_COIN_HI    = pack(0xff, 0xf0, 0xaa);
constexpr uint16_t C_COIN_SH    = pack(0xb8, 0x82, 0x1e);
constexpr uint16_t C_COIN_ED    = pack(0x3c, 0x28, 0x0a);

// ---- timings (UI_SPEC 5) ------------------------------------------------------
constexpr uint32_t TOAST_MS     = 3000;   // one milestone on screen
constexpr uint32_t TOAST_GAP_MS = 300;    // between two queued ones
constexpr uint32_t NAME_MS      = 1500;   // the item name after a slot change
constexpr uint32_t HEALED_MS    = 2000;   // hearts stay up after healing to full
constexpr uint32_t DIAG_MS      = 500;    // diagnostics averaging window
constexpr int      CHAT_W       = 296;    // the chat column
constexpr int      CHAT_ROWS    = 3;
constexpr int      NAME_MAX_W   = 260;    // the item name

// The HUD's clock. Read once per picture: on an interlaced build the second
// field reuses the first field's time, so a timer that runs out between the
// two cannot draw half a picture of it.
static uint32_t nowMs() {
  static uint32_t t = 0;
  if (render::field() == 0 || !t) t = millis();
  return t;
}

static inline int even(int v) { return v & ~1; }

// ADAPTER (units): the primitives multiply by render::unit(), which is S for
// the cards. The HUD lays out in logical pixels, so it draws at unit 1 and
// puts back whatever was set. If the final picture model drops units, delete
// this struct and its two uses.
namespace {   // this file's own types, so no other ui:: type can collide
struct Logical {
  int saved;
  Logical() : saved(render::unit()) { render::setUnit(1); }
  ~Logical() { render::setUnit(saved); }
};
}  // namespace

// Every HUD text call goes through the helpers below, at scale 1: the 5x14
// font fills the 10 x 14 cell the HUD was laid out for.
static constexpr int tscale() { return 1; }
static int  tw(const char* s) { return render::textWidth(s, tscale()); }
static void tplain(int x, int y, const char* s, uint16_t c) {
  render::text(even(x), y, s, c, tscale());
}
// HUD text sits over the world and the sky, so it is ringed, not just shadowed.
static void tshadow(int x, int y, const char* s, uint16_t c) {
  render::textOutline(even(x), y, s, c, tscale());
}
// Right-aligned so the text ends at rx.
static void tright(int rx, int y, const char* s, uint16_t c, bool shadow = true) {
  if (shadow) tshadow(rx - tw(s), y, s, c);
  else        tplain(rx - tw(s), y, s, c);
}

// Drops characters off the end until the text fits in maxW.
static void clipTo(char* s, int maxW) {
  int n = (int)strlen(s);
  while (n > 0 && tw(s) > maxW) s[--n] = 0;
}

#ifdef ARDUINO
static uint32_t freeHeap() { return (uint32_t)esp_get_free_heap_size(); }
#else
static uint32_t freeHeap() { return 0; }   // host and browser: not measured
#endif

// ---- shapes (UI_SPEC 2.2) ---------------------------------------------------

// A see-through R4 (r 4) or R2 (r 2) shape: keep/256 of the light stays.
static void rdim(int x, int y, int w, int h, int keep, int r = 4) {
  if (r >= 4) {
    render::dim(x + 4, y, w - 8, 1, keep);
    render::dim(x + 2, y + 1, w - 4, 1, keep);
    render::dim(x, y + 2, w, h - 4, keep);
    render::dim(x + 2, y + h - 2, w - 4, 1, keep);
    render::dim(x + 4, y + h - 1, w - 8, 1, keep);
  } else {
    render::dim(x + 2, y, w - 4, 1, keep);
    render::dim(x, y + 1, w, h - 2, keep);
    render::dim(x + 2, y + h - 1, w - 4, 1, keep);
  }
}

// The outline of an R4 shape, `rows` deep (2 for a selection frame).
static void frameR4(int x, int y, int w, int h, uint16_t c, int rows) {
  for (int r = 0; r < rows; ++r) {
    const int yy = y + r, hh = h - 2 * r;
    render::rect(x + 4, yy, w - 8, 1, c);
    render::rect(x + 4, yy + hh - 1, w - 8, 1, c);
    render::rect(x + 2, yy + 1, 2, 1, c);
    render::rect(x + w - 4, yy + 1, 2, 1, c);
    render::rect(x + 2, yy + hh - 2, 2, 1, c);
    render::rect(x + w - 4, yy + hh - 2, 2, 1, c);
    render::rect(x, yy + 2, 2, hh - 4, c);
    render::rect(x + w - 2, yy + 2, 2, hh - 4, c);
  }
}

// A picture in 2 x rowh cells: '1'..'4' index pal, anything else is clear.
static void pattern(int x, int y, const char* const* rows, int n,
                    const uint16_t* pal, int rowh) {
  for (int r = 0; r < n; ++r)
    for (int k = 0; rows[r][k]; ++k) {
      const char ch = rows[r][k];
      if (ch >= '1' && ch <= '4') render::rect(x + 2 * k, y + r * rowh, 2, rowh, pal[ch - '1']);
    }
}

// 18 x 16: full and empty differ by lightness, not by hue alone.
static const char* const kHeartRows[8] = {
  ".11...11.", "1221.1221", "123212221", "122222221",
  ".1222221.", "..12221..", "...121...", "....1....",
};
static void heart(int x, int y, bool full) {
  static const uint16_t kFull[3]  = { C_HEART_ED, C_HEART, C_HEART_HI };
  static const uint16_t kEmpty[3] = { C_HEART_MT_ED, C_HEART_MT, C_HEART_MT };
  pattern(x, y, kHeartRows, 8, full ? kFull : kEmpty, 2);
}

// 12 x 12.
static const char* const kCoinRows[6] = {
  ".1111.", "123321", "132241", "122241", "124441", ".1111.",
};
static void coin(int x, int y) {
  static const uint16_t kPal[4] = { C_COIN_ED, C_COIN, C_COIN_HI, C_COIN_SH };
  pattern(x, y, kCoinRows, 6, kPal, 2);
}

// ---- item icons, 24 x 24 ------------------------------------------------------
//
// An n x n art map drawn at 24 x 24 on 2 px columns, each column and row
// taking the texel under its centre. lut[k] is palette entry k, packed; 0 is
// clear. Rows outside the field have no storage and are skipped.
constexpr int ICON = 24;

template <class Texel>
static void artIcon(int x, int y, int n, const uint16_t* lut, Texel texel) {
  for (int r = 0; r < ICON; ++r) {
    if (!render::inField(y + r)) continue;
    const int v = ((2 * r + 1) * n) / (2 * ICON);
    for (int c = 0; c < ICON / 2; ++c) {
      const int u = ((2 * c + 1) * n) / ICON;
      const uint8_t k = texel(v, u);
      if (k) render::rect(x + 2 * c, y + r, 2, 1, lut[k]);
    }
  }
}

static void packPal(const uint8_t (*pal)[3], int n, int mul, uint16_t* lut) {
  for (int k = 0; k < n; ++k) {
    int rgb[3];
    for (int j = 0; j < 3; ++j) {
      const int q = pal[k][j] * mul / 256;
      rgb[j] = q < 0 ? 0 : (q > 255 ? 255 : q);
    }
    lut[k] = pack((uint8_t)rgb[0], (uint8_t)rgb[1], (uint8_t)rgb[2]);
  }
}

static int goodIcon(uint8_t it);   // ADAPTER, below

static bool drawable(uint8_t it) {
  return it < world::B_ITEMS || game::isTool(it) || game::isSpecial(it) ||
         goodIcon(it) >= 0;
}

// Any item on the bar, or a milestone's icon. Anything that is not an item
// (ITEM_NONE) is the coin, which is what the last two milestones are about.
static void itemIcon(int x, int y, uint8_t it, int mul = 256) {
  uint16_t lut[special_art::PAL_N];
  if (it < world::B_ITEMS) {
    // The block's modeled item art, the same picture a drop on the floor
    // shows, rather than its face texture stretched to a square.
    uint16_t blut[sprites::BLOCKITEM_COLOURS];
    packPal(sprites::blockItemPal(it), sprites::BLOCKITEM_COLOURS, mul, blut);
    const uint8_t (*art)[sprites::BLOCKITEM_W] = sprites::blockItemArt(it);
    artIcon(x, y, sprites::BLOCKITEM_W, blut, [art](int v, int u) { return art[v][u]; });
  } else if (game::isTool(it)) {
    const bool sword = game::toolKind(it) == game::TK_SWORD;
    const uint8_t tier = game::toolTier(it);
    packPal(sword ? sprites::kSwordTierPal[tier] : sprites::kPickTierPal[tier],
            special_art::PAL_N, mul, lut);
    const uint8_t (*art)[sprites::PICK_W] = sword ? sprites::kSword[0] : sprites::kPick[0];
    artIcon(x, y, sprites::PICK_W, lut, [art](int v, int u) { return art[v][u]; });
  } else if (game::isSpecial(it)) {
    const uint8_t kind = game::specialKind(it);
    packPal(special_art::kPal[kind], special_art::PAL_N, mul, lut);
    if (special_art::usesPick(kind))
      artIcon(x, y, sprites::PICK_W, lut,
              [](int v, int u) { return sprites::kPick[0][v][u]; });
    else
      artIcon(x, y, special_art::N, lut,
              [kind](int v, int u) { return special_art::texel(kind, v, u); });
  } else if (goodIcon(it) >= 0) {
    const uint8_t icon = (uint8_t)goodIcon(it);
    packPal(special_art::kIconPal[icon], special_art::PAL_N, mul, lut);
    artIcon(x, y, special_art::N, lut,
            [icon](int v, int u) { return special_art::iconTexel(icon, v, u); });
  } else {
    coin(x + 6, y + 6);
  }
}

// ============================================================================
//  ADAPTER (game): everything the HUD reads beyond the plain State fields.
//
//  Bound to the game engineer's stage A API (game.h, game_life.inl).
// ============================================================================

namespace {
struct ChatLine {
  const char* name;   // the speaker, as the game spells it
  const char* text;
  bool        faded;  // the last second: both parts in GRAY
};

struct GameView {
  int      chatN = 0;                    // live lines, oldest first
  ChatLine chat[game::CHAT_LINES];
  bool     quest = false;                // a quest is taken
  const char* questText = "";            // short tracker text
  const char* questGiver = nullptr;      // who gave it, if the text lacks it
  int      questHave = 0, questNeed = 0;
  bool     compass = false;              // a compass is carried
  float    bearing = 0.0f;               // radians to home, positive right
  float    distance = 0.0f;              // cells to home
  const char* target = "Home";          // what the compass points at
  uint32_t milestones = 0;               // bit per milestone reached this run
};
}  // namespace

static void readGame(const game::State& s, GameView& v) {
  v = GameView();
  for (int i = 0; i < game::CHAT_LINES; ++i) {
    const game::ChatLine& c = s.chat[i];
    if (!c.ticks) continue;
    ChatLine& o = v.chat[v.chatN++];
    o.name  = game::villagerName(c.who);
    o.text  = game::chatText(c.line);
    // Live, then the last second faded. CHAT_SHOW is the whole life, so a
    // 7 s CHAT_SHOW gives the spec's 6 s live plus 1 s faded.
    o.faded = c.ticks <= game::TICK_HZ;
  }
  v.quest = game::questActive(s);
  if (v.quest) {
    v.questText  = game::questText(s);
    v.questGiver = game::villagerName(s.questGiver);
    v.questHave  = s.questHave;
    v.questNeed  = s.questNeed;
  }
  v.compass = game::hasCompass(s);
  if (v.compass) {
    v.bearing  = game::homeBearing(s);
    v.distance = game::homeDistance(s);
    v.target   = game::compassTargetName(s);
  }
  v.milestones = s.milestones;
}

static const char* milestoneText(uint8_t m) { return game::milestoneText(m); }

// The picture on a milestone's toast: what it is about. The last one is a
// purchase, which is the coin.
static uint8_t milestoneIcon(uint8_t m) {
  switch (m) {
    case game::ML_FIRST_WOOD:     return world::B_WOOD;
    case game::ML_NIGHT_SURVIVED: return game::ITEM_BED;
    case game::ML_MINED_100:      return game::toolId(game::TK_PICK, game::TT_STONE);
    case game::ML_FIRST_QUEST:    return game::ITEM_BREAD;
    default:                      return game::ITEM_NONE;
  }
}

// The goods share the icon art's order: apple, bread, bed, compass.
static_assert((int)game::GD_COUNT == (int)special_art::ICON_COUNT &&
              (int)game::GD_APPLE == (int)special_art::ICON_APPLE &&
              (int)game::GD_COMPASS == (int)special_art::ICON_COMPASS,
              "goods and their icons are in the same order");
static int goodIcon(uint8_t it) {
  return game::isGood(it) ? (int)game::goodKind(it) : -1;
}

static unsigned countOf(const game::State& s, uint8_t it) {
  return game::itemCount(s, it);
}

static const char* itemName(uint8_t it) {
  if (it < world::B_ITEMS) return world::info(it).name;
  if (game::isTool(it)) return game::toolInfo(game::toolKind(it), game::toolTier(it)).name;
  if (game::isSpecial(it)) return game::specialInfo(game::specialKind(it)).name;
  // The game names no goods yet; these follow its Good order.
  static const char* const kGood[game::GD_COUNT] = { "Apple", "Bread", "Bed", "Compass" };
  const int g = goodIcon(it);
  return g >= 0 ? kGood[g] : "";
}

// ============================================================================
//  Text from the game in sentence case (UI_SPEC 1). Strings written for the
//  new font, with any lowercase in them, are used as they are; the old
//  all-caps ones are lowered, keeping a capital at the start of each sentence,
//  on the word "I" and on the villagers' names.
// ============================================================================
static bool isUp(char c) { return c >= 'A' && c <= 'Z'; }
static bool isLo(char c) { return c >= 'a' && c <= 'z'; }
static bool isAl(char c) { return isUp(c) || isLo(c); }

static bool sameWord(const char* a, int n, const char* b) {
  for (int i = 0; i < n; ++i) {
    char x = a[i], y = b[i];
    if (!y) return false;
    if (isUp(x)) x = (char)(x + 32);
    if (isUp(y)) y = (char)(y + 32);
    if (x != y) return false;
  }
  return b[n] == 0;
}

static const char* sentence(const char* in, char* out, int n) {
  if (!in) return "";
  for (const char* p = in; *p; ++p)
    if (isLo(*p)) return in;
  int i = 0;
  bool start = true;
  for (; in[i] && i < n - 1; ++i) {
    char ch = in[i];
    if (isUp(ch)) {
      if (!start) ch = (char)(ch + 32);
      start = false;
    } else if (ch == '.' || ch == '!' || ch == '?') {
      start = true;
    } else if (ch >= '0' && ch <= '9') {
      start = false;
    }
    out[i] = ch;
  }
  out[i] = 0;
  for (int a = 0; out[a];) {
    if (!isAl(out[a])) { ++a; continue; }
    int b = a;
    while (isAl(out[b])) ++b;
    bool cap = (b - a == 1 && (out[a] == 'i' || out[a] == 'I'));
    for (int k = 0; !cap && k < game::VILLAGERS; ++k)
      cap = sameWord(out + a, b - a, game::villagerName((uint8_t)k));
    if (cap && isLo(out[a])) out[a] = (char)(out[a] - 32);
    a = b;
  }
  return out;
}

// ============================================================================
//  HUD state: what the HUD remembers between frames. hudReset() clears it.
// ============================================================================
namespace {
struct Memory {
  bool     primed = false;        // a frame has been seen since the reset
  uint8_t  lastSel = 0;
  uint8_t  lastGunMat = 0;        // the creation gun's block, to show a change
  uint8_t  lastGunMode = 0;       // and its single, line or wall mode
  uint32_t selAt = 0;             // when the selection last changed
  bool     selShown = false;
  bool     wasHurt = false;
  uint32_t healedAt = 0;
  bool     healShown = false;
  uint32_t seen = 0;              // milestones already queued or shown
  uint8_t  queue[8] = {0};
  int      qHead = 0, qN = 0;
  int      toast = -1;            // the milestone on screen, -1 for none
  uint32_t toastAt = 0, gapUntil = 0;
  uint32_t lastNow = 0;           // the last hud() call, for toast time on screen
  // diagnostics: sums over the window, and what the plate shows
  uint32_t dAt = 0, dN = 0;
  uint64_t dPeriod = 0, dDraw = 0, dWire = 0, dHeap = 0;
  bool     dShown = false;
  uint32_t vPeriod = 0, vDraw = 0, vWire = 0, vHeap = 0;
  uint8_t  vField = 0;
  uint16_t vTail = 0;
};
Memory g_m;
}  // namespace

void countLabel(unsigned n, char* buf, int size) {
  if (n >= 1000) snprintf(buf, (size_t)size, "%uk", n / 1000);
  else           snprintf(buf, (size_t)size, "%u", n);
}

void hudReset() { g_m = Memory(); }

void toastMilestone(uint8_t m) {
  if (g_m.qN >= (int)sizeof(g_m.queue)) return;
  g_m.queue[(g_m.qHead + g_m.qN) % (int)sizeof(g_m.queue)] = m;
  ++g_m.qN;
}

// ---- chat -----------------------------------------------------------------------

namespace {
struct Row {
  char name[24];    // "Mira:" on a line's first row, empty on a wrapped one
  char text[72];
  int  x;           // where the text starts
  bool faded;
};
}  // namespace

// Lays the live lines out as rows, oldest first: "Name:" then the line, a
// line wider than the column wrapped once at a space with the second row
// indented 8 px. Only the newest CHAT_ROWS rows are kept.
static int chatRows(const GameView& v, Row* out) {
  Row rows[game::CHAT_LINES * 2];
  int n = 0;
  for (int i = 0; i < v.chatN; ++i) {
    const ChatLine& c = v.chat[i];
    Row& r = rows[n++];
    char nb[24];
    snprintf(r.name, sizeof r.name, "%s:", sentence(c.name, nb, sizeof nb));
    char tb[72];
    snprintf(r.text, sizeof r.text, "%s", sentence(c.text, tb, sizeof tb));
    r.faded = c.faded;
    r.x = even(8 + tw(r.name) + 10);   // a full space after the colon
    const int room = 8 + CHAT_W - r.x;
    if (tw(r.text) <= room) continue;
    // The longest head that fits and ends at a space.
    int cut = -1;
    for (int k = 0; r.text[k]; ++k) {
      if (r.text[k] != ' ') continue;
      r.text[k] = 0;
      const bool fits = tw(r.text) <= room;
      r.text[k] = ' ';
      if (!fits) break;
      cut = k;
    }
    Row& w = rows[n++];
    w.name[0] = 0;
    w.faded = c.faded;
    w.x = 16;
    if (cut < 0) {          // one long word: cut where it overflows
      w.text[0] = 0;
      clipTo(r.text, room);
      --n;
      continue;
    }
    int j = 0;   // a loop, not snprintf: r and w are rows of one array
    for (const char* p = r.text + cut + 1; *p && j < (int)sizeof w.text - 1; ++p)
      w.text[j++] = *p;
    w.text[j] = 0;
    r.text[cut] = 0;
    clipTo(w.text, 8 + CHAT_W - w.x);
  }
  const int first = n > CHAT_ROWS ? n - CHAT_ROWS : 0;
  for (int i = first; i < n; ++i) out[i - first] = rows[i];
  return n - first;
}

int topClear(const game::State& s) {
  GameView v;
  readGame(s, v);
  Row rows[CHAT_ROWS];
  Logical lu;   // text widths are measured in logical pixels
  const int n = chatRows(v, rows);
  return TOP_Y + (n ? n : 1) * LINE_STEP;
}

static void drawChat(const GameView& v, int* lastRight) {
  Row rows[CHAT_ROWS];
  const int n = chatRows(v, rows);
  *lastRight = 0;
  for (int i = 0; i < n; ++i) {
    const Row& r = rows[i];
    const int y = TOP_Y + i * LINE_STEP;
    if (r.name[0]) tshadow(8, y, r.name, r.faded ? C_GRAY : C_GREEN_GLOW);
    tshadow(r.x, y, r.text, r.faded ? C_GRAY : C_TEXT);
    if (i == 1) *lastRight = r.x + tw(r.text);   // the row beside the quest line
  }
}

// ---- the top right: points, quest, compass ---------------------------------------

static void drawPoints(const game::State& s) {
  char buf[16];
  snprintf(buf, sizeof buf, "%lu", (unsigned long)s.points);
  const int w = tw(buf);
  tright(472, 6, buf, C_TEXT_HI);
  coin(even(472 - w - 16), 7);
}

static void drawQuest(const GameView& v, int chatRight) {
  if (!v.quest) return;
  char count[16];
  const int have = v.questHave < v.questNeed ? v.questHave : v.questNeed;
  snprintf(count, sizeof count, "%d/%d", have, v.questNeed);
  const int cw = tw(count);
  tright(472, 24, count, C_TEXT_HI);
  // The tracker text keeps clear of the chat row beside it.
  const int right = 472 - cw - 8;
  const int left = chatRight ? chatRight + 12 : 8;
  const int room = right - left;
  char tb[48], text[64];
  const char* t = sentence(v.questText, tb, sizeof tb);
  text[0] = 0;
  if (v.questGiver && v.questGiver[0]) {
    char nb[24];
    snprintf(text, sizeof text, "%s for %s", t, sentence(v.questGiver, nb, sizeof nb));
    if (tw(text) > room) text[0] = 0;
  }
  if (!text[0]) {
    snprintf(text, sizeof text, "%s", t);
    clipTo(text, room);
  }
  if (text[0]) tright(right, 24, text, C_GRAY_LT);
}

// A thick line of 4 x 3 dots from (x0, y0) to (x1, y1).
static void dots(float x0, float y0, float x1, float y1) {
  const float dx = x1 - x0, dy = y1 - y0;
  const float len = fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy);
  const int n = (int)(len / 2.0f) + 1;
  for (int i = 0; i <= n; ++i) {
    const float t = (float)i / (float)n;
    const int x = (int)floorf(x0 + dx * t + 0.5f), y = (int)floorf(y0 + dy * t + 0.5f);
    render::rect(even(x) - 2, y - 1, 4, 3, C_TEXT_HI);
  }
}

// The way home in 8 steps of 45 degrees, step 0 straight ahead (up), turning
// clockwise: a shaft and a two-armed head, centred in the dial.
static void compassArrow(int step) {
  static const float kD[8][2] = {
    { 0, -1 }, { 0.7071f, -0.7071f }, { 1, 0 }, { 0.7071f, 0.7071f },
    { 0, 1 }, { -0.7071f, 0.7071f }, { -1, 0 }, { -0.7071f, -0.7071f },
  };
  const float cx = 460.0f, cy = 56.0f;
  const float ux = kD[step][0], uy = kD[step][1];
  const float tx = cx + 7.0f * ux, ty = cy + 7.0f * uy;
  dots(cx - 7.0f * ux, cy - 7.0f * uy, tx, ty);
  // The head: two arms back from the tip, 45 degrees either side.
  const float bx = -ux, by = -uy, c = 0.7071f;
  dots(tx, ty, tx + 5.0f * (bx * c - by * c), ty + 5.0f * (bx * c + by * c));
  dots(tx, ty, tx + 5.0f * (bx * c + by * c), ty + 5.0f * (by * c - bx * c));
}

static void drawCompass(const GameView& v) {
  if (!v.compass) return;
  rdim(448, 44, 24, 24, 96);
  if (v.distance < 1.0f) {
    // Home is this cell: a dot, since no direction is the right one.
    render::rect(456, 53, 8, 6, C_TEXT_HI);
  } else {
    // 45 degree steps, positive to the right (game::homeBearing). Worked
    // example: facing +x with home along +y, the bearing is +pi/2, step 2,
    // and kD[2] = (1, 0) draws the arrow pointing right; -pi/4 is step 7,
    // up and to the left.
    const float step = v.bearing / 0.78539816f;
    int k = (int)floorf(step + 0.5f);
    k = ((k % 8) + 8) % 8;
    compassArrow(k);
  }
  // The target by name, so a mark and home are never told apart by the arrow.
  char buf[24];
  snprintf(buf, sizeof buf, "%s %d m", v.target, (int)floorf(v.distance + 0.5f));
  tright(442, 49, buf, C_GRAY_LT);
}

// The console's keepwalk: time and cells walked, and the laps on a wrapping
// world, under the compass on the right.
static void drawKeepWalk(const game::State& s, const GameView& v) {
  if (!s.keepWalk) return;
  char buf[48];
  game::keepWalkLine(s, buf, sizeof buf);
  tright(472, v.compass ? 74 : 44, buf, C_GRAY_LT);
}

// ---- toasts -------------------------------------------------------------------------

// Longer than any frame: a gap this long is time the HUD was not on screen.
constexpr uint32_t TOAST_HOLD_MS = 250;

static void stepToasts(const GameView& v, uint32_t now, bool shown) {
  // Milestones reached since the last frame go in the queue. A count that
  // went down is a new run: start again from what it has.
  if (!g_m.primed || (v.milestones & g_m.seen) != g_m.seen) g_m.seen = v.milestones;
  const uint32_t fresh = v.milestones & ~g_m.seen;
  for (int m = 0; m < 32; ++m)
    if (fresh & (1u << m)) toastMilestone((uint8_t)m);
  g_m.seen |= fresh;

  // Toast time runs only on frames that show it. Under the console, or across
  // a gap longer than a frame (pause, craft card, the shop), the toast and the
  // gap behind it keep their remaining time instead of running out unseen.
  const uint32_t dt = g_m.primed ? now - g_m.lastNow : 0;
  g_m.lastNow = now;
  if (!shown || console::isOpen() || dt > TOAST_HOLD_MS) {
    g_m.toastAt += dt;
    g_m.gapUntil += dt;
    return;
  }

  if (g_m.toast >= 0 && now - g_m.toastAt >= TOAST_MS) {
    g_m.toast = -1;
    g_m.gapUntil = now + TOAST_GAP_MS;
  }
  if (g_m.toast < 0 && g_m.qN > 0 && (int32_t)(now - g_m.gapUntil) >= 0) {
    g_m.toast = g_m.queue[g_m.qHead];
    g_m.qHead = (g_m.qHead + 1) % (int)sizeof(g_m.queue);
    --g_m.qN;
    g_m.toastAt = now;
  }
}

static void drawToast() {
  if (g_m.toast < 0) return;
  const uint8_t m = (uint8_t)g_m.toast;
  static const char* const kLabel = "Milestone";
  char tb[48];
  char text[48];
  snprintf(text, sizeof text, "%s", sentence(milestoneText(m), tb, sizeof tb));
  clipTo(text, 380);
  const int lw = tw(kLabel), mw = tw(text);
  int w = 44 + (lw > mw ? lw : mw) + 14;
  w += w & 1;
  const int x = even(240 - w / 2);
  rdim(x, 62, w, 44, 72);
  itemIcon(x + 10, 72, milestoneIcon(m));
  tplain(x + 44, 69, kLabel, C_GREEN_GLOW);
  tplain(x + 44, 85, text, C_TEXT_HI);
}

// ---- the bottom: item name, hearts, hotbar ------------------------------------------

static void drawItemName(const game::State& s, uint32_t now) {
  if (!g_m.selShown || now - g_m.selAt >= NAME_MS) return;
  const uint8_t it = s.slot[s.sel];
  if (!drawable(it)) return;
  char nb[40], name[48];
  if (it == game::specialId(game::SI_CREATOR)) {
    // The gun's name carries the block it lays, so minus and plus read back.
    // Its mode too, when it is not one block at a time (drop steps it).
    if (s.gunMode != game::GM_SINGLE)
      snprintf(name, sizeof name, "Creation gun, %s: %s", game::gunModeName(s.gunMode),
               sentence(world::info(s.gunMat).name, nb, sizeof nb));
    else
      snprintf(name, sizeof name, "Creation gun: %s",
               sentence(world::info(s.gunMat).name, nb, sizeof nb));
  } else {
    snprintf(name, sizeof name, "%s", sentence(itemName(it), nb, sizeof nb));
  }
  clipTo(name, NAME_MAX_W);
  tshadow(240 - tw(name) / 2, 242, name, C_TEXT_HI);
}

static void drawHearts(const game::State& s, uint32_t now) {
  const bool hurt = s.hp < s.maxHp;
  if (!hurt && !(g_m.healShown && now - g_m.healedAt < HEALED_MS)) return;
  const int n = s.maxHp > 10 ? 10 : s.maxHp;
  for (int i = 0; i < n; ++i)
    heart(HEART_X + i * HEART_PITCH, HEART_Y, i < s.hp);
  if (s.maxHp > 10 && s.hp > 10) {
    char buf[16];
    snprintf(buf, sizeof buf, "+%d", s.hp - 10);
    tshadow(HEART_X + 10 * HEART_PITCH + 2, 263, buf, C_TEXT_HI);
  }
}

static void drawSlot(const game::State& s, int i) {
  const int sx = BAR_X + i * BAR_PITCH;
  const uint8_t it = s.slot[i];
  const bool has = drawable(it);
  rdim(sx, BAR_Y, BAR_SLOT, BAR_SLOT, has ? 110 : 150);
  if (has) {
    itemIcon(sx + 4, BAR_Y + 4, it);
    if (game::isTool(it)) {
      // How much is left, only once the tool is worn: the length carries it,
      // and a short bar turns YELLOW below a quarter.
      const uint16_t full = game::toolInfo(game::toolKind(it), game::toolTier(it)).durability;
      const uint16_t left = s.dur[i];
      if (full && left < full) {
        render::rect(sx + 4, 309, 24, 2, C_SHADOW);
        const int lit = even((int)((uint32_t)left * 24u / full));
        render::rect(sx + 4, 309, lit, 2, (uint32_t)left * 4u < full ? C_YELLOW : C_GRAY_LT);
      }
    } else if (it == game::specialId(game::SI_CREATOR)) {
      // The block the gun lays, a swatch in a dark frame at the corner.
      const world::BlockInfo& m = world::info(s.gunMat);
      render::rect(sx + 17, BAR_Y + 16, 14, 14, C_SHADOW);
      render::rect(sx + 18, BAR_Y + 18, 12, 10, pack(m.r, m.g, m.b));
      // L or W for the line and wall modes, at the other corner.
      if (s.gunMode != game::GM_SINGLE) {
        const char tag[2] = { game::gunModeName(s.gunMode)[0], 0 };
        tshadow(sx + 3, 296, tag, C_TEXT_HI);
      }
    } else if (game::isSpecial(it)) {
      // The pickaxes share a shape, so each wears its letter as well.
      const char b = special_art::badge(game::specialKind(it));
      if (b) {
        const char tag[2] = { b, 0 };
        tshadow(sx + 22, 296, tag, C_TEXT_HI);
      }
    } else {
      const unsigned n = countOf(s, it);
      if (n > 1) {
        char buf[12];
        countLabel(n, buf, (int)sizeof buf);
        tright(sx + 30, 300, buf, C_TEXT_HI);
      }
    }
  }
  if (i == s.sel) frameR4(sx - 2, BAR_Y - 2, BAR_SLOT + 4, BAR_SLOT + 4, C_TEXT_HI, 2);
}

#include "hud_juice.inl"
#include "hud_ride.inl"

// ---- diagnostics ------------------------------------------------------------------

static void stepDiagnostics(uint32_t now) {
  const render::FrameStats& f = render::frameStats();
  // A period over a second spans a still screen that sent nothing (main.cpp
  // skips present() there), not a frame: left out of the averages.
  if (f.periodUs > 1000000u) return;
  g_m.dPeriod += f.periodUs;
  g_m.dDraw   += f.drawUs;
  g_m.dWire   += f.presentUs;
  g_m.dHeap   += freeHeap();
  ++g_m.dN;
  if (g_m.dShown && now - g_m.dAt < DIAG_MS) return;
  g_m.vPeriod = (uint32_t)(g_m.dPeriod / g_m.dN);
  g_m.vDraw   = (uint32_t)(g_m.dDraw / g_m.dN);
  g_m.vWire   = (uint32_t)(g_m.dWire / g_m.dN);
  g_m.vHeap   = (uint32_t)(g_m.dHeap / g_m.dN);
  // Sampled, not averaged: the field alternates every frame, and read live
  // it would flicker between 0 and 1.
  g_m.vField  = f.field;
  g_m.vTail   = f.tailRows;
  g_m.dPeriod = g_m.dDraw = g_m.dWire = g_m.dHeap = 0;
  g_m.dN = 0;
  g_m.dAt = now;
  g_m.dShown = true;
}

// "--" where this build does not measure (frame times off the board, heap
// on the host and in the browser).
// Values end at x 136, which leaves "touch" and "ready" 10 px apart.
static void diagRow(int k, const char* label, const char* value, uint16_t c) {
  const int y = 150 + 14 * k;
  tplain(12, y, label, C_GRAY);
  tright(136, y, value, c, false);
}

static void drawDiagnostics() {
  rdim(4, 146, 140, 116, 64);
  char v[24];
  uint16_t c = C_TEXT_HI;
  if (g_m.vPeriod) {
    const uint32_t fps10 = (10000000u + g_m.vPeriod / 2) / g_m.vPeriod;
    // Under 24: YELLOW and a "!", so the warning is a shape too.
    const bool slow = fps10 < 240;
    snprintf(v, sizeof v, "%lu.%lu%s", (unsigned long)(fps10 / 10),
             (unsigned long)(fps10 % 10), slow ? "!" : "");
    if (slow) c = C_YELLOW;
  } else {
    snprintf(v, sizeof v, "--");
  }
  diagRow(0, "fps", v, c);
  if (g_m.vDraw) snprintf(v, sizeof v, "%lu ms", (unsigned long)((g_m.vDraw + 500) / 1000));
  else snprintf(v, sizeof v, "--");
  diagRow(1, "draw", v, C_TEXT_HI);
  if (g_m.vWire) snprintf(v, sizeof v, "%lu ms", (unsigned long)((g_m.vWire + 500) / 1000));
  else snprintf(v, sizeof v, "--");
  // How long present() blocked: the wait for the previous field's transfer to
  // finish, not the transfer itself, which runs beside the next frame's drawing.
  diagRow(2, "wait", v, C_TEXT_HI);
  snprintf(v, sizeof v, "%u", (unsigned)g_m.vField);
  diagRow(3, "field", v, C_TEXT_HI);
  snprintf(v, sizeof v, "%u", (unsigned)g_m.vTail);
  diagRow(4, "tail", v, C_TEXT_HI);
  if (g_m.vHeap) snprintf(v, sizeof v, "%lu k", (unsigned long)(g_m.vHeap / 1024));
  else snprintf(v, sizeof v, "--");
  diagRow(5, "heap", v, C_TEXT_HI);
  snprintf(v, sizeof v, "%d", (int)floorf(render::maxDist() + 0.5f));
  diagRow(6, "dist", v, C_TEXT_HI);
  diagRow(7, "touch", hal::touchReady() ? "ready" : "none", C_TEXT_HI);
}

// ---- the HUD ----------------------------------------------------------------------

// The per-frame bookkeeping, drawing nothing: the selection, healed and toast
// timers and the diagnostics sums. shown: the toast is drawn this frame.
static uint32_t stepHud(const game::State& s, GameView& v, bool shown) {
  const uint32_t now = nowMs();
  readGame(s, v);

  // What changed since the last frame. The first frame after a reset has
  // nothing to compare with, so it starts no timer.
  const bool hurt = s.hp < s.maxHp;
  if (g_m.primed) {
    if (s.sel != g_m.lastSel) { g_m.selAt = now; g_m.selShown = true; }
    if ((s.gunMat != g_m.lastGunMat || s.gunMode != g_m.lastGunMode) &&
        s.slot[s.sel] == game::specialId(game::SI_CREATOR)) {
      g_m.selAt = now; g_m.selShown = true;
    }
    if (g_m.wasHurt && !hurt) { g_m.healedAt = now; g_m.healShown = true; }
  }
  stepToasts(v, now, shown);
  g_m.primed = true;
  g_m.lastSel = s.sel;
  g_m.lastGunMat = s.gunMat;
  g_m.lastGunMode = s.gunMode;
  g_m.wasHurt = hurt;

  if (diagnostics()) {
    stepDiagnostics(now);
  } else {
    g_m.dShown = false;
    g_m.dN = 0;
    g_m.dPeriod = g_m.dDraw = g_m.dWire = g_m.dHeap = 0;
  }
  return now;
}

// The shop room's stand under the crosshair (version 4, WORKLIST 20): what it
// is, what it costs and what pressing use does, above the item name. Words and
// the coin carry it; gray only repeats what the words say.
static void drawStandCard(const game::State& s) {
  if (s.standAim < 0 || s.standAim >= game::SHOP_N) return;
  const uint8_t kind = game::shopKind(s.standAim);
  const game::SpecialInfo& info = game::specialInfo(kind);
  const game::BuyResult br = game::buyCheck(s, kind);
  constexpr int X = 120, Y = 176, CW = 240, CH = 56;
  rdim(X, Y, CW, CH, 110);
  itemIcon(X + 10, Y + 16, game::specialId(kind), br == game::BUY_POOR ? 140 : 256);
  char name[40], buf[48];
  snprintf(name, sizeof name, "%s", info.name);
  clipTo(name, CW - 52);
  tshadow(X + 44, Y + 6, name, C_TEXT_HI);
  const char* key = hal::caps().kAct;
  uint16_t col = C_TEXT;
  switch (br) {
    case game::BUY_OK:     snprintf(buf, sizeof buf, "%s to buy", key); break;
    case game::BUY_TAKEN:  snprintf(buf, sizeof buf, "Owned: %s to take", key); break;
    case game::BUY_ON_BAR: snprintf(buf, sizeof buf, "On your bar"); col = C_GRAY; break;
    case game::BUY_POOR:
      snprintf(buf, sizeof buf, "Need %lu more",
               (unsigned long)(info.price - s.points));
      col = C_GRAY;
      break;
    default: buf[0] = 0; break;
  }
  if (br == game::BUY_OK || br == game::BUY_POOR) {
    char pr[16];
    snprintf(pr, sizeof pr, "%lu", (unsigned long)info.price);
    coin(X + 44, Y + 23);
    tshadow(X + 60, Y + 22, pr, br == game::BUY_OK ? C_TEXT_HI : C_GRAY);
  } else {
    tshadow(X + 44, Y + 22, "Owned", C_GRAY_LT);
  }
  clipTo(buf, CW - 52);
  tshadow(X + 44, Y + 38, buf, col);
}

void hud(const game::State& s) {
  Logical lu;
  GameView v;
  const uint32_t now = stepHud(s, v, true);

  // The top band, left out while the console covers it.
  if (!console::isOpen()) {
    int chatRight = 0;
    drawChat(v, &chatRight);
    drawPoints(s);
    drawQuest(v, chatRight);
    drawCompass(v);
    drawKeepWalk(s, v);
    drawToast();
  }

  if (!console::isOpen()) drawMinimap(s);
  drawRide(s);
  drawJuices(s);
  drawHat(s);
  drawItemName(s, now);
  drawStandCard(s);
  drawHearts(s, now);
  for (int i = 0; i < game::SLOT_N; ++i) drawSlot(s, i);

  if (diagnostics()) drawDiagnostics();
}

void hudStep(const game::State& s) {
  Logical lu;
  GameView v;
  stepHud(s, v, false);
}

void hudBar(const game::State& s) {
  Logical lu;
  drawHearts(s, nowMs());
  for (int i = 0; i < game::SLOT_N; ++i) drawSlot(s, i);
}

void crosshair(const game::State& s) {
  // On the aim ray's row, not the middle of the panel: the ray is steeper than
  // the view centre so it meets the ground a few cells ahead. Open in the
  // middle, so the aimed block shows; every arm over a shadow copy.
  Logical lu;
  const int cy = raycast::crosshairRow();
  static const int8_t kArm[4][4] = {
    { -10, 0, 6, 1 }, { 6, 0, 6, 1 }, { 0, -9, 2, 6 }, { 0, 4, 2, 6 },
  };
  for (int k = 0; k < 4; ++k)
    render::rect(240 + kArm[k][0] + 2, cy + kArm[k][1] + 1, kArm[k][2], kArm[k][3], C_SHADOW);
  for (int k = 0; k < 4; ++k)
    render::rect(240 + kArm[k][0], cy + kArm[k][1], kArm[k][2], kArm[k][3], C_TEXT_HI);

  if (s.aimDamage) {
    // Length carries the progress.
    rdim(224, cy + 14, 34, 4, 64, 2);
    render::rect(224, cy + 14, even(34 * (int)s.aimDamage / 255), 4, C_TEXT_HI);
  }
}

#include "worldmap.inl"

}  // namespace ui
