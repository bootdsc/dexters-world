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
#include <initializer_list>
#include <vector>

#include "console.h"
#include "game.h"
#include "hal/hal.h"
#include "hud.h"
#include "raycast.h"
#include "render.h"
#include "render/governor.h"
#include "render/internal.h"   // the occlusion tables, for the open ground test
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
// The browser's names on a touch screen, as web/hal_web.cpp s_touchCaps has
// them: the pad's buttons in web/shell.html, no run or fly.
static const Caps kTouchCaps = {
  "\x1B\x1A", "\x18\x19", "MINE", "BUILD", "OK", "PAUSE", "CRAFT", "DROP", "LOOK", "OK", "JUMP",
  nullptr, nullptr, nullptr,
};
static const Caps* s_caps = &kCaps;
static bool s_touchReady = false;
const Caps& caps() { return *s_caps; }
const char* boardName() { return "Cardputer ADV"; }
bool touchReady() { return s_touchReady; }
bool canPickFiles() { return false; }
void pickPictures() {}
int  pictureCount() { return 0; }
void pickMusic() {}
int  musicCount() { return 0; }
void musicOff() {}
bool ownMusicOn() { return false; }
void saveGame() {}
void loadGame() {}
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
      if (world::isBedrock(x, y)) continue;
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
  for (uint8_t m = 0; m < world::B_ITEMS; ++m) {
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

// The pause card as the app builds it (UI_SPEC 4.6), Settings selected.
static void scenePause() {
  fresh(SEED_B); noon(s_g);
  static ui::MenuItem items[ui::Menu::MAX_ROWS];
  static uint8_t rows[ui::Menu::MAX_ROWS];
  static ui::Menu menu;
  menu.open("Paused", items, ui::pauseItems(items, rows));
  menu.move(1);
  fields([] {
    drawScene(s_g);   // the app draws no HUD under the pause card
    menu.draw(nullptr);
  });
}

// The Settings card (UI_SPEC 4.6a) as the app builds it: rows from the view,
// the cursor on row, the footer for that row.
static ui::Menu s_settingsMenu;
static void settingsCard(const ui::SettingsView& v, uint8_t row) {
  static ui::MenuItem items[ui::Menu::MAX_ROWS];
  static uint8_t rows[ui::Menu::MAX_ROWS];
  const int n = ui::settingsItems(v, items, rows);
  s_settingsMenu.open("Settings", items, n);
  for (int i = 0; i < n; ++i)
    if (rows[i] == row) s_settingsMenu.setIndex(i);
  int hn = 0;
  const ui::Hint* h = ui::settingsHints(row, &hn);
  s_settingsMenu.setHints(h, hn);
}

// The board's dev build: Sound, Music, Draw distance, Turn speed, Diagnostics,
// Back. The browser: Your pictures and Your music in place of Diagnostics.
static ui::SettingsView devView() {
  ui::SettingsView v;
  v.showDiag = true;
  return v;
}
static ui::SettingsView webView() {
  ui::SettingsView v;
  v.files = true;
  return v;
}

static void settingsScene(const ui::SettingsView& v, uint8_t row) {
  fresh(SEED_B); noon(s_g);
  settingsCard(v, row);
  fields([] {
    drawScene(s_g);
    s_settingsMenu.draw(nullptr);
  });
}
static void sceneSettingsSound() { settingsScene(devView(), ui::SR_SOUND); }
static void sceneSettingsMusic() {
  ui::SettingsView v = devView();
  v.music = false;
  settingsScene(v, ui::SR_MUSIC);
}
static void sceneSettingsDist() {
  ui::SettingsView v = devView();
  v.dist = 24;
  settingsScene(v, ui::SR_DIST);
}
static void sceneSettingsTurn() {
  ui::SettingsView v = devView();
  v.turn = 2;
  settingsScene(v, ui::SR_TURN);
}
static void sceneSettingsDiag() {
  ui::SettingsView v = devView();
  v.diag = true;
  settingsScene(v, ui::SR_DIAG);
}
static void sceneSettingsBack() {
  ui::SettingsView v = devView();
  v.sound = false;
  settingsScene(v, ui::SR_BACK);
}
static void sceneSettingsPictures() {
  ui::SettingsView v = webView();
  v.pictures = 3;
  settingsScene(v, ui::SR_PICTURES);
}
static void sceneSettingsOwnMusic() {
  ui::SettingsView v = webView();
  v.tracks = 12;
  settingsScene(v, ui::SR_OWN_MUSIC);
}

// The controls card in the browser on a touch screen (UI_SPEC 4.4): the pad's
// button names, the hotbar tapped.
static void sceneControlsTouch() {
  hal::s_caps = &hal::kTouchCaps;
  fields([] {
    render::fill(0);
    ui::controlsCard(nullptr);
  });
  hal::s_caps = &hal::kCaps;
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
  if (item < world::B_ITEMS) s_g.inv[item] = 20;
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

// One of a big world's lands (2026-12-11), on a Large world, stood in at
// noon: the lava land is west of the lake in the middle, the snow land north,
// the forest south, the cloud banks over the meadow's north-east. The next
// run is Small.
static void kingdomView(uint8_t want, bool lookUp) {
  float dx = 0.0f, dy = 0.0f;
  switch (want) {
    case world::KD_LAVA:  dx = -224.0f; break;
    case world::KD_ICE:   dy = -224.0f; break;
    case world::KD_WOODS: dy = 224.0f; break;
    default:              dx = 50.0f; dy = -50.0f; break;   // the clouds
  }
  for (uint32_t seed = 1; seed <= 64; ++seed) {
    world::setNextSize(world::WS_LARGE);
    fresh(seed);
    world::setNextSize(world::WS_SMALL);
    const float mid = (float)(world::worldCells() / 2) + 0.5f;
    if (!game::teleportWorld(s_g, mid + dx, mid + dy)) continue;
    if (world::kingdomAt((int)s_g.cam.px, (int)s_g.cam.py) != want) continue;
    noon(s_g);
    s_g.angle = 0.0f; raycast::setAngle(s_g.cam, s_g.angle);
    game::Input in; in.lookUp = lookUp;
    run(s_g, lookUp ? 12 : 1, in);
    fields([] { playFrame(s_g); });
    return;
  }
  TEST_FAIL_MESSAGE("no seed has that kingdom");
}
static void sceneKingdomLava()  { kingdomView(world::KD_LAVA, false); }
static void sceneKingdomIce()   { kingdomView(world::KD_ICE, false); }
static void sceneKingdomCloud() { kingdomView(world::KD_CLOUD, true); }
static void sceneKingdomWoods() { kingdomView(world::KD_WOODS, false); }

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
  { "settings-sound",    sceneSettingsSound },
  { "settings-music",    sceneSettingsMusic },
  { "settings-dist",     sceneSettingsDist },
  { "settings-turn",     sceneSettingsTurn },
  { "settings-diag",     sceneSettingsDiag },
  { "settings-back",     sceneSettingsBack },
  { "settings-pictures", sceneSettingsPictures },
  { "settings-own-music", sceneSettingsOwnMusic },
  { "controls-touch",    sceneControlsTouch },
  { "kingdom-lava",  sceneKingdomLava },
  { "kingdom-ice",   sceneKingdomIce },
  { "kingdom-cloud", sceneKingdomCloud },
  { "kingdom-woods", sceneKingdomWoods },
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
      render::probeSprites(s, cam);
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

// Not a pass/fail test: with DW_MEASURE set, plays the same scripted minute
// and times the world pass alone, and the grid walk alone (castColumn for
// every stored column, nothing painted), in microseconds a frame. Each frame
// is timed five times and the fastest kept, so a busy PC adds less noise than
// it does to the stage shares above. For before-and-after numbers on a change
// to the walker: build with PLATFORMIO_BUILD_FLAGS=-O3.
static void test_measure_world_pass(void) {
  if (!getenv("DW_MEASURE")) return;
  bringUp();
  using clk = std::chrono::steady_clock;
  game::Input stand, walk, turn, mine, look;
  walk.fwd = true;
  turn.right = true;
  mine.act = true; mine.lookDown = true;
  look.lookUp = true;
  const game::Input kPhases[] = { stand, walk, turn, mine, look };
  const int kFrames = 120, kTries = 5;
  static raycast::Span spans[raycast::MAX_SPANS];
  static raycast::ColumnResult res;
  const float before = render::maxDist();
  for (float dist : { 17.0f, 24.0f, 40.0f }) {
    render::setMaxDist(dist);
    double world = 0, walkUs = 0;
    uint64_t cells = 0;
    fresh(SEED_A); noon(s_g);
    for (const game::Input& in : kPhases)
      for (int f = 0; f < kFrames; ++f) {
        run(s_g, 4, in);
        const game::State& s = s_g;
        const raycast::Camera cam = s.cam;
        const int sx = s.aimValid ? s.aimX : -1, sy = s.aimValid ? s.aimY : -1;
        const int sz = s.aimValid ? s.aimZ : -1;
        render::setWorldGone(s.worldGone);
        render::shadeFor(game::daylight(s), cam.horizon);
        double best = 1e30, bestWalk = 1e30;
        for (int t = 0; t < kTries; ++t) {
          auto a = clk::now();
          render::drawWorld(cam, sx, sy, sz);
          auto b = clk::now();
          uint32_t n = 0;
          for (int c = 0; c < render::FB_W; ++c) {
            raycast::castColumn(cam, c << render::XSHIFT, sx, sy, sz, spans, res);
            n += res.cells;
          }
          auto e = clk::now();
          const double w = std::chrono::duration<double, std::micro>(b - a).count();
          const double k = std::chrono::duration<double, std::micro>(e - b).count();
          if (w < best) best = w;
          if (k < bestWalk) bestWalk = k;
          if (t == 0) cells += n;
        }
        world += best; walkUs += bestWalk;
      }
    const double fr = kFrames * 5.0;
    printf("MEASURE stop %2.0f: world pass %.1f us/frame, grid walk alone %.1f us/frame,"
           " %.0f cells walked a frame\n", (double)dist, world / fr, walkUs / fr,
           (double)cells / fr);
  }
  render::setMaxDist(before);
}

// The frame-time governor's policy (render/governor.h), driven by a fake clock:
// a frame costs a fixed part plus a part per cell of draw distance, so the
// policy has to find the distance that keeps the mean period near 50 ms
// (20 fps) and every stretch under 66.7 ms (15 fps).
static void test_governor_policy(void) {
  using render::Governor;
  auto cost = [](float dist, uint32_t base, uint32_t perCell) {
    return (uint32_t)(base + perCell * dist);
  };
  // Two boards that cannot hold 40 cells. 10 ms plus 1.1 ms a cell is fast at
  // the start (28.7 ms at 17) and too slow at 40 (54 ms): the governor climbs
  // into the 48.5 to 51.5 ms band (34.5 to 37.3 cells) and holds there. 40 ms
  // plus 0.7 ms a cell is too slow at the start (51.9 ms): it drops into the
  // band (12.1 to 16.4 cells).
  struct Model { uint32_t base, perCell; float lo, hi; };
  for (const Model& m : { Model{ 10000, 1100, 34.5f, 37.5f },
                          Model{ 40000,  700, 12.0f, 16.5f } }) {
    Governor g;
    float lastFog = g.fog;
    double tail = 0; int tailN = 0;
    for (int f = 0; f < 3000; ++f) {
      g.step(cost(g.dist, m.base, m.perCell));
      TEST_ASSERT_TRUE(g.dist >= Governor::FLOOR && g.dist <= Governor::CEIL);
      TEST_ASSERT_TRUE(g.fog - lastFog <= 0.2501f);      // the fog opens gently
      lastFog = g.fog;
      if (f >= 2000) { tail += cost(g.dist, m.base, m.perCell); ++tailN; }
    }
    printf("GOVERNOR %u us + %u us a cell: settles at %.1f cells, fog %.2f,"
           " mean period %.0f us\n", (unsigned)m.base, (unsigned)m.perCell,
           (double)g.dist, (double)g.fog, tail / tailN);
    TEST_ASSERT_TRUE(tail / tailN >= Governor::LOW_US && tail / tailN <= Governor::HIGH_US);
    TEST_ASSERT_TRUE(g.dist >= m.lo && g.dist <= m.hi);
    TEST_ASSERT_EQUAL_FLOAT(g.dist, g.fog);
  }
  // A fast board (more than 5 ms under the band) climbs a whole cell a window
  // to the ceiling, the fog a quarter cell a frame behind it.
  {
    Governor g;
    int frames = 0;
    while (g.dist < Governor::CEIL && frames < 10000) { g.step(20000); ++frames; }
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.dist);
    TEST_ASSERT_EQUAL_INT((int)((Governor::CEIL - Governor::START) / (2.0f * Governor::RISE))
                          * Governor::WIN_N, frames);
    for (int f = 0; f < 100; ++f) g.step(20000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.dist);
    TEST_ASSERT_EQUAL_FLOAT(Governor::CEIL, g.fog);
  }
  // Just under the band it rises half a cell a window.
  {
    Governor g;
    for (int f = 0; f < Governor::WIN_N; ++f) g.step(47000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START + Governor::RISE, g.dist);
  }
  // A slow board drops once a window, a cell plus one per 5 ms over 51.5 ms
  // (60 ms is two), never below the floor; the first period is "none yet" and
  // changes nothing.
  {
    Governor g;
    g.step(0);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    for (int f = 0; f < Governor::WIN_N - 1; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
    g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - 2.0f, g.dist);
    for (int f = 0; f < Governor::WIN_N - 1; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - 2.0f, g.dist);  // a fresh window
    for (int f = 0; f < 1000; ++f) g.step(60000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::FLOOR, g.dist);
    TEST_ASSERT_EQUAL_FLOAT(Governor::FLOOR, g.fog);
  }
  // One stalled frame (a save, two seconds) in a window of 50 ms frames costs
  // MAX_DROPS cells, not the whole view.
  {
    Governor g;
    for (int f = 0; f < Governor::WIN_N - 1; ++f) g.step(50000);
    g.step(2000000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START - (float)Governor::MAX_DROPS * Governor::DROP,
                            g.dist);
  }
  // Inside the band (48.5..51.5 ms) it holds still.
  {
    Governor g;
    for (int f = 0; f < 1000; ++f) g.step(f & 1 ? 49000 : 51000);
    TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  }
  // A heavy scene: three frames in a row over 60 ms drop two cells at once,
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

// The governor against a simulated board, 90 s of frames each. A frame is
// 15 ms of present plus the drawing, plus up to 3 ms of noise either way
// (uniform, fixed seed). The drawing comes from version 2 on the board: about
// 23 ms at 10 cells and 27 ms at 17. Past that it is not measured, so three
// shapes: straight on (31 cells at 50 ms), bending upward (26.5 cells), and
// one that grows slowly enough to reach the ceiling under 50 ms. Two runs
// then change the scene every 200 frames, the drawing scaled by 0.8 to 1.4,
// for turning from a wall to open country.
//
// Prints where each settles and its worst stretch: the slowest second (20
// frames) and the longest run of frames over 66.7 ms.
static void test_governor_on_a_simulated_board(void) {
  using render::Governor;
  struct Board {
    const char* name;
    double a, b;          // drawing ms = 23 + a * (d - 10) + b * (d - 10)^2
    bool scenes;
    double settleLo, settleHi;   // where the mean after 30 s must land, ms
  };
  const Board kBoards[] = {
    { "straight",        4.0 / 7.0, 0.00, false, 48.5, 51.5 },
    { "bending",         0.40,      0.02, false, 48.5, 51.5 },
    { "light",           0.25,      0.00, false, 40.0, 48.5 },
    { "straight+scenes", 4.0 / 7.0, 0.00, true,  45.0, 51.5 },
    { "bending+scenes",  0.40,      0.02, true,  45.0, 51.5 },
  };
  const double kScene[] = { 1.0, 1.25, 0.85, 1.4, 1.0, 0.8 };
  for (const Board& bd : kBoards) {
    Governor g;
    uint32_t seed = 12345;
    static double period[4096];
    static float  distAt[4096];
    int nf = 0;
    double t = 0;
    float lastFog = g.fog;
    while (t < 90000.0 && nf < 4096) {
      const double x = (double)g.dist - 10.0;
      const double fac = bd.scenes ? kScene[(nf / 200) % 6] : 1.0;
      seed = seed * 1664525u + 1013904223u;
      const double noise = ((double)(seed >> 8) / 16777216.0 * 2.0 - 1.0) * 3.0;
      const double p = 15.0 + (23.0 + bd.a * x + bd.b * x * x) * fac + noise;
      period[nf] = p; distAt[nf] = g.dist;
      g.step((uint32_t)(p * 1000.0));
      TEST_ASSERT_TRUE(g.dist >= Governor::FLOOR && g.dist <= Governor::CEIL);
      // The fog opens a quarter cell a frame at most; it may close in at once
      // on a drop (fog closing in shows no cut edge).
      TEST_ASSERT_TRUE(g.fog - lastFog <= 0.2501f);
      TEST_ASSERT_TRUE(g.fog <= g.dist + 1.0f);
      lastFog = g.fog;
      t += p; ++nf;
    }
    double worst = 0, tail = 0, elapsed = 0;
    int worstAt = 0, tailN = 0, run = 0, longest = 0, settled = 0;
    for (int i = 0; i < nf; ++i) {
      run = period[i] > 66.7 ? run + 1 : 0;
      if (run > longest) longest = run;
      if (i >= 19) {
        double m = 0;
        for (int k = i - 19; k <= i; ++k) m += period[k];
        m /= 20.0;
        if (m > worst) { worst = m; worstAt = i; }
        // Settled from the last second that sits more than 2.5 ms off 50 ms
        // with room left to move.
        if ((m < 47.5 || m > 52.5) && distAt[i] < Governor::CEIL) settled = i + 1;
      }
      elapsed += period[i];
      if (elapsed > 30000.0) { tail += period[i]; ++tailN; }
    }
    double settledS = 0;
    for (int i = 0; i < settled; ++i) settledS += period[i];
    const double mean = tail / tailN;
    printf("GOVERNOR sim %-15s ends at %4.1f cells; mean after 30 s %4.1f ms (%4.1f fps);"
           " slowest second %4.1f ms (%4.1f fps) at %4.1f cells; longest run over 66.7 ms"
           " %d frames; last second off 50 ms ends at %4.1f s\n",
           bd.name, (double)g.dist, mean, 1000.0 / mean, worst, 1000.0 / worst,
           (double)distAt[worstAt], longest, settledS / 1000.0);
    TEST_ASSERT_TRUE(mean >= bd.settleLo && mean <= bd.settleHi);
    TEST_ASSERT_TRUE(worst < 66.7);          // no second under 15 fps
    if (!bd.scenes) TEST_ASSERT_EQUAL_INT(0, longest);
    else            TEST_ASSERT_TRUE(longest <= Governor::HARD_N + 3);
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
    { "gone",     [] { ui::goneCard(); } },
    { "pause",    [] {
        static ui::MenuItem it[ui::Menu::MAX_ROWS];
        static uint8_t r[ui::Menu::MAX_ROWS];
        static ui::Menu m;
        m.open("Paused", it, ui::pauseItems(it, r));
        m.draw(nullptr);
      } },
    { "settings", [] { settingsCard(devView(), ui::SR_DIST); s_settingsMenu.draw(nullptr); } },
    { "settings-web", [] { settingsCard(webView(), ui::SR_BACK); s_settingsMenu.draw(nullptr); } },
    { "controls-touch", [] { sceneControlsTouch(); } },
  };
  int bad = 0;
  for (const Ui& u : kUi) {
    render::resetOddCalls();
    u.draw();
    if (render::oddCalls()) { printf("%s: %d odd calls\n", u.name, render::oddCalls()); ++bad; }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "a screen draws at an odd x or width");
}

// The world map (M). For a Small, a Medium and a Globe world: the farthest zoom
// shows the whole world in at least WMAP_FIT pixels; every zoom, turned or not,
// with a note or without, draws on even columns; at the closest zoom the middle
// carries the teleport crosshair over the player's arrow; moved away, the arrow
// waits on the screen's edge; and on a big world, far past the loaded window,
// the map still shows ground (the far field) instead of the blank.
static uint16_t compAt(int x, int y) { return s_comp[(size_t)y * render::OUT_W + x]; }


static void test_world_map(void) {
  struct Case { world::WorldSize ws; int zoomMin; };
  static const Case kCase[] = { { world::WS_SMALL, 4 }, { world::WS_MEDIUM, 3 },
                                { world::WS_GLOBE, 0 } };
  const uint16_t you = render::pack(0xff, 0x5a, 0x3c);
  const uint16_t hi = render::pack(0xe0, 0xe0, 0xe0);
  const uint16_t unknown = render::pack(0x16, 0x16, 0x1e);
  static ui::MapView v;
  for (int t = 0; t < 2; ++t)
    for (int line = 0; line < 2; ++line) {
      const char* h = ui::mapHint(t != 0, line);
      char msg[96];
      snprintf(msg, sizeof msg, "%d px, runs off the screen: %s", render::textWidth(h, 1), h);
      TEST_ASSERT_TRUE_MESSAGE(8 + render::textWidth(h, 1) <= ui::WMAP_W - 8, msg);
    }
  for (const Case& c : kCase) {
    world::setNextSize(c.ws);
    fresh(SEED_A);
    world::setNextSize(world::WS_SMALL);
    noon(s_g);
    TEST_ASSERT_EQUAL_INT(c.zoomMin, ui::mapZoomMin());
    TEST_ASSERT_TRUE((float)world::worldCells() * ui::mapPpc(c.zoomMin) >= (float)ui::WMAP_FIT);

    int bad = 0;
    for (int z = c.zoomMin; z < ui::WMAP_ZOOM_N; ++z)
      for (int k = 0; k < 3; ++k) {
        v = ui::MapView();
        v.cx = ui::mapPlayerX(s_g); v.cy = ui::mapPlayerY(s_g);
        v.zoom = z; v.ang = 0.7f * (float)k; v.dist = k ? 0 : 64; v.reach = 40.0f;
        v.note = k == 2 ? "Zoom all the way in to teleport" : nullptr;
        render::resetOddCalls();
        fields([] { ui::worldMap(s_g, v); });
        if (render::oddCalls()) { printf("map zoom %d turn %d: %d odd calls\n", z, k, render::oddCalls()); ++bad; }
      }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "the world map draws at an odd x or width");

    // The closest zoom, on the player: the crosshair's left arm, and the arrow
    // in its gap.
    v = ui::MapView();
    v.cx = ui::mapPlayerX(s_g); v.cy = ui::mapPlayerY(s_g);
    v.zoom = ui::WMAP_ZOOM_N - 1; v.reach = 40.0f;
    fields([] { ui::worldMap(s_g, v); });
    TEST_ASSERT_EQUAL_HEX16(hi, compAt(ui::WMAP_W / 2 - 8, ui::WMAP_H / 2 - 1));
    TEST_ASSERT_EQUAL_HEX16(you, compAt(ui::WMAP_W / 2, ui::WMAP_H / 2));

    // Thirty cells east of the player at 8 pixels a cell: the player is 240
    // pixels to the left, off the screen, and the arrow is held on its edge.
    v.cx = ui::mapPlayerX(s_g) + 30.0f;
    fields([] { ui::worldMap(s_g, v); });
    TEST_ASSERT_EQUAL_HEX16(you, compAt(14, ui::WMAP_H / 2));

    // Shown once, not tiled: at the farthest zoom on the world's middle, the
    // whole world is inside the screen and past its edge there is only the
    // void. Small is 192 pixels across here, so 40 pixels in from the left is
    // past its west edge; the middle is ground.
    {
      const uint16_t voidC = render::pack(0x08, 0x0a, 0x14);
      v = ui::MapView();
      v.cx = v.cy = (float)world::worldCells() / 2.0f;
      v.zoom = c.zoomMin; v.reach = 40.0f;
      fields([] { ui::worldMap(s_g, v); });
      const float half = (float)world::worldCells() * ui::mapPpc(c.zoomMin) / 2.0f;
      TEST_ASSERT_TRUE(compAt(ui::WMAP_W / 2 + 20, ui::WMAP_H / 2 + 20) != voidC);
      if (half < (float)(ui::WMAP_W / 2 - 40)) {
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(voidC, compAt(40, ui::WMAP_H / 2 + 20),
                                        "the map repeats the world past its edge");
      }
    }

    // The shop, on every size (a big world has the town and its room too, on
    // the host and in the browser). Centred on it at 4 pixels a cell, its diamond
    // is in the middle; moved 100 cells east of it at 8, the diamond waits on
    // the left edge. A placed portal gets one too.
    {
      const uint16_t shopC = render::pack(0xd0, 0x8c, 0xff);
      const uint16_t portalC = render::pack(0x5c, 0xe0, 0xff);
      float sx, sy;
      TEST_ASSERT_TRUE_MESSAGE(ui::mapShop(sx, sy), "the world has no shop");
      const float S = (float)world::worldCells();
      TEST_ASSERT_TRUE(sx >= 0.0f && sx < S && sy >= 0.0f && sy < S);
      printf("map %s: shop at %.1f, %.1f; player at %.1f, %.1f\n", world::sizeName(c.ws), sx, sy,
             ui::mapPlayerX(s_g), ui::mapPlayerY(s_g));
      v = ui::MapView();
      v.cx = sx; v.cy = sy;
      v.zoom = ui::WMAP_ZOOM_N - 2; v.reach = 40.0f;
      render::resetOddCalls();
      fields([] { ui::worldMap(s_g, v); });
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, render::oddCalls(), "the shop marker draws at an odd x");
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(shopC, compAt(ui::WMAP_W / 2, ui::WMAP_H / 2),
                                      "no shop marker on the shop");
      v.cx = sx + 100.0f;
      v.zoom = ui::WMAP_ZOOM_N - 1;
      fields([] { ui::worldMap(s_g, v); });
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(shopC, compAt(10, ui::WMAP_H / 2),
                                      "the shop marker is not held on the edge");

      TEST_ASSERT_FALSE(ui::mapPortal(s_g, sx, sy));
      s_g.portalOn = true;
      s_g.portalX = (int16_t)((int)s_g.cam.px + 20);
      s_g.portalY = (int16_t)s_g.cam.py;
      TEST_ASSERT_TRUE(ui::mapPortal(s_g, sx, sy));
      v = ui::MapView();
      v.cx = sx; v.cy = sy;
      v.zoom = ui::WMAP_ZOOM_N - 2; v.reach = 40.0f;
      fields([] { ui::worldMap(s_g, v); });
      s_g.portalOn = false;
      TEST_ASSERT_EQUAL_HEX16_MESSAGE(portalC, compAt(ui::WMAP_W / 2, ui::WMAP_H / 2),
                                      "no portal marker on the portal");
    }

    if (c.ws != world::WS_SMALL) {
      // Half the world away, far outside the 96-cell window: ground, not blank.
      v = ui::MapView();
      v.cx = fmodf(ui::mapPlayerX(s_g) + (float)(world::worldCells() / 2),
                   (float)world::worldCells());
      v.cy = ui::mapPlayerY(s_g);
      v.zoom = ui::WMAP_ZOOM_N - 1;
      fields([] { ui::worldMap(s_g, v); });
      int blank = 0;
      for (int y = 60; y < 260; y += 20)
        for (int x = 20; x < 460; x += 40) blank += compAt(x, y) == unknown;
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, blank, "the far map is blank");
    }
  }
  // The default world (seed 292, Small): the shop room is there, and so is
  // its glyph, so it can be dug into as well as reached by the portal.
  world::setNextSize(world::WS_SMALL);
  fresh(292);
  {
    float sx, sy;
    TEST_ASSERT_TRUE_MESSAGE(ui::mapShop(sx, sy), "the default world has no shop");
    int glyphs = 0;
    for (int i = 0; i < world::frameCount(); ++i) glyphs += world::frame(i).seq == world::GLYPH_SEQ;
    printf("default world: shop at %.1f, %.1f; %d glyph; player at %.1f, %.1f\n", sx, sy, glyphs,
           ui::mapPlayerX(s_g), ui::mapPlayerY(s_g));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, glyphs, "the default world's shop has no glyph");
  }
  fresh(SEED_A);
}

