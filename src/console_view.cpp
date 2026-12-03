// =============================================================================
//  console_view.cpp -- the mod console's overlay (docs/UI_SPEC.md section 6)
//
//  Drawn by the app after the HUD, every frame the console is open, over the
//  live 3D view: a see-through log of 7 lines and the input line, rows 0 to 143
//  (45% of the 320-row canvas). Everything is in logical 480x320 pixels with
//  every x and width even, so the board (every other column stored) and the
//  browser show the same picture.
//
//  Text is font5x14, drawn here straight into the framebuffer through
//  render.h's row and column helpers: a font column is 2 logical px (one
//  stored column on the board), a row is one logical row, so a glyph is the
//  spec's 10 x 14 on every build whatever render::text draws. Lines are laid
//  out by measured width, never by counting characters; console::LINE_CHARS is
//  sized so a log line fits the 464 px row at the widest advance (12 px).
// =============================================================================
#include "console.h"

#include <string.h>

#include "font5x14.h"
#include "render.h"

// The diagnostics plate (the HUD engineer), for the diag command, when hud.h
// is in the tree.
#if defined(__has_include)
#if __has_include("hud.h")
#include "hud.h"
#define DW_CONSOLE_HUD 1
#endif
#endif
#ifndef DW_CONSOLE_HUD
#define DW_CONSOLE_HUD 0
#endif

// The unit model (render::setUnit) may leave the tree once every 2D caller
// works in logical pixels; this overlay needs a unit of 1 either way.
// Qualified lookup finds render's own setUnit and unit while they exist, and
// these only when they do not ([namespace.qual]: a using-directive is followed
// only when the namespace itself has no such name).
namespace console_view_fallback {
inline void setUnit(int) {}
inline int  unit() { return 1; }
}  // namespace console_view_fallback
namespace render { using namespace console_view_fallback; }

