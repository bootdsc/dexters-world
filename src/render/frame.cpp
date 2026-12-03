// =============================================================================
//  render/frame.cpp — the framebuffer, and getting it onto the panel
//
//  The panel is 480x320 at two bytes a pixel: 307,200 bytes a whole picture,
//  61.4 ms on the wire at 40 MHz, and the clock cannot go higher. So the frame
//  rate comes from sending less, and from sending while the next frame draws.
//
//  The board stores the logical 480x320 canvas as 240 columns and one field of
//  160 rows (render.h, the framebuffer model). A frame is one field: stored row
//  r goes to panel row 2r + field as one whole 480 px row, each stored pixel
//  doubled across. That is 153,600 bytes, 30.7 ms, half the old frame, for twice
//  the old vertical resolution once the other field has gone out. The rows of
//  a field are not adjacent on the panel, so each row gets its own window.
//
//  The wire reads two small DMA strips, never the framebuffer, so the buffer is
//  free the moment the last strip that needs it is FILLED. There is no room for
//  a second field buffer, but there is room for part of one: the frame tail, a
//  copy of some of the stored rows. present() copies those rows into it; the
//  other rows (the head) are filled into strips straight from the framebuffer,
//  and once they are, the drawing task has the buffer back. The tail then goes
//  out of the copy while the next field is drawn. With a full tail there is no
//  head, and the whole transfer overlaps the drawing.
//
//  Every stored row is sent every frame. The old dirty-row skipping compared a
//  row with the last frame's copy of it, and consecutive fields hold different
//  rows, so it is gone rather than half right.
//
//  12-bit color (off by default, 'o' in the dev build) sends two pixels in
//  three bytes instead of four, dithered 2x2 (Bayer 0 2 / 3 1) over the doubled
//  pixel pair and the field's row parity, so the fog does not band.
//
//  The streaming runs in its own task on core 0 beside the column worker, and
//  sleeps on a timer for each strip rather than spinning on the bus, so the
//  worker has the core between strips. On the host no task is started and the
//  same code runs inline, which is what test/test_render checks. Built with
//  -D DW_INLINE_OUTPUT the board does the same.
// =============================================================================
#include "internal.h"

#include <esp_heap_caps.h>

#include "../hal/hal.h"

#if defined(ESP_PLATFORM)
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#endif

#ifndef MALLOC_CAP_8BIT
#define MALLOC_CAP_8BIT 0
#endif