// The fight mode's screen (fight_view.inl): every act of both fighters, each
// kind of opponent, every shot and power-up, the moves list and the end card
// all draw on even columns; the key lines and the moves fit where they go; and
// the title carries the row that starts it.
static fight::State s_fight;
static bool s_fightPaused = false;

static void test_fight_screen(void) {
  for (int t = 0; t < 2; ++t)
    for (int line = 0; line < 2; ++line) {
      const char* h = ui::fightHint(t != 0, line);
      char msg[96];
      snprintf(msg, sizeof msg, "%d px, runs off the screen: %s", render::textWidth(h, 1), h);
      TEST_ASSERT_TRUE_MESSAGE(8 + render::textWidth(h, 1) <= 480 - 8, msg);
    }
  {
    char lines[8][48];
    static const char* const kKeys[2][2] = { { "W", "A" }, { "MINE", "BUILD" } };
    for (const auto& k : kKeys) {
      const int n = ui::fightMoves(lines, 8, k[0], k[1]);
      TEST_ASSERT_EQUAL_INT(8, n);
      for (int i = 0; i < n; ++i) {
        char msg[96];
        snprintf(msg, sizeof msg, "%d px, wider than the card: %s", render::textWidth(lines[i], 1), lines[i]);
        TEST_ASSERT_TRUE_MESSAGE(32 + render::textWidth(lines[i], 1) <= 464 - 16, msg);
      }
    }
  }
  {
    uint8_t rows[ui::TITLE_ROWS_MAX];
    int n = ui::titleItems(rows, false);
    TEST_ASSERT_EQUAL_INT(ui::TITLE_ROWS, n);
    TEST_ASSERT_EQUAL_INT(ui::TR_FIGHT, rows[1]);
    n = ui::titleItems(rows, true);
    TEST_ASSERT_EQUAL_INT(ui::TITLE_ROWS_MAX, n);
    TEST_ASSERT_EQUAL_INT(ui::TR_FIGHT, rows[1]);
    for (int sel = 0; sel < n; ++sel) {
      static int s_sel;
      s_sel = sel;
      render::resetOddCalls();
      fields([] { ui::title(nullptr, 12, s_sel, true); });
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, render::oddCalls(), "the five-row title draws at an odd x");
    }
  }

  int bad = 0;
  auto draw = [&](const char* what) {
    render::resetOddCalls();
    fields([] { ui::fightScreen(s_fight, 3, s_fightPaused); });
    if (render::oddCalls()) { printf("fight %s: %d odd calls\n", what, render::oddCalls()); ++bad; }
  };
  // Every act, facing both ways, at odd and even places, on and off the floor.
  for (int kind = fight::K_BRAWLER; kind < fight::K_COUNT; ++kind)
    for (int act = 0; act < fight::A_COUNT; ++act)
      for (int t = 0; t < 24; t += 5) {
        fight::begin(s_fight, 5);
        s_fight.phase = fight::PH_FIGHT;
        s_fight.phaseT = 100;
        s_fight.round = (uint16_t)kind;
        s_fight.e.kind = (fight::Kind)kind;
        s_fight.tick = (uint32_t)(t * 7);
        for (fight::Fighter* f : { &s_fight.p, &s_fight.e }) {
          f->act = (fight::Act)act;
          f->t = (int16_t)t;
          f->crouchBlock = (t & 1) != 0;
        }
        s_fight.p.x = 101.0f + (float)t; s_fight.e.x = 333.0f - (float)t;
        s_fight.p.y = act == fight::A_JUMP || act == fight::A_JUMPKICK || act == fight::A_UPPER ? 37.0f : 0.0f;
        s_fight.e.y = s_fight.p.y;
        s_fight.e.face = (t & 1) ? 1 : -1;
        s_fight.combo = (uint8_t)(t / 5);
        s_fight.p.fireUp = t ? 300 : 0; s_fight.p.iceUp = t > 10 ? 200 : 0;
        s_fight.e.fireUp = t > 5 ? 100 : 0; s_fight.e.iceUp = t > 15 ? 100 : 0;
        s_fight.p.power = (int16_t)(t > 15 ? fight::POWER_MAX : t * 4);
        s_fight.call = "Fire blast"; s_fight.callT = s_fight.tick; s_fight.callMine = (t & 1) != 0;
        for (int i = 0; i < 5; ++i) {
          fight::Shot& sh = s_fight.shots[i];
          sh.kind = (fight::ShotKind)(i + 1);
          sh.fromPlayer = (i & 1) != 0;
          sh.strong = (t & 1) != 0;
          sh.x = 51.0f + 97.0f * (float)i + (float)t;
          sh.y = sh.kind == fight::SH_QUAKE ? 0.0f : 58.0f;
          sh.vx = (i & 1) ? 5.0f : -5.0f;
          sh.t = (int16_t)t;
        }
        s_fight.pick.kind = (fight::PickKind)(1 + (t / 5) % 4);
        s_fight.pick.x = 239.0f; s_fight.pick.y = (float)(t * 3); s_fight.pick.t = 0;
        s_fightPaused = false;
        draw(fight::kindName((fight::Kind)kind));
      }
  // The intro, the knock out, the moves list and the end card.
  fight::begin(s_fight, 5);
  draw("intro");
  s_fight.phase = fight::PH_KO; s_fight.phaseT = 20;
  draw("knock out");
  s_fight.phase = fight::PH_FIGHT; s_fight.phaseT = 10;
  draw("fight");
  s_fightPaused = true;
  draw("paused");
  s_fightPaused = false;
  s_fight.phase = fight::PH_OVER; s_fight.phaseT = 90; s_fight.p.act = fight::A_KO; s_fight.kos = 2;
  draw("over");
  s_fight.kos = 9; s_fight.bestCombo = 12;
  draw("over, a new best");
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, bad, "the fight screen draws at an odd x or width");

  // A health bar empties with the health: full, its last pixel is the fill's
  // color; at zero it is the bar's dark ground.
  const uint16_t green = render::pack(0x5c, 0xb8, 0x5c), ground = render::pack(0x2a, 0x2a, 0x2a);
  fight::begin(s_fight, 5);
  s_fight.phase = fight::PH_FIGHT; s_fight.phaseT = 100;
  fields([] { ui::fightScreen(s_fight, 0, false); });
  TEST_ASSERT_EQUAL_HEX16(green, compAt(12 + 188, 27));
  s_fight.p.hp = 0;
  fields([] { ui::fightScreen(s_fight, 0, false); });
  TEST_ASSERT_EQUAL_HEX16(ground, compAt(12 + 188, 27));
  TEST_ASSERT_EQUAL_HEX16(ground, compAt(14, 27));
}

