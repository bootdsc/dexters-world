// =============================================================================
//  devtools.cpp — see devtools.h
// =============================================================================
#ifdef DEV_SERIAL

#include "devtools.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <math.h>

#include "app_internal.h"
#include "hal/hal.h"
#include "hal/touch_ft6336.h"
#include "raycast.h"
#include "render.h"
#include "screenshot.h"
#include "ui.h"
#include "world.h"

namespace dev {

uint32_t g_usSfx = 0;

namespace {

using app::g;

// The benchmark: held forward + turn + mine over a fixed island, one tick a
// frame. Any seed would do; what matters is that it never changes.
constexpr uint32_t BENCH_SEED = 0xCA2DC4A7u;
bool     s_bench = false;
uint32_t s_benchFrames = 0;

// Holds a look key down: -1 down, 0 neither, +1 up.
int8_t   s_look = 0;

// ---- telemetry --------------------------------------------------------------

uint32_t s_fpsSum = 0, s_cpuSum = 0, s_cpuMax = 0;
int      s_fpsN = 0;
uint32_t s_txSum = 0;

// The touch controller: one [touch] line when its probe window closes, then a
// [tap] line per landing, for setting touch_layout.h's ORIENT from the glass.
// The [touch] line repeats every 3 s until the first tap, so a reader opened
// after boot still sees it.
uint32_t s_touchSaidMs = 0;
bool     s_touchSaid = false;
uint32_t s_tapsSaid = 0;

void touchReport() {
  const ft6336::Stats& t = ft6336::stats();
  if (t.done && t.taps == 0 && (!s_touchSaid || millis() - s_touchSaidMs >= 3000)) {
    s_touchSaid = true;
    s_touchSaidMs = millis();
    Serial.printf("[touch] ready=%d answered=%d chip=0x%02x firm=0x%02x vendor=0x%02x "
                  "bus=%d hz=%u probes=%u boot_us=%u probe_us=%u%s\n",
                  (int)t.ready, (int)t.answered, t.chip, t.firm, t.vendor, (int)t.bus,
                  (unsigned)t.hz, (unsigned)t.probes, (unsigned)t.bootUs,
                  (unsigned)t.probeUs,
                  (t.answered && !t.ready) ? " (an ID not in the known list)" : "");
  }
  if (t.taps != s_tapsSaid) {
    s_tapsSaid = t.taps;
    Serial.printf("[tap] n=%u raw=(%u,%u) canvas=(%d,%d) btn=%d\n",
                  (unsigned)t.taps, (unsigned)t.landRawX, (unsigned)t.landRawY,
                  (int)t.landX, (int)t.landY, (int)t.landBtn);
  }
}

// ---- commands ---------------------------------------------------------------

void cmdImmortal() {
  // Puts the health bar where the night cannot reach, so mobs can be watched.
  game::State& s = g.game;
  if (s.maxHp > 1000) { s.maxHp = 10; s.hp = 10; }
  else { s.maxHp = 30000; s.hp = 30000; }
  Serial.printf("immortal=%d hp=%d\n", s.maxHp > 1000, (int)s.hp);
}

void cmdNightRing() {
  // A night, and a ring of mobs far enough out that they have to FIND you.
  game::State& s = g.game;
  s.phase = game::PH_NIGHT;
  s.phaseTick = game::NIGHT_TICKS / 4;
  int n = 0;
  for (int k = 0; k < game::MAX_MOBS && n < 10; ++k) {
    game::Mob& m = s.mobs[k];
    if (m.alive) continue;
    const float a = (float)k * 0.9f;
    const float r = 13.0f + (float)(k % 4) * 1.5f;
    const float mx = s.cam.px + cosf(a) * r;
    const float my = s.cam.py + sinf(a) * r;
    if (!world::standable((int)mx, (int)my)) continue;
    m = game::Mob{};
    m.alive = true;
    m.kind  = (uint8_t)(k % game::MOB_COUNT);
    m.hp    = 20;
    m.x = mx; m.y = my;
    m.z = world::groundAt(mx, my);
    m.bestDist = 1e9f;
    m.side  = (uint8_t)(k & 1);
    m.state = game::MS_WANDER;
    m.voice = (uint16_t)(30 + k * 17);
    ++n;
  }
  Serial.printf("spawned=%d night\n", n);
}

void cmdHold(int c) {
  // A tool in the hand: 'x' a pickaxe, 'z' a sword.
  game::State& s = g.game;
  const uint8_t kind = (c == 'z') ? (uint8_t)game::TK_SWORD : (uint8_t)game::TK_PICK;
  const uint8_t item = game::toolId(kind, game::TT_IRON);
  int slot = -1;
  for (int i = 0; i < game::SLOT_N; ++i)
    if (s.slot[i] == item) { slot = i; break; }
  if (slot < 0)
    for (int i = 0; i < game::SLOT_N; ++i)
      if (s.slot[i] == game::SLOT_EMPTY) { slot = i; break; }
  if (slot < 0) slot = 0;
  s.slot[slot] = item;
  s.dur[slot]  = game::toolInfo(kind, game::TT_IRON).durability;
  s.sel = (uint8_t)slot;
  Serial.printf("held=%s slot=%d\n", game::toolInfo(kind, game::TT_IRON).name, slot);
}

void cmdBridge() {
  // A stone bridge across the view, and the player stood back from it.
  game::State& s = g.game;
  const int cx = (int)s.cam.px;
  const int cy = (int)s.cam.py;
  const int by = cy - 15;
  for (int x = cx - 8; x <= cx + 8; ++x)
    for (int y = by - 1; y <= by + 1; ++y) {
      if (world::isBedrock(x, y)) continue;   // the bedrock ring and off the map
      // Each loop stops on a refusal, or a block that will not break or a
      // place() over lava would spin here for good.
      uint8_t m, b2;
      while (world::height(x, y) > world::GROUND && world::mineTop(x, y, 100000, m, b2)) {}
      while (world::height(x, y) < world::GROUND && world::place(x, y, world::B_DIRT)) {}
    }
  for (int x = cx - 8; x <= cx + 8; ++x) {
    const bool pier = (x == cx - 8 || x == cx + 8);
    for (int y = by - 1; y <= by + 1; ++y) {
      if (world::isBedrock(x, y)) continue;
      if (pier) { for (int k = 0; k < 4; ++k) world::place(x, y, world::B_STONE); }
      else      { world::devSlab(x, y, world::GROUND + 3, world::GROUND + 4, world::B_STONE); }
    }
  }
  s.angle = -1.5708f;                     // face -y, along the bridge's normal
  raycast::setAngle(s.cam, s.angle);
  int slabs = 0;
  for (int x = cx - 8; x <= cx + 8; ++x)
    for (int y = by - 1; y <= by + 1; ++y)
      if (world::hasSlab(x, y)) ++slabs;
  Serial.printf("bridge: player(%d,%d,z=%.1f) deck y=%d slabs=%d pierH=%d\n",
                cx, cy, s.cam.z, by, slabs, world::height(cx - 8, by));
}

void cmdMidday() {
  game::State& s = g.game;
  s.phase = game::PH_DAY;
  s.phaseTick = game::DAY_TICKS / 3;
  for (int i = 0; i < game::MAX_MOBS; ++i) s.mobs[i].alive = false;
}

void cmdPoseMobs() {
  // One of each kind in a cleared yard in daylight: front, side and back.
  game::State& s = g.game;
  cmdMidday();
  const int px = (int)s.cam.px, py = (int)s.cam.py;
  for (int y = py - 12; y <= py + 12; ++y)
    for (int x = px - 12; x <= px + 12; ++x) {
      if (world::isBedrock(x, y)) continue;
      uint8_t dm, db;
      while (world::height(x, y) > world::GROUND && world::mineTop(x, y, 100000, dm, db)) {}
      while (world::height(x, y) < world::GROUND && world::place(x, y, world::B_DIRT)) {}
    }
  for (int k = 0; k < game::MOB_COUNT; ++k) {
    game::Mob& m = s.mobs[k];
    m = game::Mob{};
    m.alive = true;
    m.kind  = (uint8_t)k;
    m.hp    = 20;
    m.x = s.cam.px + s.cam.dx * 7.0f - s.cam.dy * (float)(k - 1) * 2.2f;
    m.y = s.cam.py + s.cam.dy * 7.0f + s.cam.dx * (float)(k - 1) * 2.2f;
    m.x = world::wrapPX(m.x); m.y = world::wrapPY(m.y);
    m.bestDist = 99.0f;
    // A destination to walk to, so the heading is genuine: toward the eye,
    // across the view, away.
    static const int8_t kPose[3][2] = { { -1, 0 }, { 0, 1 }, { 1, 0 } };
    const float fwd = kPose[k][0], side = kPose[k][1];
    const float wx = s.cam.dx * fwd - s.cam.dy * side;
    const float wy = s.cam.dy * fwd + s.cam.dx * side;
    m.hx = (int8_t)(wx * 127.0f);
    m.hy = (int8_t)(wy * 127.0f);
    m.state = game::MS_WANDER;
    m.repos = 255;                       // one long leg, no re-targeting
    m.memX  = (uint8_t)(m.x + wx * 5.0f);
    m.memY  = (uint8_t)(m.y + wy * 5.0f);
  }
  Serial.printf("mobs: 3 posed at %.1f,%.1f (front / side / back)\n", s.cam.px, s.cam.py);
}

void cmdHitAll() {
  // Flash every mob and throw the blood, held long enough to photograph.
  game::State& s = g.game;
  for (int i = 0; i < game::MAX_MOBS; ++i) {
    game::Mob& m = s.mobs[i];
    if (!m.alive) continue;
    m.hitFlash = 90;
    game::Spark sp{};
    sp.x = m.x; sp.y = m.y; sp.z = (float)m.z + 0.95f;
    sp.kind = game::SP_HIT;
    sp.mat  = 0;
    sp.mag  = 255;
    render::emit(sp);
  }
}

void cmdCraft() {
  // The craft card, stocked, with a recipe laid out: an empty grid photographs
  // as an empty grid.
  game::State& s = g.game;
  if (g.scr == app::SCR_PLAY || g.scr == app::SCR_RECIPES) {
    s.inv[world::B_PLANK] = 6;
    s.inv[world::B_STONE] = 8;
    s.inv[world::B_WOOD]  = 4;
    s.inv[world::B_COAL]  = 3;
    s.inv[world::B_IRON]  = 2;
    for (uint8_t m = 0; m < world::B_COUNT; ++m) {
      if (!s.inv[m]) continue;
      bool shown = false;
      for (int i = 0; i < game::SLOT_N; ++i)
        if (s.slot[i] == m) shown = true;
      if (shown) continue;
      for (int i = 0; i < game::SLOT_N; ++i)
        if (s.slot[i] == game::SLOT_EMPTY) { s.slot[i] = m; break; }
    }
    game::fillGrid(s, game::R_PICK_STONE);
    s.gridSel = game::GRID_FOCUS_OUT;
    g.scr = app::SCR_CRAFT;
  } else if (g.scr == app::SCR_CRAFT) {
    app::resume();
  }
}

void cmdGoTo() {
  // Stand in front of a house, then a tree, alternately, and face it.
  game::State& s = g.game;
  static int which = 0;
  const bool house = ((which++ & 1) == 0);
  // Nearest the middle of the map: the first one scanned is always hard
  // against the bedrock ring.
  int bx = -1, by = -1, best = 1 << 30;
  for (int y = 3; y < world::H - 3; ++y)
    for (int x = 3; x < world::W - 3; ++x) {
      // A trunk is a wood column with a leaf slab over or beside it.
      bool leafy = false;
      for (int k = 0; k < 5 && !leafy; ++k) {
        const int lx = x + (k == 1) - (k == 2), ly = y + (k == 3) - (k == 4);
        leafy = world::hasSlab(lx, ly) && world::slabMat(lx, ly) == world::B_LEAVES;
      }
      const bool hit = world::topMat(x, y) == world::B_WOOD
                    && world::height(x, y) >= world::GROUND + 3
                    && (house ? !leafy : leafy);
      if (!hit) continue;
      // A tree near a grass-capped rise says "blocks" better than a lawn.
      if (!house) {
        bool hill = false;
        for (int oy = -6; oy <= 6 && !hill; ++oy)
          for (int ox = -6; ox <= 6 && !hill; ++ox) {
            const int hx = x + ox, hy = y + oy;
            if (world::isBedrock(hx, hy)) continue;
            hill = world::topMat(hx, hy) == world::B_GRASS
                   && world::height(hx, hy) >= world::height(x, y) + 2;
          }
        if (!hill) continue;
      }
      const int dx = x - world::W / 2, dy = y - world::H / 2;
      if (dx * dx + dy * dy < best) { best = dx * dx + dy * dy; bx = x; by = y; }
    }
  if (bx < 0) { Serial.printf("go: nothing found\n"); return; }

  int sx = -1, sy = -1;
  const int rFar = house ? 10 : 6, rNear = house ? 6 : 4;
  for (int r = rFar; r >= rNear && sx < 0; --r)
    for (int a = 0; a < 24 && sx < 0; ++a) {
      const float th = (float)a * 0.2618f;
      const int tx = bx + (int)(cosf(th) * (float)r);
      const int ty = by + (int)(sinf(th) * (float)r);
      bool clear = true;
      for (int dy = -1; dy <= 1 && clear; ++dy)
        for (int dx = -1; dx <= 1 && clear; ++dx)
          clear = !world::isBedrock(tx + dx, ty + dy)
                  && world::height(tx + dx, ty + dy) <= world::GROUND
                  && !world::hasSlab(tx + dx, ty + dy);
      if (!clear) continue;
      sx = tx; sy = ty;
    }
  if (sx < 0) { sx = bx + 6; sy = by; }
  s.cam.px = world::wrapPX((float)sx + 0.5f);
  s.cam.py = world::wrapPY((float)sy + 0.5f);
  s.cam.z  = (float)world::groundAt(s.cam.px, s.cam.py) + raycast::EYE;
  s.eyeZ   = s.cam.z;
  s.angle  = atan2f((float)by + 0.5f - s.cam.py, (float)bx + 0.5f - s.cam.px);
  raycast::setAngle(s.cam, s.angle);
  // Tilted up for a tree, level for a house.
  s.pitch = (float)(raycast::HORIZON + (house ? 0 : 34));
  raycast::setPitch(s.cam, (int)(s.pitch + 0.5f));
  Serial.printf("go: %s at (%d,%d), standing (%d,%d)\n",
                house ? "house" : "tree", bx, by, sx, sy);
}

void cmdBench() {
  s_bench = !s_bench;
  s_benchFrames = 0;
  if (!s_bench) return;
  // A fixed seed and a fresh world, straight into the small hours with the
  // spawner primed: the frame rate that has to hold is the one with the dark
  // full to its cap.
  game::State& s = g.game;
  game::begin(s, BENCH_SEED);
  g.scr = app::SCR_PLAY;
  g.lockout = app::LOCKOUT_FRAMES;
  g.tickAccum = 0;
  g.lastUs = micros();
  s.night = 10;
  s.phase = game::PH_NIGHT;
  s.phaseTick = 0;
  s.spawnTimer = 0;
  s.maxHp = s.hp = 200;      // survive long enough to be measured
}

}  // namespace

// ---- devtools.h -------------------------------------------------------------

void begin() { shot::begin(); }

void reportBoot() {
  Serial.printf("[mem] canvas %dx%d stored %dx%d (fields %d) -> panel %dx%d  "
                "tail %d/%d rows  free %u  largest %u\n",
                render::W, render::H, render::FB_W, render::FB_ROWS,
                (int)render::YSHIFT, render::OUT_W, render::OUT_H,
                render::tailRows(), render::FB_ROWS,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  Serial.printf("[board] %s  spi %u MHz\n", hal::boardName(),
                (unsigned)(hal::panelHz() / 1000000u));
}

bool benching() { return s_bench; }

void steer(game::Input& in) {
  if (s_bench) {
    in = game::Input{};
    in.fwd = true;
    in.act = true;
    // Reverse every few seconds so it sweeps new ground.
    in.right = ((s_benchFrames / 240) & 1) != 0;
    in.left  = !in.right;
  }
  if (s_look > 0)      in.lookUp   = true;
  else if (s_look < 0) in.lookDown = true;
}

void poll() {
  touchReport();   // every loop, so a still title screen reports too
  if (s_bench) ++s_benchFrames;
  if (!Serial.available()) return;
  const int cmd = Serial.read();
  switch (cmd) {
    case 'i': cmdImmortal(); break;
    case 'k': cmdNightRing(); break;
    case 'y':
      ui::rerollSplash(micros());
      g.scr = app::SCR_TITLE;
      g.titleSel = 0;
      g.lockout = app::LOCKOUT_FRAMES;
      Serial.printf("title\n");
      break;
    case 'x': case 'z': cmdHold(cmd); break;
    case 'w':
      // Freeze the swing at a frame worth photographing.
      g.game.toolPhase = (uint8_t)((g.game.toolPhase + 3) % game::TOOL_ANIM);
      Serial.printf("swing=%d\n", (int)g.game.toolPhase);
      break;
    case 's': {
      static const char* const kName[] = { "title", "play", "pause", "craft",
                                          "recipes", "controls", "dead",
                                          "unused7", "gone", "boot", "loading",
                                          "credits", "map", "fight", "cloud" };
      static_assert(sizeof(kName) / sizeof(kName[0]) == app::SCR_COUNT,
                    "every Screen needs a screenshot name");
      shot::capture(kName[g.scr]);
      break;
    }
    case 't': cmdBridge(); break;
    case 'd': cmdMidday(); break;
    case 'm': cmdPoseMobs(); break;
    case 'h': cmdHitAll(); break;
    case 'n': app::startRun(); break;
    case 'p':
      if (g.scr == app::SCR_PLAY) { app::openPauseMenu(); g.scr = app::SCR_PAUSE; }
      else if (g.scr == app::SCR_PAUSE) { app::resume(); }
      break;
    case 'c': cmdCraft(); break;
    case 'r':
      if (g.scr == app::SCR_CRAFT) { g.book = 4; g.scr = app::SCR_RECIPES; }
      else if (g.scr == app::SCR_RECIPES) { g.scr = app::SCR_CRAFT; }
      break;
    case 'f':
      g.showFps = !g.showFps;
      Serial.printf("showfps=%d\n", (int)g.showFps);
      break;
    case 'v':
      if (g.scr == app::SCR_CONTROLS) { g.scr = g.ctrlFrom; }
      else { g.ctrlFrom = g.scr; g.scr = app::SCR_CONTROLS; }
      break;
    case 'g': cmdGoTo(); break;
    case 'l':
      // Up, then down, then let it drift home.
      s_look = (s_look == 0) ? 1 : (s_look == 1 ? -1 : 0);
      Serial.printf("look=%d horizon=%d rest=%d up=%d down=%d\n",
                    (int)s_look, (int)g.game.cam.horizon, raycast::HORIZON,
                    raycast::HORIZON + raycast::PITCH_UP,
                    raycast::HORIZON - raycast::PITCH_DOWN);
      break;
    case 'b': cmdBench(); break;
    case 'o':
      render::setColor12(!render::color12());
      Serial.printf("color12=%d\n", (int)render::color12());
      break;
    default: break;
  }
}

void musicChanged(bool on, int phase) {
  // On the transition only; every frame would drown the telemetry.
  static int8_t s_said = -1;
  if ((int8_t)on == s_said) return;
  s_said = (int8_t)on;
  Serial.printf("music=%d phase=%d\n", (int)on, phase);
}

// Frame period, average CPU and the worst, every 30 frames. The touch fields
// go last, after maxdist, which tools/read-telemetry.py's pattern ends on.
void frameDone(uint32_t frameUs, uint32_t cpuUs) {
  s_fpsSum += frameUs;
  s_cpuSum += cpuUs;
  s_txSum  += render::g_txRows;
  if (cpuUs > s_cpuMax) s_cpuMax = cpuUs;
  if (++s_fpsN < 30) return;
  const uint32_t avgFrame = s_fpsSum / (uint32_t)s_fpsN;
  const uint32_t avgCpu   = s_cpuSum / (uint32_t)s_fpsN;
  const unsigned fps = avgFrame ? (unsigned)(1000000u / avgFrame) : 0;
  int mobs = 0;
  for (int i = 0; i < game::MAX_MOBS; ++i) if (g.game.mobs[i].alive) ++mobs;
  Serial.printf("fps=%u avg_cpu_us=%u max_cpu_us=%u mobs=%d "
                "world_us=%u mobs_us=%u sky_us=%u sel_us=%u shade_us=%u "
                "heap=%u heapmax=%u "
                "present_us=%u wait_us=%u tx_rows=%u tail=%d c12=%d sfx_us=%u "
                "cast_us=%u draw_us=%u "
                "fspans=%u ftall=%u fpix=%u fseg=%u "
                "f_period_us=%u f_draw_us=%u f_present_us=%u f_tail=%u field=%u "
                "maxdist=%.1f touch=%d taps=%u tpoll_us=%u tpoll_max_us=%u\n",
                fps, (unsigned)avgCpu, (unsigned)s_cpuMax, mobs,
                (unsigned)render::g_usWorld, (unsigned)render::g_usMobs,
                (unsigned)render::g_usSky, (unsigned)render::g_usSel,
                (unsigned)render::g_usShade,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                (unsigned)render::g_usPresent, (unsigned)render::g_usWait,
                (unsigned)(s_txSum / (uint32_t)s_fpsN), render::tailRows(),
                (int)render::color12(),
                (unsigned)g_usSfx,
                // Cycles over 30 frames at 240 MHz, both cores folded together:
                // CPU-microseconds per frame, not wall clock.
                (unsigned)(render::g_cyCast / (240u * 30u)),
                (unsigned)((render::g_cyCols - render::g_cyCast) / (240u * 30u)),
                (unsigned)render::g_floorSpans, (unsigned)render::g_floorTall,
                (unsigned)render::g_floorPix, (unsigned)render::g_floorSeg,
                // The last frame's own timing (render::frameStats), for the
                // frame-time governor to come.
                (unsigned)render::frameStats().periodUs,
                (unsigned)render::frameStats().drawUs,
                (unsigned)render::frameStats().presentUs,
                (unsigned)render::frameStats().tailRows,
                (unsigned)render::frameStats().field,
                (double)render::maxDist(),
                (int)hal::touchReady(), (unsigned)ft6336::stats().taps,
                (unsigned)ft6336::stats().pollUs, (unsigned)ft6336::stats().pollMaxUs);
  render::g_floorSpans = render::g_floorTall = 0;
  render::g_floorPix = render::g_floorSeg = 0;
  render::g_cyCast = render::g_cyCols = 0;
  s_fpsSum = s_cpuSum = s_cpuMax = s_txSum = 0;
  s_fpsN = 0;
}

}  // namespace dev

#endif  // DEV_SERIAL
