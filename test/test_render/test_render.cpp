// Golden-image tests for everything that draws.
//
// Each scene is a fixed seed and a fixed list of inputs, drawn on the host
// through the same render and ui code the board runs, in the board's storage
// model (render.h): both fields of the picture are drawn from the same state
// and composed into the 480x320 panel image, each stored pixel doubled across.
// That image is hashed and compared against golden.h, so a refactor that moves
// a pixel fails here before it reaches the panel. present() is checked as
// well: a fake panel takes the windows and pixels it is sent, and must end up
// holding exactly the composed picture after the two fields.
//
//   pio test -e native-render
//   DW_RECORD=1   prints the hashes as a golden.h body instead of comparing
//   DW_DUMP=dir   writes each scene as a PNG of what the panel would show
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include <chrono>
#include <vector>

#include "console.h"
#include "game.h"
#include "hal/hal.h"
#include "hud.h"
#include "raycast.h"
#include "render.h"
#include "render/governor.h"
#include "scene.h"
#include "ui.h"
#include "world.h"

#include "golden.h"

size_t g_hostHeapLimit = 0;

namespace hal {
static const Caps kCaps = {
  "\x1B\x1A", "\x18\x19", "W", "A", "ENTER", "ESC", "TAB", "Q", "E S", "ENTER", "SPACE",
  "F", "Z", "SHIFT",
};
const Caps& caps() { return kCaps; }
const char* boardName() { return "Cardputer ADV"; }
bool touchReady() { return false; }
bool canPickFiles() { return false; }
void pickPictures() {}
int  pictureCount() { return 0; }
void pickMusic() {}
int  musicCount() { return 0; }
void musicOff() {}
bool ownMusicOn() { return false; }
}  // namespace hal

void setUp(void) {}
void tearDown(void) {}

// ---- a panel that remembers what it was sent --------------------------------
//
// The hal::panel* calls frame.cpp makes, landing in memory. A window outside
// the panel, or pixels past the end of one, fail the test that caused them.

// mem is every pixel as 565 in the panel's byte order, whichever depth sent it,
// so a dump shows what the glass would; at 12 bits code holds the exact
// 4-4-4 value as 0xRGB, and depth says which one wrote each pixel.
struct FakePanel {
  std::vector<uint16_t> mem, code;
  std::vector<uint8_t>  depth;
  int x0 = 0, y0 = 0, x1 = -1, y1 = -1, cx = 0, cy = 0;
  int bits = 16;
  uint64_t windows = 0, pixels = 0, bytes = 0, overruns = 0;
  FakePanel() : mem((size_t)render::OUT_W * render::OUT_H, 0),
                code(mem.size(), 0), depth(mem.size(), 0) {}
  bool put(uint16_t swapped, uint16_t c12, uint8_t d) {
    if (cy > y1) { ++overruns; return false; }
    const size_t i = (size_t)cy * render::OUT_W + cx;
    mem[i] = swapped; code[i] = c12; depth[i] = d;
    if (++cx > x1) { cx = x0; ++cy; }
    ++pixels;
    return true;
  }
};
static FakePanel* s_panel = nullptr;

namespace hal {
void panelOpen() {}
void panelWindow(int x, int y, int w, int h) {
  FakePanel& p = *s_panel;
  if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > render::OUT_W || y + h > render::OUT_H)
    ++p.overruns;
  p.x0 = x; p.y0 = y; p.x1 = x + w - 1; p.y1 = y + h - 1;
  p.cx = x; p.cy = y;
  ++p.windows;
}
void panelWrite(const uint16_t* px, uint32_t n) {
  FakePanel& p = *s_panel;
  if (p.bits != 16) ++p.overruns;          // 16-bit pixels into a 12-bit panel
  p.bytes += (uint64_t)n * 2;
  for (uint32_t i = 0; i < n; ++i)
    if (!p.put(px[i], 0, 16)) break;
}
void panelDepth(int bits) { s_panel->bits = bits; }
// Two pixels in three bytes: R1 G1 | B1 R2 | G2 B2, a nibble each.
static uint16_t from444(int r, int g, int b) {
  const uint16_t v = (uint16_t)(((r * 31 / 15) << 11) | ((g * 63 / 15) << 5) | (b * 31 / 15));
  return (uint16_t)((v >> 8) | (v << 8));
}
void panelWriteBytes(const uint8_t* d, uint32_t n) {
  FakePanel& p = *s_panel;
  if (p.bits != 12 || n % 3) ++p.overruns;
  p.bytes += n;
  for (uint32_t i = 0; i + 2 < n; i += 3) {
    const int r1 = d[i] >> 4, g1 = d[i] & 15, b1 = d[i + 1] >> 4;
    const int r2 = d[i + 1] & 15, g2 = d[i + 2] >> 4, b2 = d[i + 2] & 15;
    if (!p.put(from444(r1, g1, b1), (uint16_t)((r1 << 8) | (g1 << 4) | b1), 12)) break;
    if (!p.put(from444(r2, g2, b2), (uint16_t)((r2 << 8) | (g2 << 4) | b2), 12)) break;
  }
}
bool     panelBusy() { return false; }
void     panelWait() {}
uint32_t panelHz()   { return 40000000; }
}  // namespace hal

static game::State s_g;

static void bringUp() {
  static bool up = false;
  if (up) return;
  up = true;
  TEST_ASSERT_TRUE(render::reserve());
  s_panel = new FakePanel();
  raycast::init();
  render::startTasks();
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
}

// ---- both fields of one picture -----------------------------------------------
//
// The board draws one field a frame. A scene is one picture: its setup runs
// once, then fields() draws it from that same state for field 0 and field 1,
// nothing advancing in between, and composes the panel image: stored row r of
// field f is panel row (r << YSHIFT) + f, each stored pixel XSTEP wide. With
// s_present set, each field also goes to the fake panel, as on the board.
static std::vector<uint16_t> s_comp((size_t)render::OUT_W * render::OUT_H, 0);
static bool s_present = false;

static void composeField(int f) {
  const uint16_t* fb = render::buildBuffer();
  for (int r = 0; r < render::FB_ROWS; ++r) {
    const int y = (r << render::YSHIFT) + (render::YSHIFT ? f : 0);
    const uint16_t* src = fb + (size_t)r * render::FB_W;
    uint16_t* dst = s_comp.data() + (size_t)y * render::OUT_W;
    for (int x = 0; x < render::OUT_W; ++x) dst[x] = src[x >> render::XSHIFT];
  }
}

template <class F> static void fields(F body) {
  for (int f = 0; f < (render::YSHIFT ? 2 : 1); ++f) {
    render::setField(f);
    body();
    composeField(f);
    if (s_present) render::present();
  }
  render::setField(0);
}

// Fills the fake panel with a colour nothing draws, so a row that was not sent
// cannot pass for an old copy of itself.
static void scribble() {
  for (size_t i = 0; i < s_panel->mem.size(); ++i) {
    s_panel->mem[i] = 0x5AA5;
    s_panel->depth[i] = 0;
  }
}

// Every panel pixel against the composed picture, sent at 16 bits.
static int panelMismatch(const char* what) {
  for (int y = 0; y < render::OUT_H; ++y)
    for (int x = 0; x < render::OUT_W; ++x) {
      const size_t i = (size_t)y * render::OUT_W + x;
      if (s_panel->depth[i] != 16 || s_panel->mem[i] != s_comp[i]) {
        printf("%s: panel (%d,%d) differs\n", what, x, y);
        return 1;
      }
    }
  return 0;
}

// ---- the frame, as the app draws it -----------------------------------------