// The credits' second line is one row on the 480 px canvas (UI_SPEC 4.5): the
// exact words, brought inside 456 px by the gaps between them, centred. The
// ink on the drawn card is measured as well as the width the code reports.
static void test_credit_line_fits_one_row(void) {
  TEST_ASSERT_EQUAL_STRING("Designed by Bootdsc, encabulated by Claude.", ui::kCreditLine);
  const int w = ui::creditLineWidth();
  printf("credit line: %d px (%d px at the font's own spacing)\n", w,
         render::textWidth(ui::kCreditLine));
  TEST_ASSERT_TRUE_MESSAGE(w > 0 && w <= 456, "credit line wider than 456 px");
  fields([] { ui::credits(); });
  int lo = render::OUT_W, hi = -1;
  for (int y = 146; y < 146 + 16; ++y)
    for (int x = 0; x < render::OUT_W; ++x)
      if (s_comp[(size_t)y * render::OUT_W + x] == ui::theme::TEXT) {
        if (x < lo) lo = x;
        if (x > hi) hi = x;
      }
  printf("credit ink: x %d..%d\n", lo, hi);
  TEST_ASSERT_TRUE_MESSAGE(hi > lo, "no credit line on the card");
  TEST_ASSERT_TRUE_MESSAGE(hi - lo + 1 <= 456, "credit ink wider than 456 px");
  TEST_ASSERT_TRUE_MESSAGE(abs((lo + hi + 1) / 2 - render::OUT_W / 2) <= 4, "credit line off centre");
}

