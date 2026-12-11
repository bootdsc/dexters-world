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
#include "../src/sfx.h"
#include "../src/hal/hal.h"
#include "../src/hud.h"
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

// ---- the save file ---------------------------------------------------------------
// The browser keeps nothing between visits, so a run is kept as a file: the
// pause card's Save game hands it to the player as a download, and Load game
// (there and on the title) takes one back. Its own format and its own entry
// points (dw_save_export, dw_save_import); live play above is not part of it.
//
// Text, one item a line:
//   DWSAVE1
//   game=Dexter's World
//   version=<SAVE_VERSION>
//   seed=<u>   size=<world::WorldSize>   best=<u>
//   set=<sound>,<music>,<minimap>,<draw distance>,<turn step>,<run on>
//   tune=<name>:<the float's bits, 8 hex digits>        one per console tunable
//   state=<bytes>:<crc32, 8 hex digits>:<base64>         game::State
//   world=<bytes>:<crc32>:<base64>                       world::liveSave
//   pics=<count>:<side>   then count lines of   pic=<crc32>:<base64>
//   end=<crc32 of every character before this line, '\r' left out>
// A file is taken whole or not at all: every line is checked (sizes, version,
// checksums, the closing "end" and its sum over the whole text) before the run
// in play is touched, and a file that fails leaves the game exactly as it was.
// The sum leaves '\r' out so a file whose line ends a mail program changed
// still loads. The state and the world are
// this build's memory as it stands, so a build that changes either refuses an
// older file by its sizes; SAVE_VERSION is raised by hand when a change keeps
// the sizes but moves what the bytes mean.

constexpr unsigned SAVE_VERSION = 1;
constexpr int      SAVE_TUNES = 32;
constexpr size_t   PIC_BYTES = render::PIC_N * render::PIC_N * 3;

// What dw_save_import answers; web/shell.html has a sentence for each.
enum SaveResult : int { SV_OK, SV_NOT_SAVE, SV_VERSION, SV_DAMAGED, SV_BUSY, SV_MEMORY };

// A save that passed every check, held until the loading screen hands over.
struct SaveIn {
  bool      on = false;
  uint32_t  seed = 0;
  uint32_t  size = 0;
  uint32_t  best = 0;
  uint8_t*  state = nullptr;
  uint8_t*  world = nullptr;
  uint8_t*  pics = nullptr;        // picN pictures, PIC_BYTES each
  int       picN = 0;
  bool      hasKept = false;
  app::Kept kept;
  int       tuneN = 0;
  char      tuneName[SAVE_TUNES][16];
  float     tuneVal[SAVE_TUNES];
};
SaveIn s_save;
char*  s_saveText = nullptr;       // the last export, until dw_save_done

void freeSave(SaveIn& in) {
  free(in.state);
  free(in.world);
  free(in.pics);
  in = SaveIn{};
}

uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