static void drawScene(const game::State& s) { scene::draw(s); }

static void playFrame(const game::State& s) {
  drawScene(s);
  ui::crosshair(s);
  ui::hud(s);
}

// One tick a frame, the way the bench drives it, so a scene is the same
// simulated moment however fast the host is.
static void run(game::State& s, int frames, const game::Input& in) {
  for (int i = 0; i < frames; ++i) {
    game::tick(s, in);
    for (int k = 0; k < s.sparkN; ++k) render::emit(s.sparks[k]);
    s.sparkN = 0;
    render::stepParticles();
  }
}

static void fresh(uint32_t seed) {
  render::clearParticles();
  game::begin(s_g, seed);
  ui::hudReset();   // a new run: no toasts, timers or averages carried over
}

static void noon(game::State& s) {
  s.phase = game::PH_DAY;
  s.phaseTick = game::DAY_TICKS / 3;
  for (int i = 0; i < game::MAX_MOBS; ++i) s.mobs[i].alive = false;
}

// 'm' in devtools.cpp: a yard cleared and one of each mob posed in it.
static void poseMobs(game::State& s) {
  const int px = (int)s.cam.px, py = (int)s.cam.py;
  for (int y = py - 12; y <= py + 12; ++y)
    for (int x = px - 12; x <= px + 12; ++x) {
      if (world::isBorder(x, y)) continue;
      uint8_t dm, db;
      while (world::height(x, y) > world::GROUND) world::mineTop(x, y, 100000, dm, db);
      while (world::height(x, y) < world::GROUND) world::place(x, y, world::B_DIRT);
    }
  for (int k = 0; k < game::MOB_COUNT; ++k) {
    game::Mob& m = s.mobs[k];
    m = game::Mob{};
    m.alive = true;
    m.kind = (uint8_t)k;
    m.hp = 20;
    m.x = s.cam.px + s.cam.dx * 7.0f - s.cam.dy * (float)(k - 1) * 2.2f;
    m.y = s.cam.py + s.cam.dy * 7.0f + s.cam.dx * (float)(k - 1) * 2.2f;
    m.bestDist = 99.0f;
    static const int8_t kPose[3][2] = { { -1, 0 }, { 0, 1 }, { 1, 0 } };
    const float fwd = kPose[k % 3][0], side = kPose[k % 3][1];
    const float wx = s.cam.dx * fwd - s.cam.dy * side;
    const float wy = s.cam.dy * fwd + s.cam.dx * side;
    m.hx = (int8_t)(wx * 127.0f);
    m.hy = (int8_t)(wy * 127.0f);
    m.state = game::MS_WANDER;
    m.repos = 255;
    m.memX = (uint8_t)(m.x + wx * 5.0f);
    m.memY = (uint8_t)(m.y + wy * 5.0f);
  }
}

// 't' in devtools.cpp: a stone bridge across the view.
static void buildBridge(game::State& s) {
  const int cx = (int)s.cam.px, cy = (int)s.cam.py;
  const int by = cy - 15;
  for (int x = cx - 8; x <= cx + 8; ++x)
    for (int y = by - 1; y <= by + 1; ++y) {
      while (world::height(x, y) > world::GROUND) { uint8_t m, b2; world::mineTop(x, y, 100000, m, b2); }
      while (world::height(x, y) < world::GROUND) world::place(x, y, world::B_DIRT);
    }
  for (int x = cx - 8; x <= cx + 8; ++x) {
    const bool pier = (x == cx - 8 || x == cx + 8);
    for (int y = by - 1; y <= by + 1; ++y) {
      if (pier) { for (int k = 0; k < 4; ++k) world::place(x, y, world::B_STONE); }
      else world::devSlab(x, y, world::GROUND + 3, world::GROUND + 4, world::B_STONE);
    }
  }
  s.angle = -1.5708f;
  raycast::setAngle(s.cam, s.angle);
}

static void giveTool(game::State& s, uint8_t kind) {
  const uint8_t item = game::toolId(kind, game::TT_IRON);
  s.slot[0] = item;
  s.dur[0] = game::toolInfo(kind, game::TT_IRON).durability;
  s.sel = 0;
}

static void stockCraft(game::State& s) {
  s.inv[world::B_PLANK] = 6;
  s.inv[world::B_STONE] = 8;
  s.inv[world::B_WOOD]  = 4;
  s.inv[world::B_COAL]  = 3;
  s.inv[world::B_IRON]  = 2;
  for (uint8_t m = 0; m < world::B_COUNT; ++m) {
    if (!s.inv[m]) continue;
    bool shown = false;
    for (int i = 0; i < game::SLOT_N; ++i) if (s.slot[i] == m) shown = true;
    if (shown) continue;
    for (int i = 0; i < game::SLOT_N; ++i)
      if (s.slot[i] == game::SLOT_EMPTY) { s.slot[i] = m; break; }
  }
}

// ---- scenes -----------------------------------------------------------------

constexpr uint32_t SEED_A = 0xCA2DC4A7u;
constexpr uint32_t SEED_B = 4242u;
constexpr uint32_t SEED_C = 0x5EEDF00Du;

static void sceneSpawn() {
  fresh(SEED_A); noon(s_g); run(s_g, 1, {});
  fields([] { playFrame(s_g); });
}

static void sceneWalk() {
  fresh(SEED_A); noon(s_g);
  game::Input in; in.fwd = true; in.right = true;
  run(s_g, 150, in);
  fields([] { playFrame(s_g); });
}

static void sceneMine() {
  fresh(SEED_B); noon(s_g);
  game::Input dn; dn.lookDown = true;
  run(s_g, 20, dn);
  game::Input in; in.act = true;
  run(s_g, 70, in);
  fields([] { playFrame(s_g); });
}

static void sceneSky() {
  fresh(SEED_B); noon(s_g);
  game::Input up; up.lookUp = true; up.left = true;
  run(s_g, 60, up);
  fields([] { playFrame(s_g); });
}

static void sceneNightMobs() {
  fresh(SEED_C); noon(s_g);
  poseMobs(s_g);
  s_g.phase = game::PH_NIGHT;
  s_g.phaseTick = game::NIGHT_TICKS / 4;
  s_g.maxHp = s_g.hp = 30000;
  run(s_g, 30, {});
  fields([] { playFrame(s_g); });
}

static void sceneDusk() {
  fresh(SEED_C); noon(s_g);
  s_g.phaseTick = game::DAY_TICKS - 200;
  game::Input in; in.left = true;
  run(s_g, 40, in);
  fields([] { playFrame(s_g); });
}

static void sceneBridge() {
  fresh(SEED_A); noon(s_g);
  buildBridge(s_g);
  run(s_g, 2, {});
  fields([] { playFrame(s_g); });
}

static void sceneSword() {
  fresh(SEED_B); noon(s_g);
  giveTool(s_g, game::TK_SWORD);
  game::Input in; in.act = true;
  run(s_g, 7, in);
  fields([] { playFrame(s_g); });
}

static void sceneHurt() {
  fresh(SEED_C); noon(s_g);
  s_g.hp = 3;
  s_g.hurtFlash = 20;
  s_g.shake = 6;
  run(s_g, 1, {});
  fields([] { playFrame(s_g); });
}

static void sceneDrops() {
  fresh(SEED_A); noon(s_g);
  stockCraft(s_g);
  s_g.sel = 1;
  game::Input in; in.drop = true;
  run(s_g, 40, in);
  run(s_g, 30, {});
  fields([] { playFrame(s_g); });
}