// The pause card's rows, top to bottom (UI_SPEC 4.6).
static void test_pause_rows_in_order(void) {
  ui::MenuItem items[ui::Menu::MAX_ROWS];
  uint8_t rows[ui::Menu::MAX_ROWS];
  const int n = ui::pauseItems(items, rows);
  TEST_ASSERT_EQUAL_INT(ui::PAUSE_ROWS, n);
  TEST_ASSERT_TRUE(n <= ui::Menu::MAX_ROWS);
  static const char* const want[] = { "Resume", "Settings", "Mod menu", "Controls",
                                      "New world", "Quit to title" };
  static const uint8_t what[] = { ui::PR_RESUME, ui::PR_SETTINGS, ui::PR_MOD,
                                  ui::PR_CONTROLS, ui::PR_NEW, ui::PR_QUIT };
  for (int i = 0; i < n; ++i) {
    TEST_ASSERT_EQUAL_STRING(want[i], items[i].label);
    TEST_ASSERT_EQUAL_INT(what[i], rows[i]);
    TEST_ASSERT_TRUE(items[i].enabled);
    TEST_ASSERT_NULL(items[i].value);
  }
}

// Draw distance and turn speed steps (UI_SPEC 4.6a): left and right stop at
// the ends, OK goes round, and a distance the console set between two stops
// steps to its neighbors.
static void test_settings_steps(void) {
  static const int stops[] = { 0, 12, 16, 20, 24, 28, 32, 40, 48, 64, 96, 128,
                               192, 256, 360, 512 };
  TEST_ASSERT_EQUAL_INT(16, ui::DIST_STEP_N);
  for (int i = 0; i < ui::DIST_STEP_N; ++i) TEST_ASSERT_EQUAL_INT(stops[i], ui::distStepAt(i));
  TEST_ASSERT_EQUAL_INT(12, ui::distStep(0, +1, false));
  TEST_ASSERT_EQUAL_INT(0,  ui::distStep(12, -1, false));
  TEST_ASSERT_EQUAL_INT(0,  ui::distStep(0, -1, false));
  TEST_ASSERT_EQUAL_INT(48, ui::distStep(40, +1, false));
  TEST_ASSERT_EQUAL_INT(512, ui::distStep(512, +1, false));
  TEST_ASSERT_EQUAL_INT(0,  ui::distStep(512, +1, true));
  TEST_ASSERT_EQUAL_INT(512, ui::distStep(0, -1, true));
  TEST_ASSERT_EQUAL_INT(20, ui::distStep(18, +1, false));
  TEST_ASSERT_EQUAL_INT(16, ui::distStep(18, -1, false));
  TEST_ASSERT_EQUAL_INT(48, ui::distStep(64, -1, false));
  TEST_ASSERT_EQUAL_INT(96, ui::distStep(64, +1, false));
  TEST_ASSERT_EQUAL_INT(360, ui::distStep(512, -1, false));   // the farthest
  TEST_ASSERT_EQUAL_INT(360, ui::distStep(400, +1, false) == 512 ? 360 : 0);
  TEST_ASSERT_EQUAL_INT(2, ui::turnStep(1, +1, false));
  TEST_ASSERT_EQUAL_INT(2, ui::turnStep(2, +1, false));
  TEST_ASSERT_EQUAL_INT(0, ui::turnStep(2, +1, true));
  TEST_ASSERT_EQUAL_INT(0, ui::turnStep(0, -1, false));
  TEST_ASSERT_EQUAL_INT(2, ui::turnStep(0, -1, true));
  TEST_ASSERT_EQUAL_FLOAT(1.0f, ui::turnScale(ui::TURN_NORMAL));
  TEST_ASSERT_TRUE(ui::turnScale(0) < 1.0f && ui::turnScale(2) > 1.0f);
}

