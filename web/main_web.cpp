// =============================================================================
//  main_web.cpp — boot and the frame loop, in the browser
//
//  The same order as src/main.cpp, with the browser's frame clock in place of
//  loop(): the page calls frame() once per display refresh. The simulation
//  still ticks at its fixed 60 Hz inside app::frame(), whatever the refresh.
//
//  Each frame the framebuffer (480x320 in the browser), in the panel's byte order, is turned
//  into RGBA through a table and handed to the page's canvas, which the page
//  scales up with no filtering: the same exact doubling the panel gets.
//
//  The player's own pictures arrive here too: the page decodes what he picked
//  and dw_pictures_picked takes them into the frames' slots (render.h).
// =============================================================================
#include <emscripten.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app.h"
#include "../src/app_internal.h"
#include "../src/console.h"
#include "../src/game.h"
#include "../src/hal/hal.h"
#include "../src/raycast.h"
#include "../src/render.h"
#include "../src/world.h"

namespace {

uint32_t s_rgba[render::W * render::H];
uint32_t s_lut[65536];

// Panel byte order is RGB565 with its two bytes swapped (render::pack). The
// 5- and 6-bit channels are widened by repeating their top bits, so white is
// 255 and black is 0.
void buildLut() {
  for (uint32_t p = 0; p < 65536; ++p) {
    const uint32_t v = ((p >> 8) | (p << 8)) & 0xFFFF;
    const uint32_t r5 = v >> 11, g6 = (v >> 5) & 63, b5 = v & 31;
    const uint32_t r = (r5 << 3) | (r5 >> 2);
    const uint32_t g = (g6 << 2) | (g6 >> 4);
    const uint32_t b = (b5 << 3) | (b5 >> 2);
    s_lut[p] = 0xFF000000u | (b << 16) | (g << 8) | r;   // RGBA, little endian
  }
}

#ifdef DW_WEB_TEST
// What app::frame costs in the browser (simulation, drawing, HUD), summed
// since the test last read it, for the measure line in web/test_web.mjs.
double s_frameUs = 0;
int s_frameN = 0;
// What the next frame that reads ENTER does in place of a Settings or pause
// row (dw_test_arm): 1 the picture picker, 2 the music picker, 3 the console.
int s_armed = 0;
#endif

// One picture on its way from the page to its slot.
uint8_t s_pic[render::PIC_N * render::PIC_N * 3];

// ---- live play on the PC (tools/live) ------------------------------------------
// A rebuilt page reloads with the run it had: the snapshot is the seed, the
// whole game state and the whole world, and dw_restore starts a run on that
// seed and lays them back over it once loading hands over. Either half is
// dropped when the new build's layout differs (its size changed): the world
// then comes back as the seed made it, the player as a new run starts.

bool     s_runOn = false;      // a run is going: play or one of its cards
bool     s_pend = false;
uint32_t s_pendSeed = 0;
uint8_t* s_pendState = nullptr;
size_t   s_pendStateN = 0;
uint8_t* s_pendWorld = nullptr;
size_t   s_pendWorldN = 0;

const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t b64Len(size_t n) { return (n + 2) / 3 * 4; }

char* b64Put(char* o, const uint8_t* p, size_t n) {
  size_t i = 0;
  for (; i + 2 < n; i += 3) {
    const uint32_t v = (uint32_t)p[i] << 16 | (uint32_t)p[i + 1] << 8 | p[i + 2];
    *o++ = B64[v >> 18]; *o++ = B64[(v >> 12) & 63]; *o++ = B64[(v >> 6) & 63]; *o++ = B64[v & 63];
  }
  if (i < n) {
    const uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0u);
    *o++ = B64[v >> 18]; *o++ = B64[(v >> 12) & 63];
    *o++ = i + 1 < n ? B64[(v >> 6) & 63] : '=';
    *o++ = '=';
  }
  return o;
}