static void sceneTitle() {
  ui::setSplashIndex(3);
  fields([] { ui::title("CARDPUTER ADV 3.5 ST7796", 7, 0); });
}

static void sceneCraft() {
  fresh(SEED_A); noon(s_g);
  stockCraft(s_g);
  game::fillGrid(s_g, game::R_PICK_STONE);
  s_g.gridSel = game::GRID_FOCUS_OUT;
  fields([] {
    drawScene(s_g);
    ui::hud(s_g);
    ui::craftCard(s_g, "ENTER OK   ESC BACK");
  });
}

static void sceneRecipes() {
  fresh(SEED_A); noon(s_g);
  stockCraft(s_g);
  fields([] {
    drawScene(s_g);
    ui::hud(s_g);
    ui::recipeBook(s_g, 4, "ENTER OK   ESC BACK");
  });
}

static void scenePause() {
  fresh(SEED_B); noon(s_g);
  static ui::MenuItem items[6];
  items[0] = ui::MenuItem{ "Resume", nullptr, true, nullptr };
  items[1] = ui::MenuItem{ "Controls", nullptr, true, nullptr };
  items[2] = ui::MenuItem{ "Sound", nullptr, true, "On" };
  items[3] = ui::MenuItem{ "Diagnostics", nullptr, true, "Off" };
  items[4] = ui::MenuItem{ "New world", nullptr, true, nullptr };
  items[5] = ui::MenuItem{ "Quit to title", nullptr, true, nullptr };
  static ui::Menu menu;
  menu.open("Paused", items, 6);
  menu.move(1);
  fields([] {
    drawScene(s_g);   // the app draws no HUD under the pause card
    menu.draw("\x18\x19 MOVE  ENTER OK  ESC BACK");
  });
}

static void sceneControls() {
  fields([] {
    render::fill(0);
    ui::controlsCard("ENTER OK   ESC BACK");
  });
}

static void sceneDead() {
  fresh(SEED_C); noon(s_g);
  s_g.night = 4;
  s_g.dead = true;
  fields([] {
    drawScene(s_g);
    ui::deathCard(s_g, 9, true);
  });
}

// ---- HUD scenes (UI_SPEC 5 and 7) -------------------------------------------

// A full bar: a worn pick (under a quarter left), stacks, the goods and a
// shop pickaxe with its badge. The compass is the one good that changes the
// HUD, so it is on the bar only when asked for.
static void stockBar(game::State& s, bool compass) {
  s.slot[0] = game::toolId(game::TK_PICK, game::TT_STONE);
  s.dur[0] = game::toolInfo(game::TK_PICK, game::TT_STONE).durability / 5;
  s.slot[1] = world::B_PLANK; s.inv[world::B_PLANK] = 12;
  s.slot[2] = world::B_STONE; s.inv[world::B_STONE] = 37;
  s.slot[3] = world::B_DIRT;  s.inv[world::B_DIRT]  = 64;
  s.slot[4] = game::ITEM_APPLE; s.goods[game::GD_APPLE] = 3;
  s.slot[5] = game::ITEM_BREAD; s.goods[game::GD_BREAD] = 2;
  s.slot[6] = game::ITEM_BED;   s.goods[game::GD_BED]   = 1;
  s.slot[7] = compass ? game::ITEM_COMPASS : game::SLOT_EMPTY;
  s.goods[game::GD_COMPASS] = compass ? 1 : 0;
  s.slot[8] = game::specialId(game::SI_XL_PICK);
  s.points = 148;
}

// Hurt, the full bar, and the item name: the selection moved a moment ago.
static void sceneHudHurt() {
  fresh(SEED_A); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, false);
  s_g.hp = 6;
  s_g.sel = 0;
  ui::hud(s_g);            // a frame with slot 0, so the move below is news
  s_g.sel = 2;
  fields([] { playFrame(s_g); });
}

// Three villagers talking, the oldest in its faded last second, one line
// long enough to wrap.
static void sceneHudChat() {
  fresh(SEED_A); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, false);
  const int n = game::chatLineCount();
  int longest = 0;
  for (int i = 1; i < n; ++i)
    if (strlen(game::chatText((uint8_t)i)) > strlen(game::chatText((uint8_t)longest))) longest = i;
  s_g.chat[0] = game::ChatLine{ 0, 0, (uint16_t)(game::TICK_HZ / 2) };
  s_g.chat[1] = game::ChatLine{ 1, (uint8_t)(n > 1 ? 1 : 0), (uint16_t)game::CHAT_SHOW };
  s_g.chat[2] = game::ChatLine{ 2, (uint8_t)longest, (uint16_t)game::CHAT_SHOW };
  fields([] { playFrame(s_g); });
}

// A milestone toast, and the mining bar under the crosshair.
static void sceneHudToast() {
  fresh(SEED_B); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, false);
  s_g.aimDamage = 150;
  ui::toastMilestone(2);
  fields([] { playFrame(s_g); });
}

// The diagnostics plate, over a hurt HUD so it is seen clear of the hearts.
static void sceneHudDiag() {
  fresh(SEED_C); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, false);
  s_g.hp = 7;
  ui::setDiagnostics(true);
  fields([] { playFrame(s_g); });
  ui::setDiagnostics(false);
}

// Everything on at once, as 11-hud.png: a quest, the compass, chat, a toast,
// hurt, the mining bar.
static void sceneHudQuest() {
  fresh(SEED_A); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, true);
  s_g.quest = 0;                      // Bram's first: gather wood
  s_g.questGiver = 0;
  s_g.questHave = 2;
  s_g.questNeed = game::questInfo(0).need;
  s_g.chat[0] = game::ChatLine{ 0, game::questInfo(0).offerLine, (uint16_t)game::CHAT_SHOW };
  s_g.hp = 6;
  s_g.aimDamage = 90;
  ui::toastMilestone(game::ML_FIRST_WOOD);
  fields([] { playFrame(s_g); });
}

// The compass at night, turned so home is behind and to the left, and a
// finished quest waiting to be handed in.
static void sceneHudCompass() {
  fresh(SEED_C); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, true);
  TEST_ASSERT_TRUE(game::teleport(s_g, s_g.cam.px + 14.0f, s_g.cam.py + 21.0f));
  s_g.angle += 2.4f;
  raycast::setAngle(s_g.cam, s_g.angle);
  s_g.quest = 1;
  s_g.questGiver = 0;
  s_g.questNeed = game::questInfo(1).need;
  s_g.questHave = s_g.questNeed;
  s_g.phase = game::PH_NIGHT;
  s_g.phaseTick = game::NIGHT_TICKS / 4;
  fields([] { playFrame(s_g); });
}

// The console open (its own overlay is not drawn here): the chat, points,
// quest, compass and toast make way; hotbar, hearts, crosshair and the
// diagnostics plate stay.
static void sceneHudConsole() {
  sceneHudQuest();               // the same state, every element on...
  console::open();               // ...with the console over the top band
  ui::setDiagnostics(true);
  fields([] {
    playFrame(s_g);
    console::drawOverlay();
  });
  ui::setDiagnostics(false);
  console::close();
}

// The mod console open over play (UI_SPEC 6): an echo, a reply, a wrapped
// error, a Tab listing, and a line being typed with the caret mid-word.
static void sceneConsole() {
  fresh(SEED_A); noon(s_g);
  console::init();
  console::setGame(&s_g);
  console::open();
  auto line = [](const char* t) {
    while (*t) console::feedChar(*t++);
    console::feedKey(console::Key::Enter);
  };
  line("give stone 5");
  line("spawn dragon");
  line("time dusk");
  for (const char* t = "give sto"; *t; ++t) console::feedChar(*t);
  console::feedKey(console::Key::Tab);
  console::feedKey(console::Key::Left);
  fields([] {
    playFrame(s_g);
    console::drawOverlay();
  });
  console::close();
  console::setGame(nullptr);
}