// The Settings card's rows and values for each build (UI_SPEC 4.6a): the
// board, the board's dev build, and the browser.
static void expectSettings(const ui::SettingsView& v, const char* const* labels,
                           const char* const* values, int count) {
  ui::MenuItem items[ui::Menu::MAX_ROWS];
  uint8_t rows[ui::Menu::MAX_ROWS];
  const int n = ui::settingsItems(v, items, rows);
  TEST_ASSERT_EQUAL_INT(count, n);
  TEST_ASSERT_TRUE(n <= ui::Menu::MAX_ROWS);
  for (int i = 0; i < n; ++i) {
    TEST_ASSERT_EQUAL_STRING(labels[i], items[i].label);
    if (values[i]) TEST_ASSERT_EQUAL_STRING(values[i], items[i].value);
    else           TEST_ASSERT_NULL(items[i].value);
  }
}
static void test_settings_rows(void) {
  ui::SettingsView board;
  static const char* const bl[] = { "Sound", "Music", "Draw distance", "Turn speed",
                                    "Minimap", "Back" };
  static const char* const bv[] = { "On", "On", "Auto", "Normal", "Off", nullptr };
  expectSettings(board, bl, bv, 6);

  ui::SettingsView dev = devView();
  dev.sound = false; dev.dist = 24; dev.turn = 0; dev.diag = true;
  static const char* const dl[] = { "Sound", "Music", "Draw distance", "Turn speed",
                                    "Minimap", "Diagnostics", "Back" };
  static const char* const dv[] = { "Off", "On", "24", "Slow", "Off", "On", nullptr };
  expectSettings(dev, dl, dv, 7);

  ui::SettingsView web = webView();
  web.music = false; web.turn = 2;
  static const char* const wl[] = { "Sound", "Music", "Draw distance", "Turn speed",
                                    "Minimap", "Your pictures", "Your music", "Back" };
  static const char* const wv[] = { "On", "Off", "Auto", "Fast", "Off", "None", "Off", nullptr };
  expectSettings(web, wl, wv, 8);
  web.pictures = 3; web.tracks = 12; web.map = true;
  static const char* const wv2[] = { "On", "Off", "Auto", "Fast", "On", "3", "12", nullptr };
  expectSettings(web, wl, wv2, 8);
}

// Every Settings row pressed with OK, left and right (UI_SPEC 4.6a).
static void test_settings_press_every_row(void) {
  using ui::settingsPress;
  ui::SettingsView v = devView();
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_SOUND, 0, false));

  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_SOUND, 0, true));
  TEST_ASSERT_FALSE(v.sound);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_SOUND, -1, false));
  TEST_ASSERT_TRUE(v.sound);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_SOUND, +1, false));
  TEST_ASSERT_FALSE(v.sound);

  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MUSIC, 0, true));
  TEST_ASSERT_FALSE(v.music);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MUSIC, +1, false));
  TEST_ASSERT_TRUE(v.music);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MUSIC, -1, false));
  TEST_ASSERT_FALSE(v.music);

  v.dist = 0;
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_DIST, -1, false));
  TEST_ASSERT_EQUAL_INT(0, v.dist);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIST, +1, false));
  TEST_ASSERT_EQUAL_INT(12, v.dist);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIST, 0, true));
  TEST_ASSERT_EQUAL_INT(16, v.dist);
  v.dist = 40;   // the board's top step; the host's and the browser's go on
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIST, +1, false));
  TEST_ASSERT_EQUAL_INT(48, v.dist);
  v.dist = 512;
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_DIST, +1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIST, 0, true));
  TEST_ASSERT_EQUAL_INT(0, v.dist);

  v.turn = ui::TURN_NORMAL;
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_TURN, +1, false));
  TEST_ASSERT_EQUAL_INT(2, v.turn);
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_TURN, +1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_TURN, 0, true));
  TEST_ASSERT_EQUAL_INT(0, v.turn);
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_TURN, -1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_TURN, +1, false));
  TEST_ASSERT_EQUAL_INT(1, v.turn);

  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIAG, 0, true));
  TEST_ASSERT_TRUE(v.diag);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIAG, -1, false));
  TEST_ASSERT_FALSE(v.diag);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_DIAG, +1, false));
  TEST_ASSERT_TRUE(v.diag);
  ui::SettingsView board;
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(board, ui::SR_DIAG, 0, true));
  TEST_ASSERT_FALSE(board.diag);

  ui::SettingsView web = webView();
  TEST_ASSERT_EQUAL_INT(ui::SA_PICK_PICTURES, settingsPress(web, ui::SR_PICTURES, 0, true));
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(web, ui::SR_PICTURES, -1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(web, ui::SR_PICTURES, +1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_PICK_MUSIC, settingsPress(web, ui::SR_OWN_MUSIC, 0, true));
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(web, ui::SR_OWN_MUSIC, +1, false));
  web.tracks = 5;
  TEST_ASSERT_EQUAL_INT(ui::SA_MUSIC_OFF, settingsPress(web, ui::SR_OWN_MUSIC, 0, true));
  TEST_ASSERT_EQUAL_INT(ui::SA_MUSIC_OFF, settingsPress(web, ui::SR_OWN_MUSIC, -1, false));

  // The minimap: off by default, every key flips it.
  TEST_ASSERT_FALSE(v.map);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MINIMAP, 0, true));
  TEST_ASSERT_TRUE(v.map);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MINIMAP, -1, false));
  TEST_ASSERT_FALSE(v.map);
  TEST_ASSERT_EQUAL_INT(ui::SA_CHANGED, settingsPress(v, ui::SR_MINIMAP, +1, false));
  TEST_ASSERT_TRUE(v.map);

  TEST_ASSERT_EQUAL_INT(ui::SA_BACK, settingsPress(v, ui::SR_BACK, 0, true));
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_BACK, -1, false));
  TEST_ASSERT_EQUAL_INT(ui::SA_NONE, settingsPress(v, ui::SR_BACK, +1, false));
}