namespace console {
namespace {

// UI_SPEC 2.1 tokens.
constexpr uint16_t LINE       = render::pack(0x3a, 0x3a, 0x3a);
constexpr uint16_t FAINT      = render::pack(0x5a, 0x5a, 0x5a);
constexpr uint16_t GRAY       = render::pack(0x8a, 0x8a, 0x8a);
constexpr uint16_t TEXT       = render::pack(0xd0, 0xd0, 0xd0);
constexpr uint16_t TEXT_HI    = render::pack(0xe0, 0xe0, 0xe0);
constexpr uint16_t GREEN_GLOW = render::pack(0x7d, 0xcf, 0x7d);
constexpr uint16_t YELLOW     = render::pack(0xff, 0xe0, 0x66);
constexpr uint16_t CUTOUT     = render::pack(0x0a, 0x0a, 0x0a);   // BG: a glyph cut from the caret

// UI_SPEC 6, logical pixels.
constexpr int AREA_H   = 144;   // rows 0..143
constexpr int LOG_ROWS = 7;
constexpr int LOG_X    = 8;
constexpr int LOG_Y    = 6;
constexpr int LOG_STEP = 16;
constexpr int LOG_W    = 464;   // x 8..471
constexpr int STRIP_Y  = 118;
constexpr int STRIP_H  = 25;
constexpr int IN_Y     = 124;
constexpr int PROMPT_X = 8;
constexpr int TEXT_X   = 22;
constexpr int FIELD_W  = 440;   // typed text scrolls left past this
constexpr int HINT_R   = 472;   // "Tab completes", right-aligned here
constexpr int CARET_W  = 2;
constexpr int CARET_H  = 14;
constexpr int GAP      = 2;     // the space between two glyphs, both fonts

int s_first = 0;   // the first input character shown

// ---- font5x14 --------------------------------------------------------------------

int glyph(char ch) {
  if (ch < FONT14_FIRST || ch > FONT14_LAST) ch = '?';
  return ch - FONT14_FIRST;
}

// The pen advance of s in logical px: where a glyph after it would start.
int pen(const char* s) {
  int w = 0;
  for (; *s; ++s) w += 2 * kFont5x14Adv[glyph(*s)];
  return w;
}

// The inked width of s: its advance less the gap after the last glyph.
int width(const char* s) { return *s ? pen(s) - GAP : 0; }

// Writes the set bits of each glyph column into the stored pixels of the
// current field, clipped to the canvas.
void draw(int x, int y, const char* s, uint16_t c) {
  for (; *s; ++s) {
    const int g = glyph(*s);
    for (int col = 0; col < FONT14_W; ++col) {
      const uint16_t bits = kFont5x14[g][col];
      const int lx = x + 2 * col;
      if (!bits || lx < 0 || lx + 1 >= render::W) continue;
      const int c0 = render::colOf(lx), c1 = render::colOf(lx + 1);
      const int y0 = y < 0 ? 0 : y;
      const int y1 = y + FONT14_H > render::H ? render::H : y + FONT14_H;
      for (int yy = render::fieldStart(y0); yy < y1; yy += render::RSTEP) {
        if (!(bits & (1u << (yy - y)))) continue;
        uint16_t* row = render::rowAt(yy);
        row[c0] = c;
        row[c1] = c;
      }
    }
    x += 2 * kFont5x14Adv[g];
  }
}

// s cut (in place) to the longest prefix no wider than w.
void fit(char* s, int w) {
  int n = (int)strlen(s);
  while (n > 0 && width(s) > w) s[--n] = 0;
}

uint16_t colorOf(Kind k) {
  switch (k) {
    case Kind::Echo:  return GRAY;      // and it starts with "> "
    case Kind::Error: return YELLOW;    // and it starts with "error:"
    case Kind::Info:  return GRAY;
    default:          return TEXT;
  }
}

void drawLog() {
  if (viewRows() != LOG_ROWS) setViewRows(LOG_ROWS);
  Line lines[LOG_ROWS];
  const int n = visibleLines(lines, LOG_ROWS);
  if (n == 0) {
    draw(LOG_X, LOG_Y + LOG_STEP * (LOG_ROWS - 1), "Type help for the commands.", GRAY);
    return;
  }
  char buf[LINE_CHARS + 1];
  for (int i = 0; i < n; ++i) {
    const int row = LOG_ROWS - n + i;   // bottom-aligned, newest lowest
    strncpy(buf, lines[i].text, LINE_CHARS);
    buf[LINE_CHARS] = 0;
    fit(buf, LOG_W);
    draw(LOG_X, LOG_Y + LOG_STEP * row, buf, colorOf(lines[i].kind));
  }
}

void drawInput() {
  draw(PROMPT_X, IN_Y, ">", GREEN_GLOW);
  const char* in = inputText();
  const int len = inputLength();
  const int cur = cursor();
  if (len == 0) {
    static const char kHint[] = "Tab completes";
    draw(HINT_R - width(kHint), IN_Y, kHint, FAINT);
  }

  // Scroll so the caret stays in the field, as little as possible: back to
  // the caret if it went left of the first character, forward until the text
  // up to the caret fits, and back again while more of the start would fit.
  char buf[INPUT_CHARS + 1];
  auto spanTo = [&](int from, int to) {   // the pen width of in[from..to)
    const int n = to - from;
    memcpy(buf, in + from, (size_t)n);
    buf[n] = 0;
    return pen(buf);
  };
  if (s_first > cur) s_first = cur;
  if (s_first > len) s_first = len;
  while (s_first < cur && spanTo(s_first, cur) + CARET_W > FIELD_W) ++s_first;
  while (s_first > 0 && spanTo(s_first - 1, len) + CARET_W <= FIELD_W) --s_first;

  const int x = (TEXT_X + spanTo(s_first, cur)) & ~1;   // where the caret's glyph starts
  memcpy(buf, in + s_first, (size_t)(len - s_first));
  buf[len - s_first] = 0;
  fit(buf, FIELD_W);
  draw(TEXT_X, IN_Y, buf, TEXT_HI);
  if (!caretOn()) return;
  // At the end of the line: the bar, a gap after the last glyph (UI_SPEC 6).
  if (cur >= len) {
    render::rect(cur > s_first ? x : TEXT_X + GAP, IN_Y, CARET_W, CARET_H, TEXT_HI);
    return;
  }
  // Inside the line a 2 px bar reads as one more stroke of the glyphs either
  // side, so the caret is a block over the character it stands before, the
  // character cut out of it, as a terminal shows it.
  const char ch[2] = {in[cur], 0};
  const int w = (width(ch) + 2 * GAP + 1) & ~1;
  render::rect(x - GAP, IN_Y, w, CARET_H, TEXT_HI);
  draw(x, IN_Y, ch, CUTOUT);
}

// ---- the commands' links to the renderer and the HUD ------------------------------
//
// Made here, in the file only drawing builds compile, so the host tests link
// the commands without a renderer. A static initialiser: no call for the app.
bool frameTiming(uint32_t* period, uint32_t* draw, uint32_t* wire) {
  const render::FrameStats& st = render::frameStats();
  *period = st.periodUs;
  *draw = st.drawUs;
  *wire = st.presentUs;
  return st.periodUs > 0;
}

struct LinkRenderer {
  LinkRenderer() {
    RenderHooks h = {};
    h.setMaxDist = render::setMaxDist;
    h.maxDist = render::maxDist;
    h.setDistOverride = render::setDistOverride;
    h.frameTiming = frameTiming;
#if DW_CONSOLE_HUD && (defined(DEV_SERIAL) || defined(DW_DEV))
    // Diagnostics are dev build only (UI_SPEC 7): elsewhere the hooks stay
    // null and diag answers that the plate is not in this build.
    h.setDiagnostics = ui::setDiagnostics;
    h.diagnostics = ui::diagnostics;
#endif
    setRenderHooks(h);
  }
} s_linkRenderer;

}  // namespace

void drawOverlay() {
  if (!isOpen()) return;
  const int unitWas = render::unit();
  render::setUnit(1);   // rect and dim in logical pixels

  render::dim(0, 0, render::OUT_W, AREA_H, 48);
  render::dim(0, STRIP_Y, render::OUT_W, STRIP_H, 160);
  render::rect(0, AREA_H - 1, render::OUT_W, 1, LINE);
  drawLog();
  drawInput();

  render::setUnit(unitWas);
}

}  // namespace console