// The console as a first-time player meets it: the empty log's hint, the
// empty line's hint and the caret bar, at night.
static void sceneConsoleNew() {
  fresh(SEED_B); noon(s_g);
  s_g.phase = game::PH_NIGHT;
  console::init();
  console::open();
  fields([] {
    playFrame(s_g);
    console::drawOverlay();
  });
  console::close();
}

// The screens around a run (UI_SPEC 4.1 to 4.5): boot at full light, loading
// part way, credits.
static void sceneBoot() {
  fields([] { ui::boot("Cardputer ADV", 256); });
}

static void sceneLoading() {
  fields([] { ui::loading(62, nullptr, 2); });   // the generator gives no stage
}

static void sceneCredits() {
  fields([] { ui::credits(); });
}

// One item in the hand at rest, the world behind it at noon: the hand and the
// item it holds, for checking how they line up. A gun is caught mid shot, its
// beam landing on the ground ahead.
static void holdItem(uint8_t item, bool firing) {
  fresh(SEED_A); noon(s_g);
  s_g.slot[0] = item;
  if (game::isTool(item)) s_g.dur[0] = 100;
  if (item < world::B_COUNT) s_g.inv[item] = 20;
  if (game::isGood(item)) s_g.goods[game::goodKind(item)] = 2;
  s_g.sel = 0;
  run(s_g, 1, {});
  if (firing) {
    const raycast::Camera& c = s_g.cam;
    s_g.beamKind  = game::specialKind(item);
    s_g.beamTicks = game::BEAM_TICKS;
    s_g.beamX = c.px + c.dx * 6.0f + c.planeX * 0.8f;
    s_g.beamY = c.py + c.dy * 6.0f + c.planeY * 0.8f;
    s_g.beamZ = c.z - raycast::EYE;
  }
  fields([] { playFrame(s_g); });
}
static void sceneHeldPick()    { holdItem(game::toolId(game::TK_PICK, game::TT_IRON), false); }
static void sceneHeldBlock()   { holdItem(world::B_PLANK, false); }
static void sceneHeldTorch()   { holdItem(world::B_TORCH, false); }
static void sceneHeldCreator() { holdItem(game::specialId(game::SI_CREATOR), true); }
static void sceneHeldEraser()  { holdItem(game::specialId(game::SI_ERASER), true); }
static void sceneHeldBread()   { holdItem(game::ITEM_BREAD, false); }
static void sceneHeldXlPick()  { holdItem(game::specialId(game::SI_XL_PICK), false); }

struct Scene { const char* name; void (*draw)(); };
// The four goods lying on the grass ahead, drawn as their item icons (they
// were grass cubes before 2026-12-01). Placed straight into the drop list: no
// game path drops all four at once.
static void sceneGoods() {
  fresh(SEED_A); noon(s_g);
  const raycast::Camera& c = s_g.cam;
  for (int i = 0; i < 4; ++i) {
    game::Drop& d = s_g.drops[i];
    d = game::Drop{};
    const float along = 1.8f + 0.3f * (float)i, side = -0.75f + 0.5f * (float)i;
    d.x = c.px + c.dx * along + c.planeX * side;
    d.y = c.py + c.dy * along + c.planeY * side;
    d.z = c.z - raycast::EYE;
    d.item = (uint8_t)(game::GOOD_BASE + i);
    d.count = 1;
    d.life = 600;
    d.arm = 255;
    d.alive = true;
    d.rest = true;
  }
  // The apple in hand, drawn as its icon, so a held good is in the picture.
  s_g.slot[0] = game::ITEM_APPLE;
  s_g.goods[game::GD_APPLE] = 2;
  s_g.sel = 0;
  fields([] { playFrame(s_g); });
}

static const Scene kScenes[] = {
  { "spawn",    sceneSpawn },
  { "walk",     sceneWalk },
  { "mine",     sceneMine },
  { "sky",      sceneSky },
  { "night",    sceneNightMobs },
  { "dusk",     sceneDusk },
  { "bridge",   sceneBridge },
  { "sword",    sceneSword },
  { "hurt",     sceneHurt },
  { "drops",    sceneDrops },
  { "title",    sceneTitle },
  { "craft",    sceneCraft },
  { "recipes",  sceneRecipes },
  { "pause",    scenePause },
  { "controls", sceneControls },
  { "dead",     sceneDead },
  { "goods",    sceneGoods },
  { "hud-hurt",  sceneHudHurt },
  { "hud-chat",  sceneHudChat },
  { "hud-toast", sceneHudToast },
  { "hud-diag",  sceneHudDiag },
  { "hud-quest", sceneHudQuest },
  { "hud-compass", sceneHudCompass },
  { "hud-console", sceneHudConsole },
  { "console",  sceneConsole },
  { "console-new", sceneConsoleNew },
  { "boot",     sceneBoot },
  { "loading",  sceneLoading },
  { "credits",  sceneCredits },
  { "held-pick",    sceneHeldPick },
  { "held-block",   sceneHeldBlock },
  { "held-torch",   sceneHeldTorch },
  { "held-creator", sceneHeldCreator },
  { "held-eraser",  sceneHeldEraser },
  { "held-bread",   sceneHeldBread },
  { "held-xlpick",  sceneHeldXlPick },
};
constexpr int SCENE_N = (int)(sizeof(kScenes) / sizeof(kScenes[0]));

// ---- hashing and pictures ---------------------------------------------------

static uint64_t fnv(const void* p, size_t n) {
  const uint8_t* b = (const uint8_t*)p;
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
  return h;
}

static uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
  c = ~c;
  for (size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

// Stored-block PNG: no compression, so no zlib, and it is only ever a test
// artefact written where the caller asked.
static void writePng(const char* path, const uint16_t* swapped, int w, int h) {
  std::vector<uint8_t> raw;
  raw.reserve((size_t)h * (w * 3 + 1));
  for (int y = 0; y < h; ++y) {
    raw.push_back(0);
    for (int x = 0; x < w; ++x) {
      const uint16_t sw = swapped[(size_t)y * w + x];
      const uint16_t v = (uint16_t)((sw >> 8) | (sw << 8));
      const int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
      raw.push_back((uint8_t)((r << 3) | (r >> 2)));
      raw.push_back((uint8_t)((g << 2) | (g >> 4)));
      raw.push_back((uint8_t)((b << 3) | (b >> 2)));
    }
  }
  std::vector<uint8_t> z = { 0x78, 0x01 };
  uint32_t a = 1, bsum = 0;
  for (uint8_t c : raw) { a = (a + c) % 65521; bsum = (bsum + a) % 65521; }
  for (size_t off = 0; off < raw.size();) {
    const size_t n = raw.size() - off > 65535 ? 65535 : raw.size() - off;
    z.push_back(off + n == raw.size() ? 1 : 0);
    z.push_back((uint8_t)(n & 0xFF)); z.push_back((uint8_t)(n >> 8));
    z.push_back((uint8_t)(~n & 0xFF)); z.push_back((uint8_t)((~n >> 8) & 0xFF));
    z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
    off += n;
  }
  const uint32_t adler = (bsum << 16) | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back((uint8_t)(adler >> s));

  FILE* f = fopen(path, "wb");
  if (!f) return;
  auto be32 = [&](uint32_t v) { uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v }; fwrite(b, 1, 4, f); };
  auto chunk = [&](const char* tag, const std::vector<uint8_t>& d) {
    be32((uint32_t)d.size());
    std::vector<uint8_t> td(tag, tag + 4);
    td.insert(td.end(), d.begin(), d.end());
    fwrite(td.data(), 1, td.size(), f);
    be32(crc32(td.data(), td.size()));
  };
  static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
  fwrite(sig, 1, 8, f);
  std::vector<uint8_t> ihdr = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                                (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
                                8, 2, 0, 0, 0 };
  chunk("IHDR", ihdr);
  chunk("IDAT", z);
  chunk("IEND", {});
  fclose(f);
}