// The sum the save's last line carries: the text in [a, b), any '\r' left out.
uint32_t crcText(const char* a, const char* b) {
  uint32_t c = 0xFFFFFFFFu;
  for (; a < b; ++a) {
    if (*a == '\r') continue;
    c ^= (uint8_t)*a;
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

// Decodes `len` characters into exactly `want` bytes at out. False for any
// other length, a character outside the alphabet, or padding out of place.
bool b64Into(const char* s, size_t len, uint8_t* out, size_t want) {
  if (len != b64Len(want)) return false;
  const size_t pad = (3 - want % 3) % 3;
  size_t k = 0;
  for (size_t i = 0; i < len; i += 4) {
    uint32_t v = 0;
    for (int j = 0; j < 4; ++j) {
      const char c = s[i + j];
      int d = b64Val(c);
      if (c == '=' && i + 4 == len && (size_t)j >= 4 - pad) d = 0;
      if (d < 0) return false;
      v = v << 6 | (uint32_t)d;
    }
    const uint8_t b[3] = { (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    for (int j = 0; j < 3 && k < want; ++j) out[k++] = b[j];
  }
  return k == want;
}

// One line of the text at a time: [p, e), without its line end. A '\r' before
// the '\n' is dropped, for a file that went through a mail program.
struct SaveLine { const char* p; const char* e; };

bool saveLine(const char*& at, SaveLine& l) {
  if (!*at) return false;
  const char* nl = strchr(at, '\n');
  l.p = at;
  l.e = nl ? nl : at + strlen(at);
  at = nl ? nl + 1 : l.e;
  if (l.e > l.p && l.e[-1] == '\r') --l.e;
  return true;
}

// True when the line starts with key ("seed="); v is then what follows it.
bool saveKey(const SaveLine& l, const char* key, const char*& v) {
  const size_t n = strlen(key);
  if ((size_t)(l.e - l.p) < n || memcmp(l.p, key, n) != 0) return false;
  v = l.p + n;
  return true;
}

// A decimal number at v, which must be followed by `stop`, or by the end of
// the line when stop is 0. v moves past both.
bool saveNum(const char*& v, const char* e, char stop, uint32_t& out) {
  if (v >= e || *v < '0' || *v > '9') return false;
  uint64_t x = 0;
  for (; v < e && *v >= '0' && *v <= '9'; ++v) {
    x = x * 10 + (uint64_t)(*v - '0');
    if (x > 0xFFFFFFFFull) return false;
  }
  if (stop) {
    if (v >= e || *v != stop) return false;
    ++v;
  } else if (v != e) {
    return false;
  }
  out = (uint32_t)x;
  return true;
}

// Eight hex digits at v, followed as saveNum's number is.
bool saveHex(const char*& v, const char* e, char stop, uint32_t& out) {
  if (e - v < 8) return false;
  uint32_t x = 0;
  for (int i = 0; i < 8; ++i, ++v) {
    const char c = *v;
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else return false;
    x = x << 4 | (uint32_t)d;
  }
  if (stop) {
    if (v >= e || *v != stop) return false;
    ++v;
  } else if (v != e) {
    return false;
  }
  out = x;
  return true;
}

// "<bytes>:<crc32>:<base64>" at v into a new block of `want` bytes.
SaveResult saveBlob(const char* v, const char* e, size_t want, uint8_t** out) {
  uint32_t n = 0, crc = 0;
  if (*out) return SV_DAMAGED;                    // the same item twice
  if (!saveNum(v, e, ':', n) || !saveHex(v, e, ':', crc)) return SV_DAMAGED;
  if (n != want) return SV_VERSION;               // another build's layout
  uint8_t* b = (uint8_t*)malloc(want ? want : 1);
  if (!b) return SV_MEMORY;
  if (!b64Into(v, (size_t)(e - v), b, want) || crc32(b, want) != crc) {
    free(b);
    return SV_DAMAGED;
  }
  *out = b;
  return SV_OK;
}

// The whole text into `in`, or the reason it is not a save this build takes.
// On any answer but SV_OK the caller frees what `in` holds.
SaveResult saveParse(const char* text, SaveIn& in) {
  const char* at = text;
  SaveLine l;
  if (!saveLine(at, l) || l.e - l.p != 7 || memcmp(l.p, "DWSAVE1", 7) != 0) return SV_NOT_SAVE;
  bool gotVersion = false, gotSeed = false, gotSize = false, gotEnd = false;
  uint32_t version = 0;
  int picsWant = -1, picsGot = 0;
  while (saveLine(at, l)) {
    if (l.e == l.p) continue;                     // a blank line
    if (gotEnd) return SV_DAMAGED;                // something after the end
    const char* v = nullptr;
    uint32_t n = 0;
    if (saveKey(l, "end=", v)) {
      uint32_t sum = 0;
      if (!saveHex(v, l.e, 0, sum) || sum != crcText(text, l.p)) return SV_DAMAGED;
      gotEnd = true;
    } else if (saveKey(l, "version=", v)) {
      if (gotVersion || !saveNum(v, l.e, 0, version)) return SV_DAMAGED;
      // Said at once: a later version's other lines may not read as this
      // one's do, and "damaged" would be the wrong word for them.
      if (version != SAVE_VERSION) return SV_VERSION;
      gotVersion = true;
    } else if (saveKey(l, "seed=", v)) {
      if (gotSeed || !saveNum(v, l.e, 0, in.seed)) return SV_DAMAGED;
      gotSeed = true;
    } else if (saveKey(l, "size=", v)) {
      if (gotSize || !saveNum(v, l.e, 0, in.size)) return SV_DAMAGED;
      if (in.size >= (uint32_t)world::WS_COUNT) return SV_VERSION;
      gotSize = true;
    } else if (saveKey(l, "best=", v)) {
      if (!saveNum(v, l.e, 0, n)) return SV_DAMAGED;
      in.best = n;
    } else if (saveKey(l, "set=", v)) {
      uint32_t f[6];
      for (int i = 0; i < 6; ++i)
        if (!saveNum(v, l.e, i < 5 ? ',' : 0, f[i])) return SV_DAMAGED;
      in.kept.sound = f[0] != 0;
      in.kept.music = f[1] != 0;
      in.kept.map   = f[2] != 0;
      in.kept.dist  = f[3] > 1000 ? 0 : (int)f[3];
      in.kept.turn  = f[4] > 1000 ? 0 : (int)f[4];
      in.kept.runOn = f[5] != 0;
      in.hasKept = true;
    } else if (saveKey(l, "tune=", v)) {
      const char* colon = (const char*)memchr(v, ':', (size_t)(l.e - v));
      uint32_t bits = 0;
      if (!colon || colon == v) return SV_DAMAGED;
      const size_t len = (size_t)(colon - v);
      const char* h = colon + 1;
      if (!saveHex(h, l.e, 0, bits)) return SV_DAMAGED;
      // A tunable this build does not have (a longer name, or more of them
      // than it holds) is passed over: game::setTune would refuse it anyway.
      if (len < sizeof in.tuneName[0] && in.tuneN < SAVE_TUNES) {
        memcpy(in.tuneName[in.tuneN], v, len);
        in.tuneName[in.tuneN][len] = 0;
        memcpy(&in.tuneVal[in.tuneN], &bits, sizeof bits);
        ++in.tuneN;
      }
    } else if (saveKey(l, "state=", v)) {
      const SaveResult r = saveBlob(v, l.e, sizeof(game::State), &in.state);
      if (r != SV_OK) return r;
    } else if (saveKey(l, "world=", v)) {
      const SaveResult r = saveBlob(v, l.e, world::liveBytes(), &in.world);
      if (r != SV_OK) return r;
    } else if (saveKey(l, "pics=", v)) {
      uint32_t side = 0;
      if (picsWant >= 0 || !saveNum(v, l.e, ':', n) || !saveNum(v, l.e, 0, side)) return SV_DAMAGED;
      if (side != (uint32_t)render::PIC_N || n > (uint32_t)render::pictureSlots()) return SV_VERSION;
      picsWant = (int)n;
      if (n) {
        in.pics = (uint8_t*)malloc((size_t)n * PIC_BYTES);
        if (!in.pics) return SV_MEMORY;
      }
    } else if (saveKey(l, "pic=", v)) {
      uint32_t crc = 0;
      if (picsGot >= picsWant || !saveHex(v, l.e, ':', crc)) return SV_DAMAGED;
      uint8_t* dst = in.pics + (size_t)picsGot * PIC_BYTES;
      if (!b64Into(v, (size_t)(l.e - v), dst, PIC_BYTES) || crc32(dst, PIC_BYTES) != crc) return SV_DAMAGED;
      ++picsGot;
    }
    // Any other line is one a later build added: passed over.
  }
  if (!gotEnd) return SV_DAMAGED;                 // cut short
  if (!gotVersion) return SV_DAMAGED;
  if (!gotSeed || !gotSize || !in.state || !in.world) return SV_DAMAGED;
  if (picsWant > 0 && picsGot != picsWant) return SV_DAMAGED;
  if (!world::liveCheck(in.world, world::liveBytes())) return SV_VERSION;
  in.picN = picsWant > 0 ? picsWant : 0;
  return SV_OK;
}

// The save over the run the loading screen just made on its seed and at its
// size: the world, the player, his pictures, the Settings and best night, the
// console tunables. Then the pause card, where the save was made, with the
// world frozen behind it: play goes on when he says so.
void applySave() {
  world::liveLoad(s_save.world, world::liveBytes());
  memcpy((void*)&app::g.game, s_save.state, sizeof(game::State));
  if (s_save.picN > 0) {
    int got = 0;
    for (int i = 0; i < s_save.picN; ++i)
      if (render::setPicture(got, s_save.pics + (size_t)i * PIC_BYTES)) ++got;
    render::setPictureCount(got);
  }
  // The Settings as the file has them, or as they stand for a file without
  // that line; the best night only ever goes up (app::keep). Then the
  // tunables, over the turn speed the Settings just set.
  app::Kept k = app::kept();
  if (s_save.hasKept) k = s_save.kept;
  k.best = s_save.best;
  app::keep(k);
  for (int i = 0; i < s_save.tuneN; ++i) game::setTune(s_save.tuneName[i], s_save.tuneVal[i]);
  freeSave(s_save);
  app::openPauseMenu();
  app::go(app::SCR_PAUSE);
}

// A run begins as the loading screen hands over to play: the frame goes back
// on the bar there while pictures are held (game.h grantFrame).
void runStarts() {
  static app::Screen prev = app::SCR_BOOT;
  const app::Screen now = app::g.scr;
  if (prev == app::SCR_LOADING && now != app::SCR_LOADING) {
    s_runOn = true;
    if (s_pend) applyPending();
    if (s_save.on) applySave();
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
  freeSave(s_save);       // a save file still waiting gives way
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

// ---- the save file (web/shell.html, Module.dwFiles) ---------------------------------

// The most text a save of this build can be, for the page to refuse a file
// that could not be one before it reads it.
extern "C" EMSCRIPTEN_KEEPALIVE int dw_save_max() {
  return (int)(4096 + SAVE_TUNES * 48 + b64Len(sizeof(game::State)) + b64Len(world::liveBytes()) +
               (size_t)render::pictureSlots() * (b64Len(PIC_BYTES) + 32));
}

// The run in play as a save file's text (the format is above, by SaveIn), or
// "" when no run is going or there is no memory for it. The text is the
// page's until it calls dw_save_done.
extern "C" EMSCRIPTEN_KEEPALIVE const char* dw_save_export() {
  free(s_saveText);
  s_saveText = nullptr;
  if (!s_runOn) return "";
  const size_t sn = sizeof(game::State), wn = world::liveBytes();
  const int pn = render::pictureCount();
  const int tn = game::tuneCount() < SAVE_TUNES ? game::tuneCount() : SAVE_TUNES;
  const size_t cap = 4096 + SAVE_TUNES * 48 + b64Len(sn) + b64Len(wn) +
                     (size_t)pn * (b64Len(PIC_BYTES) + 32);
  uint8_t* wb = (uint8_t*)malloc(wn);
  char* text = (char*)malloc(cap);
  if (!wb || !text) { free(wb); free(text); return ""; }
  world::liveSave(wb);
  const app::Kept k = app::kept();
  char* o = text;
  o += sprintf(o, "DWSAVE1\ngame=Dexter's World\nversion=%u\nseed=%u\nsize=%u\nbest=%u\n",
               SAVE_VERSION, (unsigned)app::g.game.seed, (unsigned)world::worldSize(), (unsigned)k.best);
  o += sprintf(o, "set=%d,%d,%d,%d,%d,%d\n", k.sound ? 1 : 0, k.music ? 1 : 0, k.map ? 1 : 0,
               k.dist < 0 ? 0 : k.dist, k.turn < 0 ? 0 : k.turn, k.runOn ? 1 : 0);
  for (int i = 0; i < tn; ++i) {
    const game::TuneInfo& t = game::tuneInfo(i);
    uint32_t bits = 0;
    memcpy(&bits, t.value, sizeof bits);
    if (strlen(t.name) < sizeof s_save.tuneName[0]) o += sprintf(o, "tune=%s:%08x\n", t.name, (unsigned)bits);
  }
  o += sprintf(o, "state=%u:%08x:", (unsigned)sn, (unsigned)crc32((const uint8_t*)&app::g.game, sn));
  o = b64Put(o, (const uint8_t*)&app::g.game, sn);
  o += sprintf(o, "\nworld=%u:%08x:", (unsigned)wn, (unsigned)crc32(wb, wn));
  o = b64Put(o, wb, wn);
  *o++ = '\n';
  free(wb);
  if (pn > 0) {
    o += sprintf(o, "pics=%d:%d\n", pn, render::PIC_N);
    for (int i = 0; i < pn; ++i) {
      const uint8_t* p = render::picture(i);
      o += sprintf(o, "pic=%08x:", (unsigned)crc32(p, PIC_BYTES));
      o = b64Put(o, p, PIC_BYTES);
      *o++ = '\n';
    }
  }
  o += sprintf(o, "end=%08x\n", (unsigned)crcText(text, o));
  *o = 0;
  s_saveText = text;
  return text;
}

extern "C" EMSCRIPTEN_KEEPALIVE void dw_save_done() {
  free(s_saveText);
  s_saveText = nullptr;
}

// Takes a save file's text: a SaveResult. Nothing changes unless it is SV_OK;
// then a run starts on the save's seed at its size, and the save is laid over
// it once loading ends (applySave), on the pause card.
extern "C" EMSCRIPTEN_KEEPALIVE int dw_save_import(const char* text) {
  if (!text) return SV_NOT_SAVE;
  if (app::g.scr == app::SCR_BOOT || app::g.scr == app::SCR_LOADING) return SV_BUSY;
  SaveIn in;
  const SaveResult r = saveParse(text, in);
  if (r != SV_OK) {
    freeSave(in);
    return r;
  }
  dropPending();
  freeSave(s_save);
  s_save = in;
  s_save.on = true;
  if (console::isOpen()) console::close();
  world::setNextSize((world::WorldSize)s_save.size);
  app::startRunSeed(s_save.seed);
  return SV_OK;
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
    case 18: return (int)world::worldSize();    // web/test_save.mjs, from here on
    case 19: return ui::minimap() ? 1 : 0;
    case 20: return (int)app::g.game.phase;
    case 21: return app::g.ultraOn ? 1 : 0;     // ultra speed on (two quick run presses)
    // tools/press_map.mjs: the player's world cell, the world map's middle
    // cell and its zoom step.
    case 22: return (int)floorf(world::worldPX(app::g.game.cam.px));
    case 23: return (int)floorf(world::worldPY(app::g.game.cam.py));
    case 24: return (int)floorf(app::g.map.cx);
    case 25: return (int)floorf(app::g.map.cy);
    case 26: return app::g.map.zoom;
    case 27: return world::worldCells();
    case 28: return (int)app::g.game.seed;      // the run's seed (DEFAULT_SEED for a new game)
    case 29:
    case 30: {                                  // the shop's way in, as the map marks it; -1 if none
      float sx, sy;
      if (!ui::mapShop(sx, sy)) return -1;
      return (int)floorf(what == 29 ? sx : sy);
    }
    // The fight mode: phase, opponents beaten, round, the two healths, the
    // moves list up, the player's act and power, shots in flight, his x.
    case 31: return (int)app::g.fight.phase;
    case 32: return (int)app::g.fight.kos;
    case 33: return (int)app::g.fight.round;
    case 34: return (int)app::g.fight.p.hp;
    case 35: return (int)app::g.fight.e.hp;
    case 36: return app::g.fightPaused ? 1 : 0;
    case 37: return (int)app::g.fight.p.act;
    case 38: return (int)app::g.fight.p.power;
    case 39: {
      int n = 0;
      for (const fight::Shot& sh : app::g.fight.shots) n += sh.kind != fight::SH_NONE && sh.fromPlayer;
      return n;
    }
    case 40: return (int)app::g.fight.p.x;
    case 41: return (int)app::fightBest();
    case 42: return sfx::shopMusicOn() ? 1 : 0;   // the shop's tune is playing
    case 43: return app::g.game.inShop ? 1 : 0;
    case 44: {                                    // piglets in the air
      int n = 0;
      for (const fight::Shot& sh : app::g.fight.shots) n += sh.kind == fight::SH_PIG;
      return n;
    }
    // The land the player stands in, a world::Kingdom (tools/realm_shots.mjs).
    case 46: return world::townParts();
    case 47: return (int)game::ride().on;
    case 52: return (int)app::g.cloud.phase;
    case 53: return (int)app::g.cloud.score;
    case 54: return (int)app::g.cloud.y;
    case 55: return cloud::gateGapY(app::g.cloud, app::g.cloud.next);
    case 56: return (int)app::cloudBest();
    case 48: return (int)(app::g.game.footZ * 10.0f);
    case 49: return (int)game::ride().flap;
    case 50: return game::ride().cloud ? 1 : 0;
    case 51: return app::g.game.airborne ? 1 : 0;
    case 45: return (int)world::kingdomAt((int)app::g.game.cam.px, (int)app::g.game.cam.py);
    default: return -1;
  }
}
// The fight mode, for its press test: the opponent's health set outright, so
// a knock-out does not hang on the luck of a fight; and the player's.
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_fight_hp(int player, int foe) {
  if (player > 0) app::g.fight.p.hp = (int16_t)player;
  if (foe > 0) app::g.fight.e.hp = (int16_t)foe;
}
// Brings on the opponent of a round now (3 is the pig).
extern "C" EMSCRIPTEN_KEEPALIVE void dw_test_fight_round(int round) { fight::skipTo(app::g.fight, round); }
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