// The Settings footer follows the selected row: [left/right] change on a value
// row, [OK] choose on the others. A menu's own footer comes back with open().
static uint64_t menuPicture(const ui::Menu& m) {
  fields([&m] { render::fill(0); m.draw(nullptr); });
  return fnv(s_comp.data(), s_comp.size() * 2);
}
static void test_settings_hints_follow_the_row(void) {
  const hal::Caps& c = hal::caps();
  for (uint8_t r : { ui::SR_SOUND, ui::SR_MUSIC, ui::SR_DIST, ui::SR_TURN, ui::SR_DIAG,
                     ui::SR_MINIMAP }) {
    int n = 0;
    const ui::Hint* h = ui::settingsHints(r, &n);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING(c.kMove, h[0].key);
    TEST_ASSERT_EQUAL_STRING(c.kTurn, h[1].key);
    TEST_ASSERT_EQUAL_STRING("change", h[1].action);
  }
  for (uint8_t r : { ui::SR_PICTURES, ui::SR_OWN_MUSIC, ui::SR_BACK }) {
    int n = 0;
    const ui::Hint* h = ui::settingsHints(r, &n);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING(c.kConfirm, h[1].key);
    TEST_ASSERT_EQUAL_STRING("choose", h[1].action);
  }
  settingsCard(devView(), ui::SR_DIST);
  const uint64_t dist = menuPicture(s_settingsMenu);
  settingsCard(devView(), ui::SR_BACK);
  const uint64_t back = menuPicture(s_settingsMenu);
  TEST_ASSERT_TRUE_MESSAGE(dist != back, "the Settings card looks the same on two rows");

  static const ui::MenuItem items[2] = { ui::MenuItem{ "One", nullptr, true, nullptr },
                                         ui::MenuItem{ "Two", nullptr, true, nullptr } };
  ui::Menu m;
  m.open("Test", items, 2);
  const uint64_t plain = menuPicture(m);
  static const ui::Hint h[] = { { "\x1B\x1A", "change" } };
  m.setHints(h, 1);
  TEST_ASSERT_TRUE_MESSAGE(menuPicture(m) != plain, "setHints left the footer as it was");
  m.open("Test", items, 2);
  TEST_ASSERT_TRUE_MESSAGE(menuPicture(m) == plain, "open() kept the last menu's footer");
}

// The controls card names the pad's buttons on a touch screen (UI_SPEC 4.4),
// and with either set of names every label stays inside the card.
static int controlsRightmostLabel() {
  int right = -1;
  for (int y = 48; y < 258; ++y)
    for (int x = 0; x < render::OUT_W; ++x)
      if (s_comp[(size_t)y * render::OUT_W + x] == ui::theme::TEXT && x > right) right = x;
  return right;
}
static void test_controls_card_follows_touch(void) {
  fields([] { render::fill(0); ui::controlsCard(nullptr); });
  const uint64_t keys = fnv(s_comp.data(), s_comp.size() * 2);
  const int keysRight = controlsRightmostLabel();
  sceneControlsTouch();
  const uint64_t touch = fnv(s_comp.data(), s_comp.size() * 2);
  const int touchRight = controlsRightmostLabel();
  printf("controls labels end at x %d (keys), %d (touch)\n", keysRight, touchRight);
  TEST_ASSERT_TRUE_MESSAGE(keys != touch, "the controls card is the same on a touch screen");
  TEST_ASSERT_TRUE(&hal::caps() == &hal::kCaps);
  TEST_ASSERT_TRUE_MESSAGE(keysRight < 456 && touchRight < 456, "a controls label runs off the card");
}

// The diagnostics plate's last row says whether a touch controller answered
// (UI_SPEC 7): only that row's pixels are compared, the timings above it vary.
constexpr int kDiagPlateW = 140;   // the plate: x 4, y 146, 140 x 116
static void diagTouchRow(std::vector<uint16_t>& out) {
  fresh(SEED_C); noon(s_g);
  run(s_g, 1, {});
  ui::setDiagnostics(true);
  fields([] { playFrame(s_g); });
  ui::setDiagnostics(false);
  out.clear();
  for (int y = 150 + 14 * 7 - 2; y < 146 + 116; ++y)
    for (int x = 4; x < 4 + kDiagPlateW; ++x) out.push_back(s_comp[(size_t)y * render::OUT_W + x]);
}
// The gap between the label's last GRAY column and the value's first TEXT_HI
// column, on the row just drawn.
static int diagRowGap(const std::vector<uint16_t>& row) {
  const int w = kDiagPlateW, rows = (int)row.size() / w;
  int labelEnd = -1, valueStart = w;
  for (int y = 0; y < rows; ++y)
    for (int x = 0; x < w; ++x) {
      const uint16_t p = row[(size_t)y * w + x];
      if (p == ui::theme::GRAY && x > labelEnd) labelEnd = x;
      if (p == ui::theme::TEXT_HI && x < valueStart) valueStart = x;
    }
  return valueStart - labelEnd - 1;
}
static void test_diagnostics_show_touch(void) {
  std::vector<uint16_t> none, ready;
  hal::s_touchReady = false;
  diagTouchRow(none);
  hal::s_touchReady = true;
  diagTouchRow(ready);
  hal::s_touchReady = false;
  TEST_ASSERT_TRUE_MESSAGE(none != ready, "the touch row does not change with the controller");
  printf("touch row gap: %d px (none), %d px (ready)\n", diagRowGap(none), diagRowGap(ready));
  TEST_ASSERT_TRUE_MESSAGE(diagRowGap(none) >= 8 && diagRowGap(ready) >= 8,
                           "the touch row's label runs into its value");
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
  for (int i = 0; i < Governor::WIN_N - 1; ++i) g.frame(30000u, true);
  TEST_ASSERT_EQUAL_FLOAT(Governor::START, g.dist);
  // Play frames still teach it.
  g.frame(30000u, true);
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

// ---- sprites behind a wall ---------------------------------------------------
//
// A flat dirt yard around the spawn, nothing alive in it and nothing floating
// over it, looked at along +x; with `wall`, a one-block stone wall across the
// view 7 cells out. The sprite tests stand a mob or a drop just behind it.
static int s_yardX = 0, s_yardY = 0;

// A fresh noon world with nothing alive or dropped in it.
static void emptyWorld() {
  fresh(SEED_A); noon(s_g);
  for (int i = 0; i < game::VILLAGERS; ++i) s_g.villagers[i].alive = false;
  for (int i = 0; i < game::MAX_DROPS; ++i) s_g.drops[i].alive = false;
  s_g.portalOn = false;
  s_g.aimValid = false;
}

// Every column in x0..x1, y0..y1 made flat dirt at GROUND with nothing
// floating over it. Returns the columns it could not flatten (lava cannot be
// mined, and nothing is placed on a light source); the tries are bounded so
// such a column fails the test instead of hanging it.
static int flatten(int x0, int x1, int y0, int y1) {
  int stuck = 0;
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      if (world::isBedrock(x, y)) continue;
      uint8_t m, b;
      for (int t = 0; t < 40 && world::height(x, y) > world::GROUND - 1; ++t)
        world::mineTop(x, y, 100000, m, b);
      for (int t = 0; t < 40 && world::height(x, y) < world::GROUND; ++t)
        world::place(x, y, world::B_DIRT);
      // Leaves and decks float over the ground run and mineTop leaves them.
      for (int z = 31; z >= world::GROUND; --z)
        for (int t = 0; t < 4 && (world::cellAt(x, y).solid >> z & 1u); ++t)
          world::mine(x, y, z, 100000, m, b);
      stuck += world::height(x, y) != world::GROUND;
    }
  return stuck;
}

static void wallYard(bool wall) {
  emptyWorld();
  // Clamped so the cleared area and the view down it stay inside the map.
  s_yardX = (int)s_g.cam.px;
  s_yardY = (int)s_g.cam.py;
  if (s_yardX < 14) s_yardX = 14;
  if (s_yardX > world::W - 40) s_yardX = world::W - 40;
  if (s_yardY < 14) s_yardY = 14;
  if (s_yardY > world::W - 14) s_yardY = world::W - 14;
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, flatten(s_yardX - 12, s_yardX + 20, s_yardY - 12, s_yardY + 12),
                                "columns of the yard left unflattened");
  if (wall)
    for (int y = s_yardY - 3; y <= s_yardY + 3; ++y) world::place(s_yardX + 7, y, world::B_STONE);
}

// The camera f cells into the yard's first cell, lift blocks above standing
// height, looking along +x: the wall's near face is 7 - f cells deep. Draws
// the picture without and then with the sprite addSprite puts in, and counts
// the pixels the sprite changed (changed) and, of those, the ones that landed
// on stone nearer than `depth` (bad): stone in front of the sprite, which the
// sprite must not cover.
struct BehindWall { int changed, bad; };

template <class Add>
static BehindWall behindWall(float f, float lift, float depth, Add addSprite) {
  raycast::Camera& cam = s_g.cam;
  cam.px = (float)s_yardX + f;
  cam.py = (float)s_yardY + 0.5f;
  cam.z = (float)world::GROUND + raycast::EYE + lift;
  s_g.angle = 0.0f;
  raycast::setAngle(cam, 0.0f);
  fields([] { scene::draw(s_g, false, false); });
  const std::vector<uint16_t> before = s_comp;
  addSprite();
  fields([] { scene::draw(s_g, false, false); });
  static raycast::Span spans[raycast::MAX_SPANS];
  static raycast::ColumnResult res;
  BehindWall out = { 0, 0 };
  const int nearQ8 = (int)(depth * 256.0f) - 4;
  for (int x = 0; x < render::OUT_W; ++x) {
    int n = -1;
    for (int y = 0; y < render::OUT_H; ++y) {
      const size_t i = (size_t)y * render::OUT_W + x;
      if (s_comp[i] == before[i]) continue;
      ++out.changed;
      if (n < 0)
        n = raycast::castColumn(cam, (x >> render::XSHIFT) << render::XSHIFT,
                                -1, -1, -1, spans, res);
      for (int k = 0; k < n; ++k)
        if (spans[k].mat == world::B_STONE && spans[k].distQ8 < nearQ8 &&
            y >= spans[k].y0 && y < spans[k].y1) {
          ++out.bad;
          break;
        }
    }
  }
  return out;
}