// ---- tests ------------------------------------------------------------------

// The model's own arithmetic: which rows a field stores, where a logical
// column lands, and that beginFrame alternates the field.
static void test_framebuffer_model(void) {
  bringUp();
  TEST_ASSERT_EQUAL_INT(480, render::W);
  TEST_ASSERT_EQUAL_INT(320, render::H);
  TEST_ASSERT_EQUAL_INT(render::W >> render::XSHIFT, render::FB_W);
  TEST_ASSERT_EQUAL_INT(render::H >> render::YSHIFT, render::FB_ROWS);
  const uint16_t* fb = render::buildBuffer();
  render::setField(0);
  TEST_ASSERT_TRUE(render::rowPtr(0) == fb);
  TEST_ASSERT_TRUE(render::rowPtr(2 * render::RSTEP) == fb + 2 * render::FB_W);
  TEST_ASSERT_EQUAL_INT(render::W - 1, (render::colOf(render::W - 1) << render::XSHIFT)
                                       + (render::XSHIFT ? 1 : 0));
  if (render::YSHIFT) {
    TEST_ASSERT_TRUE(render::rowPtr(1) == nullptr);
    TEST_ASSERT_EQUAL_INT(2, render::fieldStart(1));
    render::setField(1);
    TEST_ASSERT_TRUE(render::rowPtr(0) == nullptr);
    TEST_ASSERT_TRUE(render::rowPtr(1) == fb);
    TEST_ASSERT_TRUE(render::rowPtr(render::H - 1) == fb + (render::FB_ROWS - 1) * render::FB_W);
    TEST_ASSERT_EQUAL_INT(1, render::fieldStart(0));
    render::beginFrame();
    TEST_ASSERT_EQUAL_INT(0, render::field());
    render::beginFrame();
    TEST_ASSERT_EQUAL_INT(1, render::field());
  }
  render::setField(0);
  // The walker's far stop: the ceiling without a governor (17 with one, where
  // the governor starts), clamped either way.
  const float stop0 = DW_GOVERNOR ? raycast::MAX_DIST : raycast::MAX_DIST_CEIL;
  TEST_ASSERT_FLOAT_WITHIN(0.001f, stop0, render::maxDist());
  render::setMaxDist(1000.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, raycast::MAX_DIST_CAP, render::maxDist());
  render::setMaxDist(0.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f, render::maxDist());
  render::setMaxDist(stop0);
}

static void test_scenes_match_golden(void) {
  bringUp();
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
  const bool record = getenv("DW_RECORD") != nullptr;
  const char* dump = getenv("DW_DUMP");
  int bad = 0;
  if (record) printf("GOLDEN // %d scenes\n", SCENE_N);
  s_present = true;
  for (int i = 0; i < SCENE_N; ++i) {
    kScenes[i].draw();
    render::flush();
    const uint64_t h = fnv(s_comp.data(), s_comp.size() * 2);
    if (record) {
      printf("GOLDEN   0x%016llXull,  // %s\n", (unsigned long long)h, kScenes[i].name);
    } else if (i >= GOLDEN_N || kGolden[i] != h) {
      printf("scene %s: 0x%016llX, golden 0x%016llX\n", kScenes[i].name,
             (unsigned long long)h,
             (unsigned long long)(i < GOLDEN_N ? kGolden[i] : 0));
      ++bad;
    }
    bad += panelMismatch(kScenes[i].name);
    if (dump) {
      char path[512];
      snprintf(path, sizeof path, "%s/%02d-%s.png", dump, i, kScenes[i].name);
      writePng(path, s_panel->mem.data(), render::OUT_W, render::OUT_H);
    }
  }
  s_present = false;
  if (!record) TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "scenes differ from golden.h");
}

// The panel must hold exactly the composed picture after the two fields of
// it, at every tail size and split. The panel is scribbled over first, so a row
// either field failed to send cannot pass for a stale copy of itself.
static void test_present_reproduces_the_picture(void) {
  bringUp();
  static const int kTails[] = { render::FB_ROWS, 0, 1, 37, 81, render::FB_ROWS - 1 };
  static const int kCaps[]  = { 0, 24, render::FB_ROWS };
  int bad = 0;
  s_present = true;
  for (int cap : kCaps) {
    render::setTailSplit(cap);
    for (int tail : kTails) {
      TEST_ASSERT_TRUE(render::setTailRows(tail));
      for (int i = 0; i < SCENE_N && !bad; ++i) {
        scribble();
        kScenes[i].draw();
        render::flush();
        char what[96];
        snprintf(what, sizeof what, "tail %d split %d, scene %s", tail, cap, kScenes[i].name);
        bad += panelMismatch(what);
      }
    }
  }
  s_present = false;
  render::setTailSplit(0);
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
  TEST_ASSERT_EQUAL_INT(0, bad);
  TEST_ASSERT_EQUAL_UINT64(0, s_panel->overruns);
}

// A field is half the wire of the old whole frame: every stored row once, as
// one 480-pixel panel row, each in its own window on an interlaced build.
static void test_a_field_is_half_the_wire(void) {
  bringUp();
  TEST_ASSERT_TRUE(render::setTailRows(37));
  sceneWalk();
  render::flush();
  const uint64_t px0 = s_panel->pixels, win0 = s_panel->windows, b0 = s_panel->bytes;
  render::present();
  render::flush();
  TEST_ASSERT_EQUAL_UINT64((uint64_t)render::FB_ROWS * render::OUT_W, s_panel->pixels - px0);
  TEST_ASSERT_EQUAL_UINT64((uint64_t)render::OUT_W * render::OUT_H * 2 / render::RSTEP,
                           s_panel->bytes - b0);
  if (render::YSHIFT)
    TEST_ASSERT_EQUAL_UINT64((uint64_t)render::FB_ROWS, s_panel->windows - win0);
  TEST_ASSERT_EQUAL_UINT32((uint32_t)render::FB_ROWS, render::rowsSent());
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
}

// What the panel shows at 12 bits: each pixel at its spot in the 2x2 Bayer
// cell, by panel column and row parity, which is the same dither whether the
// pixel came from a doubled stored pixel or not. Each channel's quarter steps
// spread over the cell; their mean is the 565 value to within an eighth of a
// channel. Example: red 16 of 31 is 7.74 of 15; quarter steps give
// q = (16 * 60 + 15) / 31 = 31, and the spots are (31 + 0..3) >> 2 = 7 8 8 8,
// which average 7.75.
static uint16_t expect444(uint16_t swapped, int px, int py) {
  static const int kLevel[2][2] = { { 0, 2 }, { 3, 1 } };
  const int b = kLevel[py & 1][px & 1];
  const int v = ((swapped >> 8) | (swapped << 8)) & 0xFFFF;
  const int r5 = v >> 11, g6 = (v >> 5) & 63, b5 = v & 31;
  auto lv = [&](int q) { const int l = (q + b) >> 2; return l > 15 ? 15 : l; };
  const int r = lv((r5 * 60 + 15) / 31), g = lv((g6 * 60 + 31) / 63), bl = lv((b5 * 60 + 15) / 31);
  return (uint16_t)((r << 8) | (g << 4) | bl);
}