namespace render {

uint16_t* g_fb = nullptr;
int       g_field = 0;

#ifdef DEV_SERIAL
uint32_t g_txRows = 0;
#endif

void beginFrame() { if (YSHIFT) g_field ^= 1; governorTick(); }
void setField(int f) { g_field = f & 1; }

void setMaxDist(float d) {
  if (!(d >= 2.0f)) d = 2.0f;                    // NaN lands here too
  if (d > raycast::MAX_DIST_CAP) d = raycast::MAX_DIST_CAP;
  raycast::g_maxDist = d;
}
float maxDist() { return raycast::g_maxDist; }

// One panel row per strip on an interlaced build, where every row needs its own
// window; four rows under one window otherwise. Sized for 16-bit, the larger.
constexpr int FR_STRIP_ROWS = YSHIFT ? 1 : 4;
constexpr int FR_STRIP_PX   = OUT_W * FR_STRIP_ROWS;

static uint16_t* s_frStrip[2] = { nullptr, nullptr };
static int       s_frStripIdx = 0;

#ifndef DW_COLOR12
#define DW_COLOR12 0
#endif
static bool s_frC12Want   = DW_COLOR12 != 0;
static int  s_frBits      = 16;         // this frame's depth
static int  s_frPanelBits = 16;         // what the panel is set to
static int  s_frSendField = 0;          // the field being sent

// 12-bit: per 5- or 6-bit value, the four 4-bit levels of the 2x2 Bayer cell,
// one nibble each (cell index b = 0..3, at bits 4b). Each mean is the 565 value
// to within an eighth of a 4-bit level.
static uint16_t s_q5[32], s_q6[64];
static void buildDither() {
  for (int v = 0; v < 64; ++v) {
    uint16_t p5 = 0, p6 = 0;
    for (int b = 0; b < 4; ++b) {
      const int q5 = (v * 60 + 15) / 31;       // 0..60: quarter steps of a level
      const int q6 = (v * 60 + 31) / 63;
      int l5 = (q5 + b) >> 2, l6 = (q6 + b) >> 2;
      if (l5 > 15) l5 = 15;
      if (l6 > 15) l6 = 15;
      p5 = (uint16_t)(p5 | (l5 << (4 * b)));
      p6 = (uint16_t)(p6 | (l6 << (4 * b)));
    }
    if (v < 32) s_q5[v] = p5;
    s_q6[v] = p6;
  }
}

// The tail: s_frTop stored rows from the top of the field, then s_frBot from
// the bottom (the HUD), s_frTailRows in all.
static uint16_t* s_frTail      = nullptr;
static int       s_frTailRows  = 0;
static int       s_frTop       = 0;
static int       s_frBot       = 0;
static int       s_frBotCap    = 0;

static uint32_t s_frRowsSent = 0;           // stored rows, last frame
static bool     s_frOpen = false;           // the bus is held

static FrameStats s_stats = {};
#if defined(ESP_PLATFORM)
static int64_t s_lastStart = 0, s_lastEnd = 0;
#endif

#if defined(ESP_PLATFORM)
static TaskHandle_t       s_frTask  = nullptr;
static SemaphoreHandle_t  s_frGo    = nullptr;   // a field is ready to send
static SemaphoreHandle_t  s_frFree  = nullptr;   // its head is in strips
static SemaphoreHandle_t  s_frDone  = nullptr;   // all of it is in strips
static esp_timer_handle_t s_frTimer = nullptr;
static bool               s_frArmed = false;

static void frOnTimer(void*) {
  if (s_frTask) xTaskNotifyGive(s_frTask);
}

static inline bool frInTask() {
  return s_frTask && xTaskGetCurrentTaskHandle() == s_frTask;
}
#endif

// Waits for the strip in flight. In the streamer it first sleeps until the
// timer says the strip should be done, so core 0 is free meanwhile.
static void frWaitIdle() {
#if defined(ESP_PLATFORM)
  if (s_frArmed && frInTask()) {
    s_frArmed = false;
    if (hal::panelBusy()) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
  }
#endif
  hal::panelWait();
}

static void frWrite(const uint16_t* px, uint32_t bytes) {
  if (s_frBits == 12) hal::panelWriteBytes((const uint8_t*)px, bytes);
  else                hal::panelWrite(px, bytes / 2);
#if defined(ESP_PLATFORM)
  if (s_frTimer && frInTask()) {
    const uint64_t us = (uint64_t)bytes * 8u * 1000000u / hal::panelHz();
    esp_timer_stop(s_frTimer);            // not running is fine
    ulTaskNotifyTake(pdTRUE, 0);          // drop a stale wake from the last strip
    if (us > 60 && esp_timer_start_once(s_frTimer, us - 30) == ESP_OK) s_frArmed = true;
  }
#endif
}

// One stored row as one 480 px panel row, 16-bit: each stored pixel twice
// across on the board, as it is in the browser layout.
static inline uint32_t frFill16(uint8_t* d, const uint16_t* sp) {
  if (XSHIFT) {
    uint32_t* o = (uint32_t*)d;
    for (int x = 0; x < FB_W; ++x) {
      const uint32_t p = sp[x];
      o[x] = p | (p << 16);                // the pixel, twice, one store
    }
  } else {
    memcpy(d, sp, (size_t)FB_W * 2);
  }
  return (uint32_t)OUT_W * 2;
}

// The same at 12 bits: panel pixel pairs in three bytes, R G B R G B nibbles.
// The Bayer cell index is 0 / 2 across an even panel row and 3 / 1 across an
// odd one, so the two fields together make the whole 2x2 cell.
static inline uint32_t frFill12(uint8_t* d, const uint16_t* sp, int prow) {
  const int se = (prow & 1) ? 12 : 0, so = (prow & 1) ? 4 : 8;
  constexpr int PAIRS = OUT_W / 2;
  for (int i = 0; i < PAIRS; ++i) {
    const uint32_t pe = XSHIFT ? sp[i] : sp[2 * i];
    const uint32_t po = XSHIFT ? sp[i] : sp[2 * i + 1];
    const uint32_t ve = ((pe >> 8) | (pe << 8)) & 0xFFFF;     // native 565
    const uint32_t vo = ((po >> 8) | (po << 8)) & 0xFFFF;
    const uint32_t Re = (s_q5[ve >> 11] >> se) & 15u;
    const uint32_t Ge = (s_q6[(ve >> 5) & 63] >> se) & 15u;
    const uint32_t Be = (s_q5[ve & 31] >> se) & 15u;
    const uint32_t Ro = (s_q5[vo >> 11] >> so) & 15u;
    const uint32_t Go = (s_q6[(vo >> 5) & 63] >> so) & 15u;
    const uint32_t Bo = (s_q5[vo & 31] >> so) & 15u;
    *d++ = (uint8_t)((Re << 4) | Ge);
    *d++ = (uint8_t)((Be << 4) | Ro);
    *d++ = (uint8_t)((Go << 4) | Bo);
  }
  return (uint32_t)PAIRS * 3;
}

// Sends n stored rows starting at stored row r0, read from src (r0's copy,
// FB_W apart), as panel rows (r << YSHIFT) + field.
static void frSend(const uint16_t* src, int r0, int n) {
  const int fo = YSHIFT ? s_frSendField : 0;
  if (!YSHIFT) {
    frWaitIdle();
    hal::panelWindow(0, r0, OUT_W, n);
  }
  for (int r = 0; r < n; r += FR_STRIP_ROWS) {
    const int k = (n - r < FR_STRIP_ROWS) ? n - r : FR_STRIP_ROWS;
    uint8_t* d = (uint8_t*)s_frStrip[s_frStripIdx];
    uint32_t bytes = 0;
    for (int i = 0; i < k; ++i) {
      const uint16_t* sp = src + (size_t)(r + i) * FB_W;
      const int prow = ((r0 + r + i) << YSHIFT) + fo;
      bytes += (s_frBits == 12) ? frFill12(d + bytes, sp, prow) : frFill16(d + bytes, sp);
    }
    frWaitIdle();
    if (YSHIFT) hal::panelWindow(0, ((r0 + r) << YSHIFT) + fo, OUT_W, 1);
    frWrite((const uint16_t*)d, bytes);
    s_frStripIdx ^= 1;
  }
}

// Copies the tail rows out of the framebuffer and fixes what this frame sends.
// Runs on the drawing task, so the framebuffer cannot change under it.
static void frPrepare() {
  const int bits = s_frC12Want ? 12 : 16;
  if (bits != s_frBits) s_frBits = bits;
  s_frSendField = g_field;
  if (s_frTop > 0)
    memcpy(s_frTail, g_fb, (size_t)s_frTop * FB_W * 2);
  if (s_frBot > 0)
    memcpy(s_frTail + (size_t)s_frTop * FB_W,
           g_fb + (size_t)(FB_ROWS - s_frBot) * FB_W, (size_t)s_frBot * FB_W * 2);
  s_frRowsSent = (uint32_t)FB_ROWS;
#ifdef DEV_SERIAL
  g_txRows = s_frRowsSent;
#endif
}

// The rows not in the tail, straight from the framebuffer.
static void frHead() {
  if (!s_frOpen) { hal::panelOpen(); s_frOpen = true; }
  if (s_frBits != s_frPanelBits) {
    frWaitIdle();
    hal::panelDepth(s_frBits);
    s_frPanelBits = s_frBits;
  }
  const int n = FB_ROWS - s_frTop - s_frBot;
  if (n > 0) frSend(g_fb + (size_t)s_frTop * FB_W, s_frTop, n);
}

// The tail, from its copy: the top band, then the bottom band.
static void frTail() {
  if (s_frTop > 0) frSend(s_frTail, 0, s_frTop);
  if (s_frBot > 0)
    frSend(s_frTail + (size_t)s_frTop * FB_W, FB_ROWS - s_frBot, s_frBot);
}

#if defined(ESP_PLATFORM)
static void frTask(void*) {
  for (;;) {
    xSemaphoreTake(s_frGo, portMAX_DELAY);
    frHead();
    xSemaphoreGive(s_frFree);
    frTail();
    xSemaphoreGive(s_frDone);
  }
}
#endif

// ---- public -----------------------------------------------------------------

bool reserve() {
  g_fb = (uint16_t*)heap_caps_malloc((size_t)FB_W * FB_ROWS * 2,
                                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!g_fb) return false;
  memset(g_fb, 0, (size_t)FB_W * FB_ROWS * 2);
  for (int i = 0; i < 2; ++i) {
    s_frStrip[i] = (uint16_t*)heap_caps_malloc((size_t)FR_STRIP_PX * 2,
                                               MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_frStrip[i]) return false;
  }
  buildTextures();
  buildDither();
  return true;
}

void startTasks() {
  startWorker();
#if defined(ESP_PLATFORM) && !defined(DW_INLINE_OUTPUT)
  s_frGo   = xSemaphoreCreateBinary();
  s_frFree = xSemaphoreCreateBinary();
  s_frDone = xSemaphoreCreateBinary();
  if (!s_frGo || !s_frFree || !s_frDone) return;     // stays inline
  xSemaphoreGive(s_frDone);                           // nothing in flight yet

  esp_timer_create_args_t ta = {};
  ta.callback = frOnTimer;
  ta.dispatch_method = ESP_TIMER_TASK;
  ta.name = "frstrip";
  if (esp_timer_create(&ta, &s_frTimer) != ESP_OK) s_frTimer = nullptr;   // spins instead

  if (xTaskCreatePinnedToCore(frTask, "frame", 4096, nullptr, 3, &s_frTask, 0) != pdPASS)
    s_frTask = nullptr;
#endif
}

bool setTailRows(int rows) {
  flush();
  if (s_frTail) { heap_caps_free(s_frTail); s_frTail = nullptr; }
  s_frTailRows = s_frTop = s_frBot = 0;
  if (rows <= 0) return rows == 0;
  if (rows > FB_ROWS) rows = FB_ROWS;
  s_frTail = (uint16_t*)heap_caps_malloc((size_t)rows * FB_W * 2,
                                         MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!s_frTail) return false;
  s_frTailRows = rows;
  s_frBot = rows < s_frBotCap ? rows : s_frBotCap;
  s_frTop = rows - s_frBot;
  return true;
}

void setTailSplit(int bottomCap) {
  s_frBotCap = bottomCap < 0 ? 0 : bottomCap;
  setTailRows(s_frTailRows);
}

int claimTail(size_t keepFree) {
  const size_t row   = (size_t)FB_W * 2;
  const size_t total = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const size_t big   = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  if (total <= keepFree + row) return 0;
  size_t want = total - keepFree;
  if (want > big) want = big;
  int rows = (int)(want / row);
  if (rows > FB_ROWS) rows = FB_ROWS;
  while (rows > 0 && !setTailRows(rows)) rows -= 2;
  return s_frTailRows;
}

int tailRows() { return s_frTailRows; }

void setColor12(bool on) { s_frC12Want = on; }
bool color12() { return s_frC12Want; }
uint32_t rowsSent() { return s_frRowsSent; }
const FrameStats& frameStats() { return s_stats; }

void present() {
#ifdef DEV_SERIAL
  const uint32_t t0 = micros();
#endif
#if defined(ESP_PLATFORM)
  const int64_t s0 = esp_timer_get_time();
  s_stats.periodUs = s_lastStart ? (uint32_t)(s0 - s_lastStart) : 0;
  s_stats.drawUs   = s_lastEnd ? (uint32_t)(s0 - s_lastEnd) : 0;
  s_lastStart = s0;
  if (s_frTask) {
    xSemaphoreTake(s_frDone, portMAX_DELAY);
#ifdef DEV_SERIAL
    g_usWait = micros() - t0;
#endif
    frPrepare();
    xSemaphoreGive(s_frGo);
    xSemaphoreTake(s_frFree, portMAX_DELAY);
  } else
#endif
  {
    frPrepare();
    frHead();
    frTail();
  }
#if defined(ESP_PLATFORM)
  s_lastEnd = esp_timer_get_time();
  s_stats.presentUs = (uint32_t)(s_lastEnd - s0);
#endif
  s_stats.tailRows = (uint16_t)s_frTailRows;
  s_stats.field    = (uint8_t)s_frSendField;
#ifdef DEV_SERIAL
  g_usPresent = micros() - t0;
#endif
}

void flush() {
#if defined(ESP_PLATFORM)
  if (s_frTask) {
    xSemaphoreTake(s_frDone, portMAX_DELAY);
    xSemaphoreGive(s_frDone);
    return;
  }
#endif
  hal::panelWait();
}

const uint16_t* buildBuffer() { return g_fb; }

}  // namespace render