// WORKLIST F8: a mob in the cell just behind a one-block wall drew over the
// wall. Its occlusion sample was taken at a bucket edge in front of the wall,
// so the wall was not in it. The camera stands high enough to see the mob's
// head over the wall, so the mob shows, but only above it.
static void test_a_mob_behind_a_one_block_wall_stays_behind_it(void) {
  bringUp();
  for (float g : { 0.35f, 0.55f, 0.75f })
    for (float f : { 0.55f, 0.75f, 0.95f }) {
      wallYard(true);
      const float mx = (float)s_yardX + 8.0f + g;
      const BehindWall r = behindWall(f, 0.0f, 8.0f + g - f, [&] {
        game::Mob& m = s_g.mobs[0];
        m = game::Mob{};
        m.alive = true;
        m.kind = game::MOB_ZOMBIE;
        m.hp = 20;
        m.x = mx;
        m.y = (float)s_yardY + 0.5f;
        m.z = (uint8_t)world::GROUND;
        m.bestDist = 99.0f;
      });
      char msg[96];
      snprintf(msg, sizeof msg, "mob %.2f behind, camera %.2f in: %d changed, %d over the wall",
               (double)g, (double)f, r.changed, r.bad);
      TEST_ASSERT_TRUE_MESSAGE(r.changed > 0, msg);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.bad, msg);
    }
}

// A drop lying just behind a one-block wall is wholly below the line of sight
// over it, so nothing of it shows. Raised two and a half blocks, the camera
// sees one farther back over the wall, and it shows without covering the wall.
static void test_a_drop_behind_a_low_wall_stays_hidden(void) {
  bringUp();
  auto addDrop = [](float x) {
    return [x] {
      game::Drop& d = s_g.drops[0];
      d = game::Drop{};
      d.x = x;
      d.y = (float)s_yardY + 0.5f;
      d.z = (float)world::GROUND;
      d.item = world::B_DIRT;
      d.count = 1;
      d.life = 600;
      d.arm = 255;
      d.alive = true;
      d.rest = false;
    };
  };
  wallYard(true);
  BehindWall r = behindWall(0.75f, 0.0f, 7.6f, addDrop((float)s_yardX + 8.35f));
  char msg[96];
  snprintf(msg, sizeof msg, "drop 7.6 deep behind the wall: %d changed, %d over the wall",
           r.changed, r.bad);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.changed, msg);

  wallYard(true);
  r = behindWall(0.75f, 2.5f, 9.6f, addDrop((float)s_yardX + 10.35f));
  snprintf(msg, sizeof msg, "drop 9.6 deep, camera 2.5 up: %d changed, %d over the wall",
           r.changed, r.bad);
  TEST_ASSERT_TRUE_MESSAGE(r.changed > 0, msg);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, r.bad, msg);
}

// In the open yard nothing stands between the camera and anything on the
// floor, so the occlusion tables must not take a pixel off any sprite: the
// picture drawn against the walker's tables equals the one drawn with the
// tables opened wide. The old buckets failed this: a sprite's sample was taken
// past the near edge of the floor cell it stood in, so that cell's floor cut
// its feet (WORKLIST F8, the denser near buckets that hid drops). Nine sprites,
// fewer than ZB_PROBES, so each has its own edge.
static void test_open_ground_hides_nothing(void) {
  bringUp();
  struct Pose { float f, lift, angle; };
  for (const Pose p : { Pose{ 0.5f, 0.0f, 0.0f }, Pose{ 0.2f, 3.0f, 0.15f },
                        Pose{ 0.85f, 0.0f, -0.2f } }) {
    wallYard(false);
    const float X = (float)s_yardX, Y = (float)s_yardY;
    game::Villager& v = s_g.villagers[0];
    v = game::Villager{};
    v.x = X + 2.2f; v.y = Y + 0.9f; v.z = (uint8_t)world::GROUND;
    v.hx = -1; v.alive = true;
    const struct { uint8_t kind; float dx, dy; } mobs[] = {
      { game::MOB_ZOMBIE, 3.6f, -0.8f },  { game::MOB_CREEPER, 5.1f, 1.7f },
      { game::MOB_SKELETON, 7.45f, 0.2f }, { game::MOB_ZOMBIE, 11.3f, -2.6f },
      { game::MOB_SKELETON, 15.8f, 3.1f },
    };
    int i = 0;
    for (const auto& k : mobs) {
      game::Mob& m = s_g.mobs[i++];
      m = game::Mob{};
      m.alive = true; m.kind = k.kind; m.hp = 20; m.bestDist = 99.0f;
      m.x = X + k.dx; m.y = Y + k.dy; m.z = (uint8_t)world::GROUND;
    }
    const float drops[][2] = { { 1.9f, -0.4f }, { 4.4f, 0.6f }, { 9.7f, -1.1f } };
    i = 0;
    for (const auto& k : drops) {
      game::Drop& d = s_g.drops[i++];
      d = game::Drop{};
      d.x = X + k[0]; d.y = Y + k[1]; d.z = (float)world::GROUND;
      d.item = world::B_DIRT; d.count = 1; d.life = 600; d.arm = 255;
      d.alive = true; d.rest = true;
    }
    raycast::Camera& cam = s_g.cam;
    cam.px = X + p.f;
    cam.py = Y + 0.5f;
    cam.z = (float)world::GROUND + raycast::EYE + p.lift;
    s_g.angle = p.angle;
    raycast::setAngle(cam, p.angle);

    // scene::draw without the hand and the overlays, with a hook between the
    // world and the sprites.
    static bool s_open = false, s_sprites = true;
    auto frame = [] {
      const raycast::Camera& c = s_g.cam;
      render::setWorldGone(false);
      render::shadeFor(game::daylight(s_g), c.horizon);
      render::probeSprites(s_g, c);
      render::drawWorld(c, -1, -1, -1);
      render::drawSky(c, game::daylight(s_g));
      if (s_open)
        for (int col = 0; col < render::FB_W; ++col)
          for (int b = 0; b < raycast::ZBUCKETS; ++b) {
            render::s_limit[col][b]  = (uint16_t)render::H;
            render::s_slabHi[col][b] = (uint16_t)render::H;
            render::s_slabLo[col][b] = 0;
          }
      if (s_sprites) {
        render::drawMobs(s_g, c);
        render::drawDrops(s_g, c);
      }
    };
    s_open = false; s_sprites = false;
    fields(frame);
    const std::vector<uint16_t> bare = s_comp;
    s_sprites = true;
    fields(frame);
    const std::vector<uint16_t> tables = s_comp;
    s_open = true;
    fields(frame);
    s_open = false;
    int shown = 0, cut = 0;
    for (size_t k = 0; k < s_comp.size(); ++k) {
      shown += s_comp[k] != bare[k];
      cut += s_comp[k] != tables[k];
    }
    char msg[112];
    snprintf(msg, sizeof msg, "camera %.2f in, %.1f up, angle %.2f: %d sprite pixels, %d cut",
             (double)p.f, (double)p.lift, (double)p.angle, shown, cut);
    TEST_ASSERT_TRUE_MESSAGE(shown > 2000, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, cut, msg);
  }
}

// WORKLIST F8 (b): torch light moved a cell down the light-and-fog ramp, as if
// it were nearer, and the fog came off the same ramp, so a lit cell was never
// fully fogged and popped in at the far stop. Past the fog's end every face is
// the fog colour, lit or not. A stone wall 39.5 cells out, half of it lit by a
// torch behind it, the camera two blocks up over flat ground.
static void test_torch_light_fogs_out_at_the_stop(void) {
  bringUp();
  const float keep = render::maxDist();
  render::setMaxDist(raycast::MAX_DIST_CEIL);
  const float fogEnd = render::fogDist() - 1.0f;
  emptyWorld();
  // Clear of the lava pools in SEED_A that flatten cannot fill. Moved from
  // 42,30 in v4: Neo Tokyo draws the generator's numbers differently from the
  // village it replaced, a pool landed in the old run, and the next clear
  // runs filled so much ground that the marker pool ran dry before the torch.
  // This one leaves about 860 markers after the flattening (2026-12-03).
  const int x0 = 14, cy = 68;
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, flatten(x0 - 2, x0 + 42, cy - 20, cy + 20),
                                "columns of the run left unflattened");
  for (int y = cy - 16; y <= cy + 16; ++y)
    for (int k = 0; k < 6; ++k) world::place(x0 + 40, y, world::B_STONE);
  TEST_ASSERT_TRUE(world::place(x0 + 41, cy, world::B_TORCH));
  TEST_ASSERT_TRUE(world::light(x0 + 40, cy) > 0);
  raycast::Camera& cam = s_g.cam;
  cam.px = (float)x0 + 0.5f;
  cam.py = (float)cy + 0.5f;
  cam.z = (float)world::GROUND + raycast::EYE + 2.0f;
  s_g.angle = 0.0f;
  raycast::setAngle(cam, 0.0f);
  fields([] { scene::draw(s_g, false, false); });

  static raycast::Span spans[raycast::MAX_SPANS];
  static raycast::ColumnResult res;
  const int farQ8 = (int)(fogEnd * 256.0f) + 1;
  int litPix = 0, darkPix = 0, off = 0, ref = -1;
  for (int pass = 0; pass < 2; ++pass)          // unlit first, for the fog colour
    for (int c = 0; c < render::FB_W; ++c) {
      const int x = c << render::XSHIFT;
      const int n = raycast::castColumn(cam, x, -1, -1, -1, spans, res);
      for (int k = 0; k < n; ++k) {
        const raycast::Span& sp = spans[k];
        if (sp.mat != world::B_STONE || sp.distQ8 < farQ8) continue;
        if ((sp.lit > 0) != (pass == 1)) continue;
        for (int y = sp.y0; y < sp.y1; ++y) {
          const uint16_t px = s_comp[(size_t)y * render::OUT_W + x];
          if (ref < 0) ref = px;
          (pass ? litPix : darkPix) += 1;
          off += px != ref;
        }
      }
    }
  render::setMaxDist(keep);
  char msg[112];
  snprintf(msg, sizeof msg, "past %.1f cells: %d unlit and %d lit stone pixels, %d not the fog",
           (double)fogEnd, darkPix, litPix, off);
  TEST_ASSERT_TRUE_MESSAGE(darkPix > 200 && litPix > 200, msg);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, off, msg);
}