int b64Val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// Decodes `len` characters into a new block of exactly `want` bytes, or nullptr.
uint8_t* b64Take(const char* s, size_t len, size_t want) {
  if (len != b64Len(want)) return nullptr;
  uint8_t* out = (uint8_t*)malloc(want ? want : 1);
  if (!out) return nullptr;
  size_t k = 0;
  for (size_t i = 0; i < len; i += 4) {
    uint32_t v = 0;
    for (int j = 0; j < 4; ++j) {
      const char c = s[i + j];
      const int d = c == '=' ? 0 : b64Val(c);
      if (d < 0) { free(out); return nullptr; }
      v = v << 6 | (uint32_t)d;
    }
    const uint8_t b[3] = { (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    for (int j = 0; j < 3 && k < want; ++j) out[k++] = b[j];
  }
  return out;
}

void dropPending() {
  free(s_pendState); s_pendState = nullptr; s_pendStateN = 0;
  free(s_pendWorld); s_pendWorld = nullptr; s_pendWorldN = 0;
  s_pend = false;
}

void applyPending() {
  if (s_pendWorld) world::liveLoad(s_pendWorld, s_pendWorldN);
  if (s_pendState && s_pendStateN == sizeof(game::State))
    memcpy((void*)&app::g.game, s_pendState, sizeof(game::State));
  dropPending();
}

// A run begins as the loading screen hands over to play: the frame goes back
// on the bar there while pictures are held (game.h grantFrame).
void runStarts() {
  static app::Screen prev = app::SCR_BOOT;
  const app::Screen now = app::g.scr;
  if (prev == app::SCR_LOADING && now != app::SCR_LOADING) {
    s_runOn = true;
    if (s_pend) applyPending();
    if (render::pictureCount() > 0) game::grantFrame(app::g.game);
  }
  if (now == app::SCR_TITLE || now == app::SCR_BOOT || now == app::SCR_LOADING) s_runOn = false;
  prev = now;
}

void frame() {
  render::beginFrame();   // a no-op here: the browser stores every row
#ifdef DW_WEB_TEST
  const double t0 = emscripten_get_now();
  app::frame();
  s_frameUs += (emscripten_get_now() - t0) * 1000.0;
  ++s_frameN;
  if (s_armed && hal::buttons().confirmEdge) {
    const int what = s_armed;
    s_armed = 0;
    if (what == 1) hal::pickPictures();
    else if (what == 2) hal::pickMusic();
    else console::open();
  }
#else
  app::frame();
#endif
  runStarts();
  const uint16_t* fb = render::buildBuffer();
  static_assert(render::FB_W == render::W && render::FB_ROWS == render::H,
                "the browser stores the whole canvas");
  for (int i = 0; i < render::W * render::H; ++i) s_rgba[i] = s_lut[fb[i]];
  EM_ASM({ if (Module.dwBlit) Module.dwBlit(HEAPU8.subarray($0, $0 + $1 * $2 * 4), $1, $2); },
         s_rgba, render::W, render::H);
}

}  // namespace

// ---- the player's own pictures --------------------------------------------------
// The page decodes what he picked into Module.dwPics, each PIC_N square, three
// bytes a pixel, top row first (shell.html squarePicture), then calls
// dw_pictures_picked with how many. They replace the set held before, and the
// frame goes on his bar.

EM_JS(int, js_picture_take, (int i, uint8_t* dst, int len), {
  const p = Module.dwPics && Module.dwPics[i];
  if (!p || p.length !== len) return 0;
  HEAPU8.set(p, dst);
  return 1;
});

extern "C" EMSCRIPTEN_KEEPALIVE int dw_picture_side() { return render::PIC_N; }
extern "C" EMSCRIPTEN_KEEPALIVE int dw_picture_slots() { return render::pictureSlots(); }

// Returns how many were taken. None (nothing decoded) leaves the set held.
extern "C" EMSCRIPTEN_KEEPALIVE int dw_pictures_picked(int n) {
  int got = 0;
  for (int i = 0; i < n && got < render::pictureSlots(); ++i)
    if (js_picture_take(i, s_pic, (int)sizeof s_pic) && render::setPicture(got, s_pic)) ++got;
  if (got == 0) return 0;
  render::setPictureCount(got);
  game::grantFrame(app::g.game);
  return got;
}

// ---- live play on the PC (tools/live/live.js) -------------------------------------

// Runs one console line as the console would, and returns what it wrote to the
// log, one line each. "FAIL" leads when the line did not run.
extern "C" EMSCRIPTEN_KEEPALIVE const char* dw_exec(const char* line) {
  static char out[4096];
  console::setCapture(out + 5, sizeof out - 5);
  const bool ok = console::exec(line ? line : "");
  console::setCapture(nullptr, 0);
  memcpy(out, ok ? "OK  \n" : "FAIL\n", 5);
  return out;
}

// The run as text: DWLIVE1, then seed=, state=<bytes>:<base64> and
// world=<bytes>:<base64>, one a line. Empty when no run is going.
extern "C" EMSCRIPTEN_KEEPALIVE const char* dw_snapshot() {
  static char* text = nullptr;
  free(text);
  text = nullptr;
  if (!s_runOn) return "";
  const size_t sn = sizeof(game::State), wn = world::liveBytes();
  uint8_t* wb = (uint8_t*)malloc(wn);
  text = (char*)malloc(64 + b64Len(sn) + b64Len(wn) + 64);
  if (!wb || !text) { free(wb); free(text); text = nullptr; return ""; }
  world::liveSave(wb);
  char* o = text;
  o += sprintf(o, "DWLIVE1\nseed=%u\nstate=%u:", (unsigned)app::g.game.seed, (unsigned)sn);
  o = b64Put(o, (const uint8_t*)&app::g.game, sn);
  o += sprintf(o, "\nworld=%u:", (unsigned)wn);
  o = b64Put(o, wb, wn);
  *o++ = '\n';
  *o = 0;
  free(wb);
  return text;
}

// Takes a snapshot back: a run starts on its seed, and the state and world are
// laid over it once loading ends. Returns 0 when the text is not a snapshot.
extern "C" EMSCRIPTEN_KEEPALIVE int dw_restore(const char* text) {
  if (!text || strncmp(text, "DWLIVE1\n", 8) != 0) return 0;
  dropPending();
  bool seen = false;
  for (const char* p = text + 8; *p;) {
    const char* e = strchr(p, '\n');
    if (!e) e = p + strlen(p);
    unsigned n = 0;
    if (strncmp(p, "seed=", 5) == 0) {
      s_pendSeed = (uint32_t)strtoul(p + 5, nullptr, 10);
      seen = true;
    } else if (sscanf(p, "state=%u:", &n) == 1) {
      const char* b = strchr(p, ':') + 1;
      if (n == sizeof(game::State) && (s_pendState = b64Take(b, (size_t)(e - b), n))) s_pendStateN = n;
    } else if (sscanf(p, "world=%u:", &n) == 1) {
      const char* b = strchr(p, ':') + 1;
      if (n == world::liveBytes() && (s_pendWorld = b64Take(b, (size_t)(e - b), n))) s_pendWorldN = n;
    }
    p = *e ? e + 1 : e;
  }
  if (!seen) { dropPending(); return 0; }
  s_pend = true;
  if (console::isOpen()) console::close();
  app::startRunSeed(s_pendSeed);
  return 1;
}

#ifdef DW_WEB_TEST
// The test page only (dev/web-test, never web/dist): lets web/test_web.mjs read
// where the app is and hand the player points, so the shop and the world ender
// can be driven by keys without mining ten thousand blocks first.
extern "C" EMSCRIPTEN_KEEPALIVE int dw_test_get(int what) {
  switch (what) {
    case 0: return (int)app::g.scr;
    case 1: return (int)app::g.game.points;
    case 2: return (int)game::heldItem(app::g.game);
    case 3: return app::g.game.worldGone ? 1 : 0;
    case 4: return app::g.game.portalOn ? 1 : 0;
    case 5: {                         // chat lines on the screen
      int n = 0;
      for (int i = 0; i < game::CHAT_LINES; ++i) if (app::g.game.chat[i].ticks) ++n;
      return n;
    }
    case 6: {                         // villagers standing
      int n = 0;
      for (int i = 0; i < game::VILLAGERS; ++i) if (app::g.game.villagers[i].alive) ++n;
      return n;
    }
    case 8: return (int)app::g.game.sel;   // the hotbar slot in hand
    case 7: {                         // mean app::frame in us since the last read
      const int us = s_frameN ? (int)(s_frameUs / s_frameN) : -1;
      s_frameUs = 0; s_frameN = 0;
      return us;
    }
    case 9:  return render::pictureCount();
    case 10: {                            // frames he hung (not the shop glyph)
      int n = 0;
      for (int i = 0; i < world::frameCount(); ++i)
        if (world::frame(i).seq != world::GLYPH_SEQ) ++n;
      return n;
    }
    case 11:                              // the bar slot holding the frame, or -1
      for (int i = 0; i < game::SLOT_N; ++i)
        if (app::g.game.slot[i] == game::specialId(game::SI_FRAME)) return i;
      return -1;
    case 12: return hal::ownMusicOn() ? 1 : 0;
    case 13: return hal::musicCount();
    case 14: return console::isOpen() ? 1 : 0;
    case 15: return app::g.runOn ? 1 : 0;   // run toggled on
    case 16: return app::g.game.inShop ? 1 : 0; // in the secret shop room
    case 17: return app::g.game.standAim;       // the stand aimed at, or -1
    default: return -1;
  }
}
// In the shop room: in front of stand n (0..8) facing it at the resting
// tilt, or with -1 onto the pad, which takes him out once he has been off it.
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_stand(int n) {
  game::State& s = app::g.game;
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on) return;
  int x, y;
  float a = s.angle;
  if (n < 0) {
    world::shopCell(world::SHOP_PAD_R, world::SHOP_PAD_C, x, y);
  } else {
    const int row = world::kShopStand[n][0], col = world::kShopStand[n][1];
    // Stands on the far side (column 6) are faced along the columns; the
    // ones along the back (row 6) along the rows.
    const bool side = col == world::SHOP_ROOM_N - 1;
    world::shopCell(side ? row : row - 1, side ? col - 1 : col, x, y);
    a = side ? atan2f((float)r.ty, (float)r.tx) : atan2f((float)r.ny, (float)r.nx);
  }
  s.cam.px = (float)x + 0.5f;
  s.cam.py = (float)y + 0.5f;
  s.feetZ = r.floorZ;
  s.footZ = (float)r.floorZ;
  s.eyeZ = (float)r.floorZ + raycast::EYE;
  s.cam.z = s.eyeZ;
  s.airborne = false;
  s.angle = a;
  raycast::setAngle(s.cam, a);
  s.pitch = (float)raycast::HORIZON;
  raycast::setPitch(s.cam, raycast::HORIZON);
}
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_points(int n) {
  app::g.game.points = (uint32_t)n;
}
// The Settings rows and the pause card's Mod menu row in one hook, until they
// are in this copy: the next ENTER the game reads opens the picture picker
// (1), the music picker (2) or the console (3), from the same frame a row
// would, so the page sees the same user activation.
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_arm(int what) { s_armed = what; }
// The Settings card's music Off.
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_music_off() { hal::musicOff(); }
// A stone wall three cells ahead, square to the nearest axis, three wide and
// three high, with open air between, and the player level in the middle of his
// cell facing it: the build key then hangs the frame on the block under the
// crosshair, far enough off that the whole frame is in view above the bar.
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_wall() {
  game::State& s = app::g.game;
  const float quarter = 1.57079633f;
  s.angle = quarter * (float)lroundf(s.angle / quarter);
  raycast::setAngle(s.cam, s.angle);
  s.pitch = (float)raycast::HORIZON;
  raycast::setPitch(s.cam, raycast::HORIZON);
  const int cx = (int)s.cam.px, cy = (int)s.cam.py;
  s.cam.px = (float)cx + 0.5f;
  s.cam.py = (float)cy + 0.5f;
  const int dx = (int)lroundf(s.cam.dx), dy = (int)lroundf(s.cam.dy);
  for (int k = -1; k <= 1; ++k)
    for (int z = s.feetZ; z <= s.feetZ + 2; ++z) {
      for (int d = 1; d <= 2; ++d) {
        const int ax = cx + d * dx - k * dy, ay = cy + d * dy + k * dx;
        uint8_t m, n;
        for (int t = 0; t < 8 && world::solidAt(ax, ay, z); ++t) world::mine(ax, ay, z, 1 << 20, m, n);
      }
      world::place(cx + 3 * dx - k * dy, cy + 3 * dy + k * dx, z, world::B_STONE);
    }
}
#endif

int main() {
  buildLut();
  const bool got = render::reserve();
  hal::begin();
  raycast::init();
  if (!got) hal::fatal("NO MEMORY FOR THE FRAMEBUFFER");
  render::startTasks();   // no tasks in the browser: the inline fallback
  app::begin();
  emscripten_set_main_loop(frame, 0, false);
  return 0;
}