static int panelMismatch12(const char* what) {
  for (int y = 0; y < render::OUT_H; ++y)
    for (int x = 0; x < render::OUT_W; ++x) {
      const size_t i = (size_t)y * render::OUT_W + x;
      const uint16_t want = expect444(s_comp[i], x, y);
      if (s_panel->depth[i] != 12 || s_panel->code[i] != want) {
        printf("%s: panel (%d,%d) is %d-bit 0x%03X, want 0x%03X\n", what, x, y,
               (int)s_panel->depth[i], (unsigned)s_panel->code[i], (unsigned)want);
        return 1;
      }
    }
  return 0;
}

static void test_color12_reproduces_the_picture(void) {
  bringUp();
  // The dither keeps every channel value: the mean of a block's four spots is
  // within an eighth of a 4-bit level of the exact value, for every value.
  for (int v = 0; v < 64; ++v)
    for (int ch = 0; ch < 2; ++ch) {
      const int top = ch ? 63 : 31;
      if (v > top) continue;
      const uint16_t px = ch ? (uint16_t)(v << 5) : (uint16_t)(v << 11);
      const uint16_t sw = (uint16_t)((px >> 8) | (px << 8));
      double sum = 0;
      for (int k = 0; k < 4; ++k) {
        const uint16_t c = expect444(sw, k & 1, k >> 1);
        sum += ch ? ((c >> 4) & 15) : (c >> 8);
      }
      const double exact = v * 15.0 / top;
      if (sum / 4 - exact > 0.125 || exact - sum / 4 > 0.125) {
        printf("dither: channel %d value %d averages %.3f, exact %.3f\n", ch, v, sum / 4, exact);
        TEST_FAIL();
      }
    }

  int bad = 0;
  const uint64_t bytes0 = s_panel->bytes;
  render::setColor12(true);
  s_present = true;
  for (int tail : { render::FB_ROWS, 0, 81 }) {
    TEST_ASSERT_TRUE(render::setTailRows(tail));
    for (int i = 0; i < SCENE_N && !bad; ++i) {
      scribble();
      kScenes[i].draw();
      render::flush();
      char what[64];
      snprintf(what, sizeof what, "12-bit, tail %d, scene %s", tail, kScenes[i].name);
      bad += panelMismatch12(what);
    }
  }
  TEST_ASSERT_TRUE(s_panel->bytes > bytes0);

  // A field at 12 bits is three quarters of one at 16.
  TEST_ASSERT_TRUE(render::setTailRows(render::FB_ROWS));
  sceneSpawn();
  render::flush();
  uint64_t b = s_panel->bytes;
  render::present();
  render::flush();
  const uint64_t at12 = s_panel->bytes - b;
  render::setColor12(false);
  b = s_panel->bytes;
  render::present();
  render::flush();
  const uint64_t at16 = s_panel->bytes - b;
  TEST_ASSERT_EQUAL_UINT64((uint64_t)render::OUT_W * render::OUT_H * 2 / render::RSTEP, at16);
  TEST_ASSERT_EQUAL_UINT64(at16 * 3 / 4, at12);

  // Back at 16 bits the picture is exact again, once both fields have gone.
  scribble();
  sceneSpawn();
  render::flush();
  bad += panelMismatch("back to 16-bit");
  s_present = false;
  TEST_ASSERT_EQUAL_INT(0, bad);
  TEST_ASSERT_EQUAL_UINT64(0, s_panel->overruns);
}

// Not a pass/fail test (work list A4): with DW_MEASURE set, plays the same
// scripted minute and times each drawing stage of a play frame on this PC, in
// the order scene::draw calls them. The PC is many times the board, so only
// the shares between stages carry over, and even those only roughly (the board
// splits the world pass over two cores and runs it from internal RAM). Build
// with optimisation for numbers worth reading: PLATFORMIO_BUILD_FLAGS=-O3.
// The HUD's touch geometry (UI_SPEC 5): slot i takes x 60 + 36i to 95 + 36i
// and rows 280 to 319, so every tap on the bar picks a slot; and the HUD puts
// back the drawing unit it found.
static void test_hud_geometry(void) {
  TEST_ASSERT_EQUAL_INT(62, ui::BAR_X);
  TEST_ASSERT_EQUAL_INT(282, ui::BAR_Y);
  for (int i = 0; i < game::SLOT_N; ++i) {
    TEST_ASSERT_EQUAL_INT(i, ui::barSlotAt(60 + 36 * i, 280));
    TEST_ASSERT_EQUAL_INT(i, ui::barSlotAt(95 + 36 * i, 319));
    TEST_ASSERT_EQUAL_INT(i, ui::barSlotAt(62 + 36 * i + 16, 298));
  }
  TEST_ASSERT_EQUAL_INT(-1, ui::barSlotAt(59, 300));
  TEST_ASSERT_EQUAL_INT(-1, ui::barSlotAt(420, 300));
  TEST_ASSERT_EQUAL_INT(-1, ui::barSlotAt(200, 279));
  TEST_ASSERT_EQUAL_INT(-1, ui::barSlotAt(200, 320));

  fresh(SEED_A);
  run(s_g, 1, {});
  const int unit = render::unit();
  ui::crosshair(s_g);
  ui::hud(s_g);
  TEST_ASSERT_EQUAL_INT(unit, render::unit());
  // The bubbles keep below one line per live chat line, and below the
  // points line when nobody speaks.
  for (int k = 0; k < game::CHAT_LINES; ++k) s_g.chat[k].ticks = 0;
  TEST_ASSERT_EQUAL_INT(ui::TOP_Y + ui::LINE_STEP, ui::topClear(s_g));
  s_g.chat[0] = game::ChatLine{ 0, 0, (uint16_t)game::CHAT_SHOW };
  s_g.chat[1] = game::ChatLine{ 1, 0, (uint16_t)game::CHAT_SHOW };
  TEST_ASSERT_EQUAL_INT(ui::TOP_Y + 2 * ui::LINE_STEP, ui::topClear(s_g));
  TEST_ASSERT_EQUAL_INT(unit, render::unit());
}