// WORKLIST F8 (d): the top of a wood block was its bark, so a felled trunk or
// a log floor read as bark lying flat. Its top is end grain now (textures.h,
// the wood top tile). A pad of logs one block high, seen from a little above:
// its top faces must differ from the same picture drawn with the bark tile on
// top, which is what the old tables drew. With DW_DUMP set the picture is
// written as wood-top.png, for eyes.
static void test_wood_top_shows_end_grain(void) {
  bringUp();
  wallYard(false);
  for (int x = s_yardX + 3; x <= s_yardX + 6; ++x)
    for (int y = s_yardY - 2; y <= s_yardY + 2; ++y)
      TEST_ASSERT_TRUE(world::place(x, y, world::B_WOOD));
  raycast::Camera& cam = s_g.cam;
  cam.px = (float)s_yardX + 0.5f;
  cam.py = (float)s_yardY + 0.5f;
  cam.z = (float)world::GROUND + raycast::EYE + 1.0f;
  s_g.angle = 0.0f;
  raycast::setAngle(cam, 0.0f);
  fields([] { scene::draw(s_g, false, false); });
  const std::vector<uint16_t> grain = s_comp;
  if (const char* dump = getenv("DW_DUMP")) {
    char path[512];
    snprintf(path, sizeof path, "%s/wood-top.png", dump);
    writePng(path, grain.data(), render::OUT_W, render::OUT_H);
  }
  const uint8_t* keep = render::s_topFor[world::B_WOOD];
  render::s_topFor[world::B_WOOD] = &render::s_tex[world::B_WOOD][0][0];
  fields([] { scene::draw(s_g, false, false); });
  render::s_topFor[world::B_WOOD] = keep;

  static raycast::Span spans[raycast::MAX_SPANS];
  static raycast::ColumnResult res;
  int top = 0, differ = 0;
  for (int c = 0; c < render::FB_W; ++c) {
    const int x = c << render::XSHIFT;
    const int n = raycast::castColumn(cam, x, -1, -1, -1, spans, res);
    for (int k = 0; k < n; ++k) {
      const raycast::Span& sp = spans[k];
      if (sp.mat != world::B_WOOD || sp.face != raycast::F_TOP) continue;
      for (int y = sp.y0; y < sp.y1; ++y) {
        const size_t i = (size_t)y * render::OUT_W + x;
        ++top;
        differ += grain[i] != s_comp[i];
      }
    }
  }
  char msg[96];
  snprintf(msg, sizeof msg, "%d top pixels of the logs, %d differ from bark", top, differ);
  TEST_ASSERT_TRUE_MESSAGE(top > 2000, msg);
  TEST_ASSERT_TRUE_MESSAGE(differ * 4 > top, msg);
}

// WORKLIST F8 (e): at the bottom of the sword's strike (kSwing frame 7) the fist
// sank into the hotbar's rows and the bar drew over it for that frame. Every
// frame of the swing, for the sword and the pickaxe: what the hand layer adds
// to the picture (the picture with the hand less the picture without) may not
// put a fist or item pixel under the bar. The sleeve and cuff may: the arm
// leaves the panel past the bar's right end, and at rest the sleeve already
// passes behind the last slot's corner. They are told apart by colour, the
// hand palette's cuff and sleeve entries shaded as hand.cpp shades them. And
// the strike still has to go down: its lowest fist or item row must be below
// the rest pose's. With DW_DUMP set each sword frame is written as
// sword-NN.png with the HUD, for eyes.
static void test_the_swing_stays_above_the_hotbar(void) {
  bringUp();
  const uint8_t kinds[2] = { game::TK_SWORD, game::TK_PICK };
  const int bx0 = ui::BAR_X - 2, bx1 = ui::BAR_X + ui::BAR_W + 2;
  const int by0 = ui::BAR_Y - 2, by1 = ui::BAR_Y + ui::BAR_SLOT + 2;
  char msg[2][160];
  bool ok[2];
  for (int t = 0; t < 2; ++t) {
    fresh(SEED_A); noon(s_g);
    giveTool(s_g, kinds[t]);
    run(s_g, 1, {});
    int worst = 0, worstAt = 0, restLow = -1, strikeLow = -1;
    for (int p = 0; p < game::TOOL_ANIM; ++p) {
      s_g.toolPhase = (uint8_t)p;
      fields([] { scene::draw(s_g, false, false); });
      const std::vector<uint16_t> bare = s_comp;
      fields([] { scene::draw(s_g, true, false); });
      // The cuff and sleeve (hand palette 5..9), lit as drawTool lights them.
      int lit = (int)world::light((int)floorf(s_g.cam.px), (int)floorf(s_g.cam.py)) + 2;
      if (lit > world::LIGHT_MAX) lit = world::LIGHT_MAX;
      uint16_t arm[5];
      for (int k = 0; k < 5; ++k) {
        const uint8_t* c = sprites::kHandPal[5 + k];
        arm[k] = render::shadeMob(c[0], c[1], c[2], 0, lit);
      }
      int under = 0, held = 0, low = -1;
      for (int y = 0; y < render::OUT_H; ++y)
        for (int x = 0; x < render::OUT_W; ++x) {
          const size_t i = (size_t)y * render::OUT_W + x;
          if (bare[i] == s_comp[i]) continue;
          bool isArm = false;
          for (int k = 0; k < 5; ++k) isArm |= s_comp[i] == arm[k];
          if (isArm) {
            if (x >= bx0 && x < bx1 && y >= by0 && y < by1) ++under;
            continue;
          }
          if (y > low) low = y;
          if (x >= bx0 && x < bx1 && y >= by0 && y < by1) ++held;
        }
      printf("SWING %s frame %2d: %4d fist or item pixels under the bar, %4d sleeve, "
             "lowest fist or item row %d\n", t ? "pick " : "sword", p, held, under, low);
      if (p == 0) restLow = low;
      if (low > strikeLow) strikeLow = low;
      if (held > worst) { worst = held; worstAt = p; }
      if (t == 0) {
        if (const char* dump = getenv("DW_DUMP")) {
          fields([] { playFrame(s_g); });
          char path[512];
          snprintf(path, sizeof path, "%s/sword-%02d.png", dump, p);
          writePng(path, s_comp.data(), render::OUT_W, render::OUT_H);
        }
      }
    }
    s_g.toolPhase = 0;
    snprintf(msg[t], sizeof msg[t],
             "%s: %d fist or item pixels under the bar at frame %d; lowest row %d, %d at rest",
             t ? "pickaxe" : "sword", worst, worstAt, strikeLow, restLow);
    ok[t] = worst == 0 && strikeLow > restLow;
  }
  // Both measured before either fails, so one run reports both tools.
  TEST_ASSERT_TRUE_MESSAGE(ok[0], msg[0]);
  TEST_ASSERT_TRUE_MESSAGE(ok[1], msg[1]);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_a_new_world_starts_with_no_particles);
  RUN_TEST(test_governor_policy);
  RUN_TEST(test_governor_on_a_simulated_board);
  RUN_TEST(test_measure_distance_scaling);
  RUN_TEST(test_framebuffer_model);
  RUN_TEST(test_credit_line_fits_one_row);
  RUN_TEST(test_pause_rows_in_order);
  RUN_TEST(test_settings_steps);
  RUN_TEST(test_settings_rows);
  RUN_TEST(test_settings_press_every_row);
  RUN_TEST(test_settings_hints_follow_the_row);
  RUN_TEST(test_controls_card_follows_touch);
  RUN_TEST(test_diagnostics_show_touch);
  RUN_TEST(test_ui_draws_on_even_columns);
  RUN_TEST(test_world_map);
  RUN_TEST(test_fight_screen);
  RUN_TEST(test_scenes_match_golden);
  RUN_TEST(test_present_reproduces_the_picture);
  RUN_TEST(test_a_field_is_half_the_wire);
  RUN_TEST(test_color12_reproduces_the_picture);
  RUN_TEST(test_hud_geometry);
  RUN_TEST(test_measure_draw_stages);
  RUN_TEST(test_measure_world_pass);
  RUN_TEST(test_frozen_world_does_not_shake);
  RUN_TEST(test_governor_ignores_frames_without_the_world);
  RUN_TEST(test_governor_release_is_clamped);
  RUN_TEST(test_hotbar_counts_fit_the_slot);
  RUN_TEST(test_loading_names_a_stage);
  RUN_TEST(test_death_card_offers_the_bed);
  RUN_TEST(test_craft_card_shows_only_hearts_and_hotbar);
  RUN_TEST(test_a_mob_behind_a_one_block_wall_stays_behind_it);
  RUN_TEST(test_a_drop_behind_a_low_wall_stays_hidden);
  RUN_TEST(test_open_ground_hides_nothing);
  RUN_TEST(test_wood_top_shows_end_grain);
  RUN_TEST(test_torch_light_fogs_out_at_the_stop);
  RUN_TEST(test_the_swing_stays_above_the_hotbar);
  return UNITY_END();
}
