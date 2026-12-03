// =============================================================================
//  app.cpp — the screens, the fixed timestep, and one frame of the game
//
//  Flow (docs/UI_SPEC.md 3): boot splash -> title -> loading -> play, with the
//  cards over play. Every screen change goes through go(), which swallows
//  input for LOCKOUT_FRAMES so the press that changed the screen does nothing
//  on the next one. While the mod console is open no Buttons are read and the
//  simulation stands still.
// =============================================================================
#include "app.h"
#include "app_internal.h"

#include <Arduino.h>
#include <Preferences.h>
#include <stdio.h>

#include "console.h"
#include "devtools.h"
#include "hal/hal.h"
#include "hud.h"
#include "raycast.h"
#include "render.h"
#include "scene.h"
#include "sfx.h"
#include "touchpad.h"
#include "ui.h"
#include "world.h"

namespace app {

Ctx g;

namespace {

// The game's own NVS namespace, and the names it had before. The best night
// is the one thing a player is asked to keep, so it is carried across a rename
// once rather than quietly reset.
constexpr const char* NVS_NS = "dexworld";
constexpr const char* const kOldNs[] = { "cardcraft", "esp32craft" };

#if defined(DEV_SERIAL) || defined(DW_DEV)
constexpr bool DEV_BUILD = true;
#else
constexpr bool DEV_BUILD = false;
#endif

Preferences  s_prefs;
bool         s_diagSaved = false;   // the diag flag as last written to NVS
uint32_t     s_best = 0;
bool         s_record = false;
bool         s_sound = false;
ui::Menu     s_menu;

// The pause card's rows, built per open: what each row does, beside its label.
enum PauseAct : uint8_t { PA_RESUME, PA_CONTROLS, PA_SOUND, PA_DIAG, PA_NEW, PA_QUIT };
constexpr int PAUSE_MAX = 6;
ui::MenuItem s_items[PAUSE_MAX];
PauseAct     s_acts[PAUSE_MAX];
uint16_t     s_mineChirp = 0;
uint32_t     s_lastMs = 0;

// ---- audio ------------------------------------------------------------------

// Every event that fired this frame, each on the channel its role belongs to,
// so mining while a creeper hisses is two sounds rather than a coin toss.
void playEvents(uint32_t ev) {
  // An event is a bit and cannot say WHICH: the simulation leaves the subject
  // beside the flag.
  const game::State& s = g.game;
  const sfx::MatClass mc = sfx::matClass(s.sfxDigMat);
  const uint8_t hitKind  = s.sfxHitKind  % 3;
  const uint8_t diedKind = s.sfxDiedKind % 3;
  const uint8_t idleKind = s.sfxIdleKind % 3;

  if (ev & game::EV_DIED)        sfx::play(sfx::kDied);
  if (ev & game::EV_EXPLODE)     sfx::play(sfx::kExplode);
  if (ev & game::EV_HURT)        sfx::play(sfx::kHurt);
  if (ev & game::EV_MOB_DIED)    sfx::play(sfx::kMobDied[diedKind]);
  if (ev & game::EV_HISS)        sfx::play(sfx::kHiss);
  if (ev & game::EV_TELEGRAPH)   sfx::play(sfx::kTelegraph);
  if (ev & game::EV_DUSK)        sfx::play(sfx::kDusk);
  if (ev & game::EV_DAWN)        sfx::play(sfx::kDawn);
  if (ev & game::EV_BLOCK_BROKE) sfx::play(sfx::kBreak[mc]);
  // A tool breaking is a slot emptying where the player is not looking.
  if (ev & game::EV_TOOL_BROKE)  sfx::play(sfx::kCraftFail);
  // A heal is a pickup with a consequence, so it takes the pickup's place.
  if (ev & game::EV_HEAL)        sfx::play(sfx::kCraft);
  else if (ev & game::EV_PICKUP) sfx::play(sfx::kBuy);
  else if (ev & game::EV_DROP)   sfx::play(sfx::kMenuMove);
  if (ev & game::EV_MOB_HIT)     sfx::play(sfx::kMobHurt[hitKind]);
  else if (ev & game::EV_SWING)  sfx::play(sfx::kSwing);
  else if (ev & game::EV_WHIFF)  sfx::play(sfx::kWhiff);
  if (ev & game::EV_ARROW_FIRE)  sfx::play(sfx::kArrowFire);
  if (ev & game::EV_ARROW_HIT)   sfx::play(sfx::kArrowHit);
  if (ev & game::EV_PLACE)       sfx::play(sfx::kPlace[mc]);
  if (ev & game::EV_NO_BLOCKS)   sfx::play(sfx::kNoBlocks);
  // Lowest priority on its channel, so it never lands on top of a fuse.
  if (ev & game::EV_MOB_IDLE)    sfx::play(sfx::kMobIdle[idleKind]);
  if (ev & game::EV_MINE_STEP) {
    // Mining fires every tick; every eighth is a pickaxe rhythm, not a buzz.
    if (++s_mineChirp >= 8) { s_mineChirp = 0; sfx::play(sfx::kDig[mc]); }
  }
}

// ---- helpers ----------------------------------------------------------------

// The screens inside a run: the ones with a world behind them, where the day's
// music carries on across all of it.
bool inRun() {
  switch (g.scr) {
    case SCR_PLAY: case SCR_PAUSE: case SCR_CRAFT: case SCR_RECIPES:
    case SCR_SHOP:
      return true;
    case SCR_CONTROLS:
      return g.ctrlFrom != SCR_TITLE;
    default:
      return false;
  }
}

// Any key at all, as a down-edge, for the screens that any key leaves.
bool anyKey(const hal::Buttons& b) {
  return b.anyEdge || b.confirmEdge || b.cancelEdge || b.navUp || b.navDown || b.navLeft ||
         b.navRight || b.actEdge || b.buildEdge || b.craftEdge || b.slotPick ||
         b.fwdEdge || b.backEdge || b.leftEdge || b.rightEdge;
}

void endRun() {
  const uint32_t sc = game::score(g.game);
  if (sc > s_best) {
    s_best = sc;
    s_record = true;
    s_prefs.putUInt("best", s_best);
  }
  go(SCR_DEAD);
}

// Back to play, with the clock restarted: time spent on a card must not come
// back as a burst of movement.
void enterPlay() {
  go(SCR_PLAY);
  s_menu.close();
  g.tickAccum = 0;
  g.lastUs = micros();
}

// ---- loading ------------------------------------------------------------------

// The stage line (UI_SPEC 4.2) is named from the percent, by the generator's
// own marks (world::genStage).
void drawLoading() {
  ui::loading(g.loadPct, world::genStage(g.loadPct), g.loadTip);
}

// The world generator's progress, while game::begin runs. On the board every
// present() sends one interlaced field, so each step is drawn and sent twice;
// in the browser nothing shows until generation returns, so nothing is drawn.
// Redrawn only on a change of 1% or more and at most every 100 ms, so the
// screen costs generation nothing worth measuring.
void onGenProgress(int pct, void*) {
  static uint32_t lastMs = 0;
  if (pct < g.loadPct + 1) return;
  const uint32_t now = millis();
  if (pct < 100 && now - lastMs < 100) return;
  lastMs = now;
  g.loadPct = pct > 100 ? 100 : pct;
#if defined(ESP_PLATFORM)
  for (int f = 0; f < 2; ++f) {
    render::beginFrame();
    drawLoading();
    render::present();
  }
#endif
}

// A new run, generated with the loading bar on the callback.
void generate(uint32_t seed) {
  // Console tunables belong to the run they were set in: Try again, New
  // world, RESTART and Play start on the defaults. The console's own newworld
  // keeps them, for modding.
  if (!g.loadKeepTunes) game::tuneReset();
  game::begin(g.game, seed, &onGenProgress, nullptr);
  ui::hudReset();           // toasts, tracker and fades start clean on every new world
  render::clearParticles(); // and no debris from the last one falls into it
}

void screenLoading() {
  drawLoading();
  switch (g.loadPhase) {
    case 0:
      // Both fields of the 0% picture go out before generation blocks.
      if (++g.loadFrames >= 2) g.loadPhase = 1;
      break;
    case 1:
      generate(g.loadSeed);
      g.goneFrames = 0;
      s_record = false;
      g.loadPct = 100;
      g.loadDoneMs = millis();
      g.loadPhase = 2;
      drawLoading();
      break;
    default:
      if (millis() - g.loadDoneMs >= 200) enterPlay();
      break;
  }
}

// ---- screens ----------------------------------------------------------------

void screenBoot() {
  const uint32_t t = millis() - g.bootMs;
  const int keep = t >= 4 * ui::BOOT_STEP_MS ? 256 : 64 * (int)(t / ui::BOOT_STEP_MS + 1);
  ui::boot(hal::boardName(), keep);
  if (t >= ui::BOOT_MS || anyKey(hal::buttons())) {
    go(SCR_TITLE);
  }
}

void screenTitle(bool confirm) {
  ui::title(nullptr, s_best, g.titleSel);
  if (g.lockout) return;
  const hal::Buttons& b = hal::buttons();
  if (b.navUp || b.navDown) {
    g.titleSel = (g.titleSel + (b.navUp ? ui::TITLE_ROWS - 1 : 1)) % ui::TITLE_ROWS;
    sfx::play(sfx::kMenuMove);
  }
  if (!confirm) return;
  switch (g.titleSel) {
    case 0: startRun(); break;
    case 1: g.ctrlFrom = SCR_TITLE; go(SCR_CONTROLS); break;
    default: go(SCR_CREDITS); break;
  }
}

void screenCredits() {
  ui::credits();
  if (!g.lockout && anyKey(hal::buttons())) go(SCR_TITLE);
}

void screenControls(bool confirm, bool cancel) {
  const bool overWorld = g.ctrlFrom == SCR_PAUSE;
  if (overWorld) scene::draw(g.game, true, false);
  ui::controlsCard(nullptr, overWorld);
  if (!g.lockout && (cancel || confirm)) go(g.ctrlFrom);
}

void screenPlay(bool cancel) {
  const hal::Buttons& b = hal::buttons();
  if (!b.lookCentre) g.enterStale = false;
  if (cancel) {
    openPauseMenu();
    go(SCR_PAUSE);
    scene::draw(g.game, true, false);
    s_menu.draw(nullptr);
    return;
  }
  if (b.craftEdge && !g.lockout) {
    go(SCR_CRAFT);
    scene::draw(g.game, true, false);
    ui::hudStep(g.game);
    ui::craftCard(g.game, nullptr);
    ui::hudBar(g.game);
    return;
  }
  if (b.slotPick && !g.lockout) {
    game::selectSlot(g.game, (int)b.slotPick - 1);
    sfx::play(sfx::kMenuMove);
  }
  // Minus and plus: the creation gun's block, or the next slot.
  if (b.step && !g.lockout) {
    game::stepHeld(g.game, b.step);
    sfx::play(sfx::kMenuMove);
  }

  const uint32_t now = micros();
  g.tickAccum += now - g.lastUs;
  g.lastUs = now;

  game::Input in;
  in.left  = b.left;   in.right = b.right;
  in.fwd   = b.fwd;    in.back  = b.back;
  in.act   = b.act   && !g.lockout;
  in.build = b.build && !g.lockout;
  in.drop  = b.drop  && !g.lockout;
  in.lookUp     = b.lookUp;
  in.lookDown   = b.lookDown;
  in.lookCentre = b.lookCentre && !g.lockout && !g.enterStale;
  // Lockout-gated like the other acting keys, so the press that dismissed a
  // card cannot also launch the player.
  in.jump  = b.jump  && !g.lockout;
  in.run   = b.run;
  in.fly   = b.fly   && !g.lockout;
  in.down  = b.down;
  dev::steer(in);

  uint32_t ev = 0;
  if (dev::benching()) {
    // One tick a frame and the wall clock ignored, so two benchmark runs are
    // the same simulated moment frame for frame whatever their speed.
    g.tickAccum = 0;
    ev |= game::tick(g.game, in);
  } else {
    int steps = 0;
    while (g.tickAccum >= TICK_US && steps < MAX_CATCHUP) {
      g.tickAccum -= TICK_US;
      ev |= game::tick(g.game, in);
      ++steps;
    }
  }
  // Falling this far behind is a stall, not a slow frame. Dropping the backlog
  // keeps a hitch from turning into a burst of free movement.
  if (g.tickAccum > TICK_US * MAX_CATCHUP) g.tickAccum = 0;

  // Positional effects the ticks produced, drained once a frame because a frame
  // may have covered several ticks.
  for (int i = 0; i < g.game.sparkN; ++i) render::emit(g.game.sparks[i]);
  g.game.sparkN = 0;
  render::stepParticles();

  playEvents(ev);
  scene::draw(g.game);
  ui::crosshair(g.game);
  ui::hud(g.game);

  if (g.game.dead) { endRun(); return; }
  // Walked into the portal: the shop opens on its first item.
  if (ev & game::EV_PORTAL) {
    g.shopSel = 0;
    go(SCR_SHOP);
    return;
  }
  // The world ender: a moment to see the empty grid, then the sign.
  if (g.game.worldGone && ++g.goneFrames >= GONE_FRAMES) go(SCR_GONE);
}

// The shop: rows of five, left and right walk a row, up and down change row.
void screenShop(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  ui::shopRoom();
  ui::shopCard(g.game, g.shopSel, nullptr);
  if (g.lockout) return;
  const int top = ui::SHOP_TOP, n = game::SHOP_N, low = n - top;
  const bool upper = g.shopSel < top;
  const int col = upper ? g.shopSel : g.shopSel - top;
  if (b.navLeft || b.navRight) {
    const int across = upper ? top : low;
    const int c = (col + (b.navLeft ? across - 1 : 1)) % across;
    g.shopSel = upper ? c : top + c;
    sfx::play(sfx::kMenuMove);
  }
  if (b.navUp || b.navDown) {
    // The same place on the other row, or its last item if it is shorter.
    if (upper) g.shopSel = top + (col < low ? col : low - 1);
    else       g.shopSel = col;
    sfx::play(sfx::kMenuMove);
  }
  if (cancel) {
    game::leaveShop(g.game);
    resume();
  } else if (confirm) {
    const game::BuyResult r = game::buy(g.game, game::shopKind(g.shopSel));
    sfx::play(r == game::BUY_OK || r == game::BUY_TAKEN ? sfx::kBuy
                                                        : sfx::kCraftFail);
  }
}

// The sign on the empty grid: a new run on the same seed, through loading.
void screenGone(bool confirm) {
  scene::draw(g.game, false, false);
  ui::goneCard();
  if (confirm) startRunSeed(g.game.seed);
}

void screenCraft(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  scene::draw(g.game, true, false);
  ui::hudStep(g.game);
  ui::craftCard(g.game, nullptr);
  ui::hudBar(g.game);
  if (g.lockout) return;
  // Four arrows move the cursor across every stop on the card and ENTER does
  // whatever the cursor is on.
  if (b.navLeft)  { game::gridMove(g.game, -1, 0); sfx::play(sfx::kMenuMove); }
  if (b.navRight) { game::gridMove(g.game,  1, 0); sfx::play(sfx::kMenuMove); }
  if (b.navUp)    { game::gridMove(g.game, 0, -1); sfx::play(sfx::kMenuMove); }
  if (b.navDown)  { game::gridMove(g.game, 0,  1); sfx::play(sfx::kMenuMove); }

  // The number row fills the focused cell outright.
  if (b.slotPick)
    sfx::play(game::gridSetFromSlot(g.game, b.slotPick) ? sfx::kMenuMove
                                                        : sfx::kCraftFail);
  if (cancel || b.craftEdge) {
    resume();
  } else if (confirm) {
    if (game::gridOnCell(g.game)) {
      game::gridCycle(g.game, 1);
      sfx::play(sfx::kMenuMove);
    } else if (g.game.gridSel == game::GRID_FOCUS_OUT) {
      sfx::play(game::craftGrid(g.game) ? sfx::kCraft : sfx::kCraftFail);
    } else {
      g.book = 0;
      go(SCR_RECIPES);
    }
  }
}

void screenRecipes(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  scene::draw(g.game, true, false);
  ui::hudStep(g.game);
  ui::recipeBook(g.game, g.book, nullptr);
  ui::hudBar(g.game);
  if (g.lockout) return;
  const int n = (int)game::R_COUNT;
  // The list stops at both ends (UI_SPEC 4.9).
  if (b.navUp && g.book > 0)       { --g.book; sfx::play(sfx::kMenuMove); }
  if (b.navDown && g.book < n - 1) { ++g.book; sfx::play(sfx::kMenuMove); }

  if (cancel) {
    go(SCR_CRAFT);
  } else if (confirm) {
    // Lays the recipe out on the grid and goes back to it: the grid is where
    // crafting happens.
    if (game::fillGrid(g.game, (uint8_t)g.book)) {
      sfx::play(sfx::kMenuMove);
      g.game.gridSel = game::GRID_FOCUS_OUT;   // cursor on the thing to press
      go(SCR_CRAFT);
    } else {
      sfx::play(sfx::kCraftFail);
    }
  }
}

void screenPause(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  // The world stays behind the card, frozen; the HUD is not drawn.
  scene::draw(g.game, true, false);
  s_menu.draw(nullptr);
  if (g.lockout) return;
  if (b.navUp)   { s_menu.move(-1); sfx::play(sfx::kMenuMove); }
  if (b.navDown) { s_menu.move(1);  sfx::play(sfx::kMenuMove); }
  if (cancel) { resume(); return; }
  if (!confirm) return;
  const int at = s_menu.index();
  switch (s_acts[at]) {
    case PA_RESUME: resume(); break;
    case PA_CONTROLS:
      g.ctrlFrom = SCR_PAUSE;
      go(SCR_CONTROLS);
      break;
    case PA_SOUND:
      s_sound = !s_sound;
      s_prefs.putBool("snd2", s_sound);
      sfx::setEnabled(s_sound);
      if (s_sound) sfx::play(sfx::kBuy);   // switching on says so out loud
      openPauseMenu();
      s_menu.setIndex(at);                  // the row stays selected
      break;
    case PA_DIAG:
      ui::setDiagnostics(!ui::diagnostics());
      s_diagSaved = ui::diagnostics();
      s_prefs.putBool("diag", s_diagSaved);
      openPauseMenu();
      s_menu.setIndex(at);
      break;
    case PA_NEW: startRun(); break;
    case PA_QUIT:
      s_menu.close();
      go(SCR_TITLE);
      break;
  }
}

void screenDead(bool confirm) {
  scene::draw(g.game, false, false);   // nothing in hand once dead
  ui::deathCard(g.game, s_best, s_record);
  if (!confirm) return;
  // A bed the player slept in is the respawn point: he wakes there, same
  // world, same run. Otherwise a new world.
  if (g.game.hasBed && game::respawn(g.game)) {
    s_record = false;   // a later death in this run judges its own best
    enterPlay();
  } else {
    startRun();
  }
}

// The console's frame: the world frozen behind it, the HUD, then the console.
void drawConsoleFrame() {
  scene::draw(g.game, true, false);
  ui::crosshair(g.game);
  ui::hud(g.game);
  console::drawOverlay();
}

// Daylight has a tune under it and night does not: the night's soundtrack is
// the mobs. Driven every frame from what IS, so a new run, a death or a trip to
// the title all leave the music right. The player's own music, where the page
// has some playing, takes the day music's place.
void sound() {
  const bool wantMusic = inRun() && !g.game.dead && g.game.phase == game::PH_DAY &&
                         !hal::ownMusicOn();
  sfx::musicSet(wantMusic);
  dev::musicChanged(wantMusic, (int)g.game.phase);
#ifdef DEV_SERIAL
  const uint32_t t0 = micros();
#endif
  sfx::update(millis());
#ifdef DEV_SERIAL
  dev::g_usSfx = micros() - t0;
#endif
}

}  // namespace

// ---- shared with the dev tools ----------------------------------------------

void go(Screen s) {
  g.scr = s;
  g.lockout = LOCKOUT_FRAMES;
  g.enterStale = true;
  if (s == SCR_TITLE) g.titleSel = 0;   // Play is selected on every arrival
}

void openPauseMenu() {
  int n = 0;
  auto row = [&n](const char* label, PauseAct act, const char* value) {
    s_items[n] = ui::MenuItem{ label, nullptr, true, value };
    s_acts[n] = act;
    ++n;
  };
  row("Resume", PA_RESUME, nullptr);
  row("Controls", PA_CONTROLS, nullptr);
  row("Sound", PA_SOUND, s_sound ? "On" : "Off");
  if (DEV_BUILD) row("Diagnostics", PA_DIAG, ui::diagnostics() ? "On" : "Off");
  row("New world", PA_NEW, nullptr);
  row("Quit to title", PA_QUIT, nullptr);
  s_menu.open("Paused", s_items, n);
}

void startRunSeed(uint32_t seed) {
  s_menu.close();
  g.loadSeed = seed;
  g.loadPhase = 0;
  g.loadFrames = 0;
  g.loadPct = 0;
  g.loadStage = -1;
  g.loadKeepTunes = false;
  g.loadTip = (int)(esp_random() % (uint32_t)ui::tipCount());
  go(SCR_LOADING);
}

void startRun() {
  // esp_random() is hardware noise, so two runs from a cold boot do not
  // produce the same island.
  startRunSeed(esp_random() ^ micros());
}

void resume() { enterPlay(); }

// ---- app.h ------------------------------------------------------------------

void begin() {
  s_prefs.begin(NVS_NS, false);
  s_best = s_prefs.getUInt("best", 0);
  if (s_best == 0) {
    for (const char* ns : kOldNs) {
      Preferences old;
      if (!old.begin(ns, true)) continue;
      const uint32_t carried = old.getUInt("best", 0);
      old.end();
      if (carried) {
        s_best = carried;
        s_prefs.putUInt("best", s_best);
        break;
      }
    }
  }

  // Sound is on out of the box: mobs announce themselves before they arrive,
  // and a player who never opens the pause card should still hear them.
  s_sound = s_prefs.getBool("snd2", true);
  sfx::setEnabled(s_sound);
  ui::setDiagnostics(DEV_BUILD && s_prefs.getBool("diag", false));
  s_diagSaved = ui::diagnostics();

  console::init();
  console::setGame(&g.game);
  // The console's newworld goes through the app's own run start: loading
  // screen, HUD and particles reset. The console closes first, since a frame
  // with it open never reaches the loading screen.
  console::setNewWorldHook([](uint32_t seed) {
    console::close();
    startRunSeed(seed);
    g.loadKeepTunes = true;
  });

  g.lastUs = micros();
  g.bootMs = millis();
  s_lastMs = g.bootMs;
  g.scr = SCR_BOOT;
}

void frame() {
  hal::update();
  const hal::Buttons& b = hal::buttons();
  if (g.lockout) --g.lockout;
  const uint32_t nowMs = millis();
  const uint32_t dtMs = nowMs - s_lastMs;
  s_lastMs = nowMs;

  // A frame that begins with the console open belongs to it: typed codes go
  // to the console, no Buttons are read, and the simulation stands still.
  if (console::isOpen()) {
    for (uint8_t c; (c = hal::typed()) != 0;) console::feedTyped(c);
    console::tick(dtMs);
    if (!console::isOpen()) {
      // Closed this frame: the key that closed it must not act on play.
      g.lockout = LOCKOUT_FRAMES;
      g.enterStale = true;   // the ENTER that ran the last line is still down
      g.tickAccum = 0;
      g.lastUs = micros();
      // diag changed from the console is saved like the pause row's.
      if (DEV_BUILD && ui::diagnostics() != s_diagSaved) {
        s_diagSaved = ui::diagnostics();
        s_prefs.putBool("diag", s_diagSaved);
      }
    }
    drawConsoleFrame();
    sound();
    return;
  }
  if (g.scr == SCR_PLAY && !g.lockout && b.consoleEdge) {
    console::open();
    while (hal::typed()) {}        // the key that opened it is not typed
    drawConsoleFrame();
    sound();
    return;
  }
  while (hal::typed()) {}          // closed: typing goes nowhere

  const bool confirm = (g.lockout == 0) && b.confirmEdge;
  const bool cancel  = (g.lockout == 0) && b.cancelEdge;

  switch (g.scr) {
    case SCR_BOOT:     screenBoot();                    break;
    case SCR_TITLE:    screenTitle(confirm);            break;
    case SCR_CREDITS:  screenCredits();                 break;
    case SCR_LOADING:  screenLoading();                 break;
    case SCR_CONTROLS: screenControls(confirm, cancel); break;
    case SCR_PLAY:     screenPlay(cancel);              break;
    case SCR_CRAFT:    screenCraft(confirm, cancel);    break;
    case SCR_RECIPES:  screenRecipes(confirm, cancel);  break;
    case SCR_PAUSE:    screenPause(confirm, cancel);    break;
    case SCR_DEAD:     screenDead(confirm);             break;
    case SCR_SHOP:     screenShop(confirm, cancel);     break;
    case SCR_GONE:     screenGone(confirm);             break;
    case SCR_COUNT:    break;
  }
  touchpad::draw(g.scr == SCR_PLAY);

  sound();
}

}  // namespace app