static void test_measure_draw_stages(void) {
  if (!getenv("DW_MEASURE")) return;
  bringUp();
  using clk = std::chrono::steady_clock;
  game::Input stand, walk, turn, mine, look;
  walk.fwd = true;
  turn.right = true;
  mine.act = true; mine.lookDown = true;
  look.lookUp = true;
  struct Phase { const char* name; game::Input in; };
  const Phase kPhases[] = { { "stand", stand }, { "walk", walk }, { "turn", turn },
                            { "mine", mine }, { "look", look } };
  enum { SHADE, WORLD, SKY, MOBS, DROPS, PORTAL, PARTS, TOOL, HUD, PRESENT, N_ST };
  static const char* kName[N_ST] = { "shade", "world", "sky", "mobs", "drops",
                                     "portal", "particles", "tool", "hud", "present" };
  double total[N_ST] = {};
  const int kFrames = 120;
  fresh(SEED_A); noon(s_g);
  playFrame(s_g);
  render::present();
  for (const Phase& ph : kPhases) {
    double st[N_ST] = {};
    for (int f = 0; f < kFrames; ++f) {
      run(s_g, 4, ph.in);
      const game::State& s = s_g;
      raycast::Camera cam = s.cam;
      auto t = clk::now();
      auto lap = [&](int k) {
        const auto n = clk::now();
        st[k] += std::chrono::duration<double, std::micro>(n - t).count();
        t = n;
      };
      render::setWorldGone(s.worldGone);
      render::shadeFor(game::daylight(s), cam.horizon);                      lap(SHADE);
      render::drawWorld(cam, s.aimValid ? s.aimX : -1, s.aimValid ? s.aimY : -1,
                        s.aimValid ? s.aimZ : -1);                           lap(WORLD);
      render::drawSky(cam, game::daylight(s));                               lap(SKY);
      render::drawMobs(s, cam);                                              lap(MOBS);
      render::drawDrops(s, cam);                                             lap(DROPS);
      render::drawPortal(s, cam);                                            lap(PORTAL);
      render::drawParticles(cam);                                            lap(PARTS);
      render::drawTool(s);
      render::drawHurt(s);                                                   lap(TOOL);
      ui::crosshair(s);
      ui::hud(s);                                                            lap(HUD);
      render::present();
      render::flush();                                                       lap(PRESENT);
    }
    double sum = 0;
    for (int k = 0; k < N_ST; ++k) sum += st[k];
    printf("MEASURE draw %-6s %6.0f us/frame:", ph.name, sum / kFrames);
    for (int k = 0; k < N_ST; ++k) {
      printf(" %s %.0f%%", kName[k], 100.0 * st[k] / sum);
      total[k] += st[k];
    }
    printf("\n");
  }
  double sum = 0;
  for (int k = 0; k < N_ST; ++k) sum += total[k];
  printf("MEASURE draw all    %6.0f us/frame:", sum / (kFrames * 5));
  for (int k = 0; k < N_ST; ++k) printf(" %s %.0f%%", kName[k], 100.0 * total[k] / sum);
  printf("\n");
#ifdef DEV_SERIAL
  // The world pass split as the board's telemetry splits it: walking the grid
  // against painting the columns, and the floor spans' share of the painting.
  render::g_cyCast = render::g_cyCols = 0;
  render::g_floorSpans = render::g_floorTall = render::g_floorPix = render::g_floorSeg = 0;
  fresh(SEED_A); noon(s_g);
  for (const Phase& ph : kPhases)
    for (int f = 0; f < kFrames; ++f) {
      run(s_g, 4, ph.in);
      playFrame(s_g);
    }
  const double fr = kFrames * 5.0;
  printf("MEASURE world split: cast %.0f%% of the world pass, columns %.0f%%;"
         " floor %.0f spans, %.0f tall, %.0f px, %.0f segments a frame\n",
         100.0 * render::g_cyCast / render::g_cyCols,
         100.0 - 100.0 * render::g_cyCast / render::g_cyCols,
         render::g_floorSpans / fr, render::g_floorTall / fr,
         render::g_floorPix / fr, render::g_floorSeg / fr);
#endif
}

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

// Not a pass/fail test: with DW_MEASURE set, plays the scripted minute of
// test_measure_draw_stages at draw distances 17, 22 and 28 and prints what
// the world pass did per frame: grid cells walked, spans and stored pixels
// painted by spans.
static void test_measure_distance_scaling(void) {
  if (!getenv("DW_MEASURE")) return;
  bringUp();
  game::Input stand, walk, turn, mine, look;
  walk.fwd = true;
  turn.right = true;
  mine.act = true; mine.lookDown = true;
  look.lookUp = true;
  const game::Input kPhases[] = { stand, walk, turn, mine, look };
  const int kFrames = 120;
  const float before = render::maxDist();
  for (float dist : { 17.0f, 22.0f, 28.0f }) {
    render::setMaxDist(dist);
    render::resetDrawCounts();
    fresh(SEED_A); noon(s_g);
    for (const game::Input& in : kPhases)
      for (int f = 0; f < kFrames; ++f) {
        run(s_g, 4, in);
        playFrame(s_g);
      }
    const render::DrawCounts c = render::drawCounts();
    const double fr = c.frames ? (double)c.frames : 1.0;
    printf("MEASURE distance %.0f: %.0f cells walked, %.0f spans, %.0f px painted,"
           " %.0f colours shaded a frame (%u frames)\n", (double)dist, c.cells / fr,
           c.spans / fr, c.pixels / fr, c.shades / fr, (unsigned)c.frames);
  }
  render::setMaxDist(before);
}

// Every screen and card draws on even columns only (UI_SPEC 1): an odd x or
// width lands differently on the board, which stores every other column. The
// world under a card is drawn first and not counted.
namespace render { int oddCalls(); void resetOddCalls(); }

static void test_ui_draws_on_even_columns(void) {
  fresh(SEED_A); noon(s_g);
  stockCraft(s_g);
  game::fillGrid(s_g, game::R_PICK_STONE);
  struct Ui { const char* name; void (*draw)(); };
  static const Ui kUi[] = {
    { "boot",     [] { ui::boot("Cardputer ADV", 128); } },
    { "loading",  [] { ui::loading(37, nullptr, 0); } },
    { "title",    [] { ui::title(nullptr, 12, 1); } },
    { "controls", [] { ui::controlsCard(nullptr); } },
    { "credits",  [] { ui::credits(); } },
    { "craft",    [] { ui::craftCard(s_g, nullptr); } },
    { "recipes",  [] { ui::recipeBook(s_g, 7, nullptr); } },
    { "dead",     [] { ui::deathCard(s_g, 12, false); } },
    { "record",   [] { ui::deathCard(s_g, 12, true); } },
    { "shop",     [] { ui::shopRoom(); ui::shopCard(s_g, 6, nullptr); } },
    { "gone",     [] { ui::goneCard(); } },
  };
  int bad = 0;
  for (const Ui& u : kUi) {
    render::resetOddCalls();
    u.draw();
    if (render::oddCalls()) { printf("%s: %d odd calls\n", u.name, render::oddCalls()); ++bad; }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "a screen draws at an odd x or width");
}

// The credits' second line is one row on the 480 px canvas (UI_SPEC 4.5), with
// a margin either side.
static void test_credit_line_fits_one_row(void) {
  const int w = render::textWidth(ui::kCreditLine);
  printf("credit line: %d px\n", w);
  TEST_ASSERT_TRUE_MESSAGE(w > 0 && w <= render::W - 16, "credit line wider than one row");
}

// Debris in flight when a run ends must not fall into the next world: every
// new world (fresh here, generate() in the app) starts with none.
static void test_a_new_world_starts_with_no_particles(void) {
  fresh(SEED_A); noon(s_g);
  game::Spark sp{ s_g.cam.px + 1.0f, s_g.cam.py, s_g.cam.z, game::SP_BREAK,
                  (uint8_t)world::B_STONE, 255 };
  render::emit(sp);
  TEST_ASSERT_TRUE_MESSAGE(render::liveParticles() > 0, "the burst made no particles");
  fresh(SEED_B);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, render::liveParticles(), "particles carried into a new world");
}

// A frozen world behind a card does not shake: a shake left over from the hit
// that killed the player would bob the picture forever, and on the board the
// two fields of one picture would disagree and comb.
static uint64_t frozenPicture(const game::State& s) {
  fields([&s] { scene::draw(s, false, false); ui::deathCard(s, 9, false); });
  uint64_t h = 1469598103934665603ull;
  const uint8_t* p = (const uint8_t*)s_comp.data();
  for (size_t i = 0; i < s_comp.size() * 2; ++i) { h ^= p[i]; h *= 1099511628211ull; }
  return h;
}
static void test_frozen_world_does_not_shake(void) {
  bringUp();
  fresh(SEED_C); noon(s_g);
  s_g.dead = true;
  s_g.shake = 0;
  const uint64_t still = frozenPicture(s_g);
  s_g.shake = 10;   // the hit that killed: the counter stopped above zero
  const uint64_t a = frozenPicture(s_g);
  const uint64_t b = frozenPicture(s_g);
  TEST_ASSERT_TRUE_MESSAGE(a == still, "the death card's world shakes");
  TEST_ASSERT_TRUE_MESSAGE(a == b, "the death card's world moves between pictures");
  s_g.shake = 0;
}

