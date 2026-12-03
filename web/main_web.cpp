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

// A run begins as the loading screen hands over to play: the frame goes back
// on the bar there while pictures are held (game.h grantFrame).
void runStarts() {
  static app::Screen prev = app::SCR_BOOT;
  const app::Screen now = app::g.scr;
  if (prev == app::SCR_LOADING && now != app::SCR_LOADING && render::pictureCount() > 0)
    game::grantFrame(app::g.game);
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
    case 10: return world::frameCount();  // frames hung in the world
    case 11:                              // the bar slot holding the frame, or -1
      for (int i = 0; i < game::SLOT_N; ++i)
        if (app::g.game.slot[i] == game::specialId(game::SI_FRAME)) return i;
      return -1;
    case 12: return hal::ownMusicOn() ? 1 : 0;
    case 13: return hal::musicCount();
    case 14: return console::isOpen() ? 1 : 0;
    default: return -1;
  }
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