// The governor learns from play frames only (Governor::frame): a loading
// pattern (100 ms generation gaps between 31 ms progress pictures) or menu
// frames leave the stop where play left it, and the first play period after
// them is skipped.
static void test_governor_ignores_frames_without_the_world(void) {
  using render::Governor;
  Governor g;
  for (int i = 0; i < 400; ++i) g.frame(i & 1 ? 31000u : 100000u, false);
  TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.fog);
  for (int i = 0; i < 400; ++i) g.frame(20000u, false);   // fast 2D menus
  TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  // Back in play: the period spanning the screen change is not learned.
  g.frame(500000u, true);
  TEST_ASSERT_EQUAL_INT(0, g.n);
  for (int i = 0; i < Governor::SLOW_N - 1; ++i) g.frame(30000u, true);
  TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  // Play frames still teach it.
  for (int i = 0; i < Governor::FAST_N; ++i) g.frame(30000u, true);
  TEST_ASSERT_TRUE(g.dist > Governor::START);
}

// "dist auto" hands the stop back inside FLOOR..CEIL at once, and the fog never
// sits more than a cell past the stop afterwards.
static void test_governor_release_is_clamped(void) {
  using render::Governor;
  Governor g;
  g.fog = 64.0f;
  g.release(64.0f);
  TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.dist);
  TEST_ASSERT_TRUE(g.fog <= g.dist + 1.0f);
  for (int i = 0; i < 600; ++i) {
    g.frame(i < 300 ? 60000u : 20000u, true);
    TEST_ASSERT_TRUE(g.dist >= Governor::FLOOR && g.dist <= Governor::CEIL);
    TEST_ASSERT_TRUE(g.fog <= g.dist + 1.0f);
  }
  Governor h;
  h.release(2.0f);
  TEST_ASSERT_EQUAL_FLOAT(Governor::FLOOR, h.dist);
  // Through the render hook: the override off restores an automatic stop.
  const float before = render::maxDist();
  render::setMaxDist(5.0f);
  render::setDistOverride(true);
  render::setDistOverride(false);
  if (DW_GOVERNOR) TEST_ASSERT_TRUE(render::maxDist() >= Governor::FLOOR && render::maxDist() <= Governor::CEIL);
  else             TEST_ASSERT_EQUAL_FLOAT(raycast::MAX_DIST_CEIL, render::maxDist());
  render::setMaxDist(before);
}

// Hotbar counts stay inside their slot (sx+2..sx+30, 28 px; UI_SPEC 4.3):
// thousands as "1k".."9k", so 9999 in two neighbouring slots cannot overlap.
static void test_hotbar_counts_fit_the_slot(void) {
  char buf[12];
  int widest = 0;
  for (unsigned n = 2; n <= 9999; ++n) {
    ui::countLabel(n, buf, (int)sizeof buf);
    const int w = render::textWidth(buf);
    if (w > widest) widest = w;
    if (w > 28) printf("count %u: '%s' is %d px\n", n, buf, w);
    // 1000 and up inside the slot; 100..999 (34 px) may use the 4 px gap but
    // never reach the slot on the left, whose own count ends 6 px left of sx.
    TEST_ASSERT_TRUE_MESSAGE(n >= 1000 ? w <= 28 : w <= 34, "a hotbar count runs into the next slot");
  }
  ui::countLabel(9999, buf, (int)sizeof buf);
  TEST_ASSERT_EQUAL_STRING("9k", buf);
  printf("widest hotbar count: %d px\n", widest);
}

// The loading screen's stage line follows the generator's marks (UI_SPEC 4.2).
// The death card's one control names what Enter does: a bed slept in wakes the
// player there (UI_SPEC 4.7).
static void test_death_card_offers_the_bed(void) {
  fresh(SEED_C); noon(s_g);
  s_g.dead = true;
  s_g.hasBed = false;
  const uint64_t plain = frozenPicture(s_g);
  s_g.hasBed = true;
  const uint64_t bed = frozenPicture(s_g);
  TEST_ASSERT_TRUE_MESSAGE(plain != bed, "the death card does not offer the bed");
  s_g.hasBed = false;
}

// The craft card as the app draws it (UI_SPEC 4.8): the HUD steps, the card
// dims, then only the hearts and hotbar go on top. Nothing of the top band
// (a toast here) shows above the card, and the hotbar is drawn over the dim.
static void test_craft_card_shows_only_hearts_and_hotbar(void) {
  fresh(SEED_B); noon(s_g);
  run(s_g, 1, {});
  stockBar(s_g, false);
  ui::toastMilestone(2);
  std::vector<uint16_t> card, app;
  fields([] { scene::draw(s_g, true, false); ui::craftCard(s_g, nullptr); });
  card = s_comp;
  fields([] {
    scene::draw(s_g, true, false);
    ui::hudStep(s_g);
    ui::craftCard(s_g, nullptr);
    ui::hudBar(s_g);
  });
  app = s_comp;
  int top = 0, bar = 0;
  for (int y = 0; y < render::OUT_H; ++y)
    for (int x = 0; x < render::OUT_W; ++x) {
      const size_t i = (size_t)y * render::OUT_W + x;
      if (card[i] == app[i]) continue;
      if (y < 12) ++top;
      if (y >= ui::BAR_Y) ++bar;
    }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, top, "HUD ink above the craft card");
  TEST_ASSERT_TRUE_MESSAGE(bar > 0, "no hotbar over the craft card");
}

static void test_loading_names_a_stage(void) {
  TEST_ASSERT_EQUAL_STRING("Raising hills", world::genStage(0));
  TEST_ASSERT_EQUAL_STRING("Raising hills", world::genStage(40));
  TEST_ASSERT_EQUAL_STRING("Building the village", world::genStage(48));
  TEST_ASSERT_EQUAL_STRING("Carving caves", world::genStage(62));
  TEST_ASSERT_EQUAL_STRING("Planting trees", world::genStage(85));
  TEST_ASSERT_EQUAL_STRING("Lighting", world::genStage(100));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_a_new_world_starts_with_no_particles);
  RUN_TEST(test_governor_policy);
  RUN_TEST(test_measure_distance_scaling);
  RUN_TEST(test_framebuffer_model);
  RUN_TEST(test_credit_line_fits_one_row);
  RUN_TEST(test_ui_draws_on_even_columns);
  RUN_TEST(test_scenes_match_golden);
  RUN_TEST(test_present_reproduces_the_picture);
  RUN_TEST(test_a_field_is_half_the_wire);
  RUN_TEST(test_color12_reproduces_the_picture);
  RUN_TEST(test_hud_geometry);
  RUN_TEST(test_measure_draw_stages);
  RUN_TEST(test_frozen_world_does_not_shake);
  RUN_TEST(test_governor_ignores_frames_without_the_world);
  RUN_TEST(test_governor_release_is_clamped);
  RUN_TEST(test_hotbar_counts_fit_the_slot);
  RUN_TEST(test_loading_names_a_stage);
  RUN_TEST(test_death_card_offers_the_bed);
  RUN_TEST(test_craft_card_shows_only_hearts_and_hotbar);
  return UNITY_END();
}
