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
#include <math.h>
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
uint32_t     s_cbest = 0;                // the cloud kingdom's best: gates in one round
uint32_t     s_fbest = 0;                // the fight mode's best: opponents beaten in one run
uint32_t     s_fbestShown = 0;           // ... and the new best this run has already stored
bool         s_sound = false;
bool         s_music = true;             // the game's day tune (Settings)
int          s_turn = ui::TURN_NORMAL;   // the turn speed step (Settings)
float        s_turnBase = 0.0f;          // the turn tune's own default, read at boot
int          s_distSaved = 0;            // draw distance as last written to NVS, 0 Auto
ui::Menu     s_menu;

// The rows of the card s_menu holds, the pause card or Settings, built per
// open by ui::pauseItems or ui::settingsItems: beside each label, what the row
// is (a ui::PauseRow or a ui::SettingRow).
ui::MenuItem s_items[ui::Menu::MAX_ROWS];
uint8_t      s_rows[ui::Menu::MAX_ROWS];
int          s_rowN = 0;
bool         s_inSettings = false;       // the pause screen is showing Settings
bool         s_inSize = false;           // the pause screen is showing World size
bool         s_consoleFromPause = false; // the console was opened from the pause card

// Still screens (UI_SPEC 8): a key over what the screen shows, and how many
// frames have drawn it since it last changed. Two frames put both interlaced
// fields on the glass; after that frame() draws nothing until the key changes
// or a key goes down.
uint32_t     s_stillKey = 0;
uint8_t      s_stillDrawn = 0;
bool         s_changed = true;           // the last frame() drew (app::frameChanged)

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
  // Through the portal or the room's pad: the shop's own chime.
  if (ev & game::EV_PORTAL)      sfx::play(sfx::kCraft);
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
    case SCR_PLAY: case SCR_PAUSE: case SCR_CRAFT: case SCR_RECIPES: case SCR_MAP:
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
         b.fwdEdge || b.backEdge || b.leftEdge || b.rightEdge || b.mapEdge;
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

// ---- settings -------------------------------------------------------------------

// Draw distance in cells, 0 for Auto (the frame-time governor on the board, the
// full stop in the browser). The same two calls as the console's dist.
int currentDist() {
  return render::distOverride() ? (int)(render::maxDist() + 0.5f) : 0;
}

void applyDist(int d) {
  if (d <= 0) {
    render::setDistOverride(false);
    return;
  }
  render::setDistOverride(true);
  render::setMaxDist((float)d);
}

// Written only when it differs, from the Settings row and the console alike.
void saveDist() {
  const int d = currentDist();
  if (d == s_distSaved) return;
  s_distSaved = d;
  s_prefs.putInt("dist", d);
}

// Turn speed is a factor on the turn tune's own default, put back after every
// tuneReset, so a new run keeps the player's choice.
void applyTurn() {
  if (s_turnBase > 0.0f) game::setTune("turn", s_turnBase * ui::turnScale(s_turn));
}

// What the Settings card shows, read from where each setting lives.
ui::SettingsView settingsView() {
  ui::SettingsView v;
  v.sound    = s_sound;
  v.music    = s_music;
  v.dist     = currentDist();
  v.turn     = s_turn;
  v.showDiag = DEV_BUILD;
  v.diag     = ui::diagnostics();
  v.map      = ui::minimap();
  v.files    = hal::canPickFiles();
  v.pictures = hal::pictureCount();
  v.tracks   = hal::musicCount();
  return v;
}

// The Settings rows, rebuilt every frame they show: in the browser the picture
// and music counts change as the player's files load. The cursor stays put.
void buildSettings() {
  const int at = s_menu.index();
  s_rowN = ui::settingsItems(settingsView(), s_items, s_rows);
  s_menu.open("Settings", s_items, s_rowN);
  s_menu.setIndex(at);
  int hn = 0;
  const ui::Hint* h = ui::settingsHints(s_rows[s_menu.index()], &hn);
  s_menu.setHints(h, hn);
}

void openSettings() {
  s_inSettings = true;
  s_menu.setIndex(0);   // arrival selects Sound
  buildSettings();
}

// The World size card after New world: Small, Medium, Large, Globe, each with
// its cells across. The cursor starts on this world's size.
char s_sizeValue[world::WS_COUNT][8];
void openSizeCard() {
  s_inSettings = false;
  s_inSize = true;
  for (int i = 0; i < world::WS_COUNT; ++i) {
    snprintf(s_sizeValue[i], sizeof s_sizeValue[i], "%d", world::sizeCells((world::WorldSize)i));
    s_items[i] = ui::MenuItem{ world::sizeName((world::WorldSize)i), nullptr, true, s_sizeValue[i] };
    s_rows[i] = (uint8_t)i;
  }
  s_rowN = world::WS_COUNT;
  s_menu.open("World size", s_items, s_rowN);
  s_menu.setIndex((int)world::worldSize());
}

// The pause card again, its cursor on row (a ui::PauseRow).
void backToPause(uint8_t row) {
  openPauseMenu();
  for (int i = 0; i < s_rowN; ++i)
    if (s_rows[i] == row) s_menu.setIndex(i);
}

// One frame of Settings input: ui::settingsPress decides, this applies. Each
// value is saved as it changes; the browser's Preferences keep it in memory.
void settingsInput(const hal::Buttons& b, bool confirm, bool cancel) {
  if (cancel) {
    backToPause(ui::PR_SETTINGS);
    return;
  }
  const int step = b.navLeft ? -1 : (b.navRight ? 1 : 0);
  const ui::SettingsView was = settingsView();
  ui::SettingsView v = was;
  switch (ui::settingsPress(v, s_rows[s_menu.index()], step, confirm)) {
    case ui::SA_NONE: return;
    case ui::SA_BACK: backToPause(ui::PR_SETTINGS); return;
    case ui::SA_PICK_PICTURES: hal::pickPictures(); break;
    case ui::SA_PICK_MUSIC: hal::pickMusic(); break;
    case ui::SA_MUSIC_OFF: hal::musicOff(); break;
    case ui::SA_CHANGED:
      if (v.sound != was.sound) {
        s_sound = v.sound;
        s_prefs.putBool("snd2", s_sound);
        sfx::setEnabled(s_sound);
        if (s_sound) sfx::play(sfx::kBuy);   // switching on says so out loud
        return;
      }
      if (v.music != was.music) {
        s_music = v.music;
        s_prefs.putBool("music", s_music);
      }
      if (v.dist != was.dist) {
        applyDist(v.dist);
        saveDist();
      }
      if (v.turn != was.turn) {
        s_turn = v.turn;
        s_prefs.putInt("turn", s_turn);
        applyTurn();
      }
      if (v.map != was.map) {
        ui::setMinimap(v.map);
        s_prefs.putBool("map", v.map);
      }
      if (v.diag != was.diag) {
        ui::setDiagnostics(v.diag);
        s_diagSaved = v.diag;
        s_prefs.putBool("diag", s_diagSaved);
      }
      break;
  }
  sfx::play(sfx::kMenuMove);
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
  // keeps them, for modding. The Settings turn speed rides on top of the reset.
  if (!g.loadKeepTunes) {
    game::tuneReset();
    applyTurn();
  }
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
  // Where the page can hand over a save file (the browser) the title has a
  // Load game row too.
  const bool files = hal::canPickFiles();
  uint8_t rows[ui::TITLE_ROWS_MAX];
  const int n = ui::titleItems(rows, files);
  if (g.titleSel < 0 || g.titleSel >= n) g.titleSel = 0;
  ui::title(nullptr, s_best, g.titleSel, files);
  if (g.lockout) return;
  const hal::Buttons& b = hal::buttons();
  if (b.navUp || b.navDown) {
    g.titleSel = (g.titleSel + (b.navUp ? n - 1 : 1)) % n;
    sfx::play(sfx::kMenuMove);
  }
  if (!confirm) return;
  switch (rows[g.titleSel]) {
    case ui::TR_PLAY: startRun(); break;
    case ui::TR_CONTROLS: g.ctrlFrom = SCR_TITLE; go(SCR_CONTROLS); break;
    // The page's file picker; a save it takes starts the run (main_web.cpp).
    case ui::TR_LOAD: hal::loadGame(); sfx::play(sfx::kMenuMove); break;
    case ui::TR_FIGHT: startFight(); break;
    default: go(SCR_CREDITS); break;
  }
}

// The fight mode (fight.h). Its keys are the world's own: the arrows move,
// jump and crouch (the jump key jumps as well), mine is the punch and build
// the kick. ESC stops the clock and shows the moves; ESC again leaves for the
// title. Knocked out, ENTER starts again.
void fightSounds(uint32_t ev) {
  using namespace fight;
  if (ev & FE_OVER)        sfx::play(sfx::kDied);
  else if (ev & FE_KO)     sfx::play(sfx::kMobDied[0]);
  if (ev & FE_COMET)       sfx::play(sfx::kExplode);
  if (ev & FE_QUAKE)       sfx::play(sfx::kBreak[sfx::MC_STONE]);
  if (ev & FE_FIRE)        sfx::play(sfx::kArrowFire);
  if (ev & FE_ICE)         sfx::play(sfx::kTelegraph);
  if (ev & FE_PIG)         sfx::play(sfx::kMobIdle[0]);
  if (ev & FE_FREEZE)      sfx::play(sfx::kPlace[sfx::MC_STONE]);
  else if (ev & FE_HURT)   sfx::play(sfx::kHurt);
  else if (ev & FE_HIT)    sfx::play(sfx::kMobHurt[0]);
  else if (ev & FE_BLOCK)  sfx::play(sfx::kNoBlocks);
  else if (ev & FE_UPPER)  sfx::play(sfx::kSwing);
  else if (ev & FE_SWING)  sfx::play(sfx::kWhiff);
  if (ev & FE_PICKUP)      sfx::play(sfx::kCraft);
  if (ev & FE_DROP)        sfx::play(sfx::kBuy);
  if (ev & FE_ROUND)       sfx::play(sfx::kDawn);
}

void screenFight(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  fight::State& f = g.fight;
  const uint32_t now = micros();

  if (f.phase == fight::PH_OVER && f.phaseT > 50) {
    // The run has ended: the best is kept, ENTER goes again, ESC leaves.
    if (f.kos > s_fbest) {
      // Shown as "a new best" on the card for as long as it stands; stored once.
      if (f.kos != s_fbestShown) { s_fbestShown = f.kos; s_prefs.putUInt("fbest", f.kos); }
    }
    if (confirm) {
      if (f.kos > s_fbest) s_fbest = f.kos;
      startFight();
      return;
    }
    if (cancel) {
      if (f.kos > s_fbest) s_fbest = f.kos;
      go(SCR_TITLE);
      return;
    }
  } else if (g.fightPaused) {
    if (confirm) { g.fightPaused = false; g.lockout = LOCKOUT_FRAMES; g.tickAccum = 0; }
    else if (cancel) { g.fightPaused = false; go(SCR_TITLE); return; }
  } else if (cancel) {
    g.fightPaused = true;
    g.lockout = LOCKOUT_FRAMES;
    sfx::play(sfx::kMenuMove);
  }

  if (!g.fightPaused) {
    g.tickAccum += now - g.lastUs;
    fight::Input in;
    in.left = b.left;  in.right = b.right;
    in.up = b.fwd || b.jump;
    in.down = b.back;
    in.punch = b.act && !g.lockout;
    in.kick = b.build && !g.lockout;
    int ticks = 0;
    uint32_t ev = 0;
    while (g.tickAccum >= TICK_US && ticks < MAX_CATCHUP) {
      ev |= fight::tick(f, in);
      g.tickAccum -= TICK_US;
      ++ticks;
    }
    if (g.tickAccum >= TICK_US) g.tickAccum = 0;   // fell behind: drop the rest
    fightSounds(ev);
  }
  g.lastUs = now;
  ui::fightScreen(f, s_fbest, g.fightPaused);
}

// The cloud kingdom: one key flaps. The round's gates are paid out as points
// in the world when it ends; ENTER flies again, ESC goes back down.
void screenCloud(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  cloud::State& c = g.cloud;
  const uint32_t now = micros();
  auto leave = [&]() {
    if (c.score > s_cbest) { s_cbest = c.score; s_prefs.putUInt("cbest", s_cbest); }
    // Back over the lake, under the clouds, gliding down.
    g.game.footZ -= 6.0f;
    g.game.jumpVel = 0.0f;
    enterPlay();
  };
  if (c.phase == cloud::PH_OVER && c.phaseT > 40) {
    if (confirm || (b.jump && !g.lockout)) {
      if (c.score > s_cbest) { s_cbest = c.score; s_prefs.putUInt("cbest", s_cbest); }
      cloud::begin(c, esp_random() | 1u);
      g.lockout = LOCKOUT_FRAMES;
      g.tickAccum = 0;
    } else if (cancel) { leave(); return; }
  } else if (cancel) { leave(); return; }

  g.tickAccum += now - g.lastUs;
  cloud::Input in;
  in.flap = (b.jump || b.fwd || b.act) && !g.lockout;
  int ticks = 0;
  uint32_t ev = 0;
  while (g.tickAccum >= TICK_US && ticks < MAX_CATCHUP) {
    ev |= cloud::tick(c, in);
    g.tickAccum -= TICK_US;
    ++ticks;
  }
  if (g.tickAccum >= TICK_US) g.tickAccum = 0;
  if (ev & cloud::CE_CRASH) {
    sfx::play(sfx::kHurt);
    g.game.points += c.score;          // a point in the world for every gate
  } else if (ev & cloud::CE_START) sfx::play(sfx::kDawn);
  else if (ev & cloud::CE_GATE)    sfx::play(sfx::kBuy);
  else if (ev & cloud::CE_FLAP)    sfx::play(sfx::kFlap);
  g.lastUs = now;
  ui::cloudScreen(c, s_cbest);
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

void openMap();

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
  if (b.mapEdge && !g.lockout) {
    openMap();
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
  if (b.run && !g.runWas && !g.lockout) {
    const uint32_t ms = millis();
    if (g.runTapMs && ms - g.runTapMs <= RUN_DOUBLE_MS) {
      g.ultraOn = g.runOn = true;
      g.runTapMs = 0;
    } else {
      if (g.ultraOn) g.ultraOn = g.runOn = false;
      else           g.runOn = !g.runOn;
      g.runTapMs = ms ? ms : 1;
    }
  }
  g.runWas = b.run;
  in.run   = g.runOn;
  in.ultra = g.ultraOn && g.runOn;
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
  {
    game::Ride& r = game::ride();
    if (r.snd & game::RS_NEIGH)  sfx::play(sfx::kNeigh);
    if (r.snd & game::RS_FLAP)   sfx::play(sfx::kFlap);
    if (r.snd & game::RS_SPLASH) sfx::play(sfx::kSplash);
    r.snd = 0;
    if (r.cloud) { r.cloud = false; startCloud(); return; }
  }

  // Positional effects the ticks produced, drained once a frame because a frame
  // may have covered several ticks.
  for (int i = 0; i < g.game.sparkN; ++i) render::emit(g.game.sparks[i]);
  g.game.sparkN = 0;
  render::stepParticles();

  playEvents(ev);
  // A stand in the shop room bought from (or refused): the old screen's sounds.
  if (g.game.buyFx) {
    sfx::play(g.game.buyFx == 1 ? sfx::kBuy : sfx::kCraftFail);
    g.game.buyFx = 0;
  }
  scene::draw(g.game);
  ui::crosshair(g.game);
  ui::hud(g.game);

  if (g.game.dead) { endRun(); return; }
  // The world ender: a moment to see the empty grid, then the sign.
  if (g.game.worldGone && ++g.goneFrames >= GONE_FRAMES) go(SCR_GONE);
}

// ---- the world map ------------------------------------------------------------
//
// M from play. The arrows move the map, S and D turn it, plus and minus (or W
// and A) zoom it, TAB steps the draw distance, ENTER brings it back to the
// player, and at the closest zoom T puts the player on the cell in the middle.
// M or ESC goes back to play. The simulation stands still while it shows.

constexpr float MAP_PAN_PX  = 220.0f;   // pixels a second the map moves
constexpr float MAP_TURN    = 1.6f;     // radians a second it turns

void openMap() {
  ui::MapView& m = g.map;
  m.cx = ui::mapPlayerX(g.game) + 0.0f;
  m.cy = ui::mapPlayerY(g.game) + 0.0f;
  if (m.zoom < ui::mapZoomMin()) m.zoom = ui::mapZoomMin();
  if (m.zoom >= ui::WMAP_ZOOM_N) m.zoom = ui::WMAP_ZOOM_N - 1;
  // At the farthest zoom the whole world fits: it opens on the world's middle,
  // so all of it is in view. Closer in, it opens on the player.
  if (m.zoom == ui::mapZoomMin()) m.cx = m.cy = (float)world::worldCells() / 2.0f;
  m.note = nullptr;
  g.mapJumpWas = true;   // a jump held on arrival is not a teleport
  go(SCR_MAP);
  sfx::play(sfx::kMenuMove);
}

void screenMap(bool confirm, bool cancel, uint32_t dtMs) {
  const hal::Buttons& b = hal::buttons();
  ui::MapView& m = g.map;
  if (!g.lockout) {
    if (cancel || b.mapEdge) {
      m.note = nullptr;
      enterPlay();
      return;
    }
    float dt = (float)dtMs / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    const float S = (float)world::worldCells();
    const float ca = cosf(m.ang), sa = sinf(m.ang);
    // Moved the way the screen faces, however the map is turned; Shift is
    // three times as fast.
    const float mx = (float)((b.right ? 1 : 0) - (b.left ? 1 : 0));
    const float my = (float)((b.back ? 1 : 0) - (b.fwd ? 1 : 0));
    if (mx != 0.0f || my != 0.0f) {
      const float sp = MAP_PAN_PX * (b.run ? 3.0f : 1.0f) * dt / ui::mapPpc(m.zoom);
      // Kept on the world's one square, as the map shows it: the middle stops
      // at an edge rather than coming round from the other side.
      auto keep = [S](float c) { return c < 0.0f ? 0.0f : (c > S - 0.01f ? S - 0.01f : c); };
      m.cx = keep(m.cx + (mx * ca - my * sa) * sp);
      m.cy = keep(m.cy + (mx * sa + my * ca) * sp);
    }
    if (b.lookUp)   m.ang -= MAP_TURN * dt;
    if (b.lookDown) m.ang += MAP_TURN * dt;
    if (m.ang >  3.14159265f) m.ang -= 6.28318531f;
    if (m.ang < -3.14159265f) m.ang += 6.28318531f;
    const int dz = (int)b.step + (b.actEdge ? 1 : 0) - (b.buildEdge ? 1 : 0);
    if (dz) {
      int z = m.zoom + (dz > 0 ? 1 : -1);
      if (z < ui::mapZoomMin()) z = ui::mapZoomMin();
      if (z > ui::WMAP_ZOOM_N - 1) z = ui::WMAP_ZOOM_N - 1;
      if (z != m.zoom) { m.zoom = z; m.note = nullptr; sfx::play(sfx::kMenuMove); }
    }
    if (b.craftEdge) {
      // The Settings row's steps, round from the top to Auto, saved the same way.
      applyDist(ui::distStep(currentDist(), 1, true));
      saveDist();
      sfx::play(sfx::kMenuMove);
    }
    if (confirm) {
      m.cx = ui::mapPlayerX(g.game);
      m.cy = ui::mapPlayerY(g.game);
      m.note = nullptr;
      sfx::play(sfx::kMenuMove);
    }
    // T on a keyboard; JUMP on the touch pad, which has no T.
    const bool touch = hal::caps().kFly == nullptr;
    if (b.consoleEdge || (touch && b.jump && !g.mapJumpWas)) {
      if (m.zoom != ui::WMAP_ZOOM_N - 1) {
        m.note = "Zoom all the way in to teleport";
        sfx::play(sfx::kCraftFail);
      } else if (game::teleportWorld(g.game, floorf(m.cx) + 0.5f, floorf(m.cy) + 0.5f)) {
        m.note = nullptr;
        sfx::play(sfx::kCraft);
        g.mapJumpWas = b.jump;
        enterPlay();
        return;
      } else {
        m.note = "Nowhere to stand there";
        sfx::play(sfx::kCraftFail);
      }
    }
  }
  g.mapJumpWas = b.jump;
  m.dist = currentDist();
  m.reach = render::maxDist();
  ui::worldMap(g.game, m);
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

// The pause card, and Settings in its place when opened from it: the same
// screen, so ESC from Settings is one level up and the dev tools' screen names
// stay as they are.
void screenPause(bool confirm, bool cancel) {
  const hal::Buttons& b = hal::buttons();
  if (s_inSettings) buildSettings();
  // The world stays behind the card, frozen; the HUD is not drawn.
  scene::draw(g.game, true, false);
  s_menu.draw(nullptr);
  if (g.lockout) return;
  if (b.navUp)   { s_menu.move(-1); sfx::play(sfx::kMenuMove); }
  if (b.navDown) { s_menu.move(1);  sfx::play(sfx::kMenuMove); }
  if (s_inSettings) {
    settingsInput(b, confirm, cancel);
    return;
  }
  if (s_inSize) {
    if (cancel) { backToPause(ui::PR_NEW); return; }
    if (!confirm) return;
    world::setNextSize((world::WorldSize)s_rows[s_menu.index()]);
    s_inSize = false;
    startRun();
    return;
  }
  if (cancel) { resume(); return; }
  if (!confirm) return;
  switch (s_rows[s_menu.index()]) {
    case ui::PR_RESUME: resume(); break;
    case ui::PR_SETTINGS:
      openSettings();
      sfx::play(sfx::kMenuMove);
      break;
    case ui::PR_MOD:
      // The console T opens in play; ESC in it comes back here (frame()).
      s_consoleFromPause = true;
      console::open();
      break;
    case ui::PR_CONTROLS:
      g.ctrlFrom = SCR_PAUSE;
      go(SCR_CONTROLS);
      break;
    case ui::PR_NEW:
      openSizeCard();
      sfx::play(sfx::kMenuMove);
      break;
    case ui::PR_QUIT:
      s_menu.close();
      go(SCR_TITLE);
      break;
    // The browser only (ui::pauseItems): the run as a file to keep, and the
    // picker for one. The card stays up; the page says what happened, and a
    // save it takes starts that run (main_web.cpp).
    case ui::PR_SAVE:
      hal::saveGame();
      sfx::play(sfx::kMenuMove);
      break;
    case ui::PR_LOAD:
      hal::loadGame();
      sfx::play(sfx::kMenuMove);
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
  // In the shop room the shop's own tune plays, day or night, in place of
  // the day's.
  const bool inShop = s_music && inRun() && !g.game.dead && g.game.inShop &&
                      !hal::ownMusicOn();
  const bool wantMusic = s_music && inRun() && !g.game.dead && !inShop &&
                         g.game.phase == game::PH_DAY && !hal::ownMusicOn();
  sfx::shopMusicSet(inShop);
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

// ---- still screens (UI_SPEC 8) ------------------------------------------------

// The screens where nothing moves unless the player does: the world behind a
// card is frozen and drawn from game state, never from the clock.
bool stillScreen() {
  switch (g.scr) {
    case SCR_TITLE: case SCR_CREDITS: case SCR_CONTROLS: case SCR_PAUSE:
    case SCR_DEAD: case SCR_GONE: case SCR_MAP:
      return true;
    default:
      return false;
  }
}

uint32_t fnv(uint32_t h, uint32_t v) {
  for (int i = 0; i < 4; ++i, v >>= 8) h = (h ^ (v & 0xff)) * 16777619u;
  return h;
}

// Everything a still screen shows that can change without a key going down:
// the browser's files loading, the fog settling on a new draw distance, the
// controls card's names when the page turns into a touch page, a dev tool
// moving the player, a held touch button lit on the board's ghost pad.
uint32_t stillKey(const hal::Buttons& b) {
  uint32_t h = 2166136261u;
  h = fnv(h, (uint32_t)g.scr | (uint32_t)g.ctrlFrom << 8 | (uint32_t)g.titleSel << 16);
  h = fnv(h, s_menu.isOpen() ? (uint32_t)s_menu.index() + 1 : 0);
  h = fnv(h, (uint32_t)s_inSize << 31);
  h = fnv(h, (uint32_t)s_inSettings | (uint32_t)s_sound << 1 | (uint32_t)s_music << 2 |
             (uint32_t)ui::diagnostics() << 3 | (uint32_t)render::distOverride() << 4 |
             (uint32_t)s_record << 5 | (uint32_t)g.game.hasBed << 6 |
             (uint32_t)hal::ownMusicOn() << 7 | (uint32_t)s_turn << 8);
  h = fnv(h, (uint32_t)(render::fogDist() * 4.0f));
  h = fnv(h, (uint32_t)(render::maxDist() * 4.0f));
  h = fnv(h, s_best);
  h = fnv(h, (uint32_t)(uintptr_t)&hal::caps());
  h = fnv(h, (uint32_t)hal::pictureCount() | (uint32_t)hal::musicCount() << 16);
  h = fnv(h, (uint32_t)ui::splashIndex());
  const raycast::Camera& c = g.game.cam;
  h = fnv(h, (uint32_t)(int32_t)(c.px * 64.0f));
  h = fnv(h, (uint32_t)(int32_t)(c.py * 64.0f));
  h = fnv(h, (uint32_t)(int32_t)(c.z * 64.0f));
  h = fnv(h, (uint32_t)(int32_t)(c.dx * 4096.0f));
  h = fnv(h, (uint32_t)(int32_t)(c.dy * 4096.0f));
  h = fnv(h, (uint32_t)(int32_t)c.horizon);
  h = fnv(h, (uint32_t)(int32_t)(g.map.cx * 64.0f));
  h = fnv(h, (uint32_t)(int32_t)(g.map.cy * 64.0f));
  h = fnv(h, (uint32_t)(int32_t)(g.map.ang * 4096.0f));
  h = fnv(h, (uint32_t)g.map.zoom | (uint32_t)(uintptr_t)g.map.note << 8);
  h = fnv(h, (uint32_t)b.left | (uint32_t)b.right << 1 | (uint32_t)b.fwd << 2 |
             (uint32_t)b.back << 3 | (uint32_t)b.act << 4 | (uint32_t)b.build << 5 |
             (uint32_t)b.lookUp << 6 | (uint32_t)b.lookDown << 7 |
             (uint32_t)b.lookCentre << 8 | (uint32_t)b.drop << 9 | (uint32_t)b.jump << 10 |
             (uint32_t)b.run << 11 | (uint32_t)b.fly << 12 | (uint32_t)b.down << 13);
  return h;
}

}  // namespace

// ---- shared with the dev tools ----------------------------------------------

void go(Screen s) {
  g.scr = s;
  g.lockout = LOCKOUT_FRAMES;
  g.enterStale = true;
  s_stillDrawn = 0;
  if (s == SCR_TITLE) g.titleSel = 0;   // Play is selected on every arrival
}

void openPauseMenu() {
  s_inSettings = false;
  s_inSize = false;
  s_rowN = ui::pauseItems(s_items, s_rows, hal::canPickFiles());
  s_menu.open("Paused", s_items, s_rowN);
}

Kept kept() {
  Kept k;
  k.best  = s_best;
  k.sound = s_sound;
  k.music = s_music;
  k.map   = ui::minimap();
  k.dist  = currentDist();
  k.turn  = s_turn;
  k.runOn = g.runOn;
  return k;
}

void keep(const Kept& k) {
  if (k.best > s_best) {
    s_best = k.best;
    s_prefs.putUInt("best", s_best);
  }
  if (k.sound != s_sound) {
    s_sound = k.sound;
    s_prefs.putBool("snd2", s_sound);
    sfx::setEnabled(s_sound);
  }
  if (k.music != s_music) {
    s_music = k.music;
    s_prefs.putBool("music", s_music);
  }
  if (k.map != ui::minimap()) {
    ui::setMinimap(k.map);
    s_prefs.putBool("map", k.map);
  }
  // The same limits as begin() puts on a stored draw distance.
  int dist = k.dist;
  if (dist < 0 || dist > raycast::MAX_DIST_CAP) dist = 0;
  if (dist > 0 && dist < 2) dist = 2;
  if (dist != currentDist()) {
    applyDist(dist);
    saveDist();
  }
  const int turn = ui::turnStep(k.turn, 0, false);
  if (turn != s_turn) {
    s_turn = turn;
    s_prefs.putInt("turn", s_turn);
  }
  applyTurn();
  g.runOn = k.runOn;
  g.ultraOn = false;
  g.runTapMs = 0;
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
  // Every new game is the same world: the title's Play, the pause card's New
  // world (at whichever size it picks), and a death with no bed all start on
  // DEFAULT_SEED, so the map is one place to learn. A different world is the
  // console's newworld: random with no seed, or newworld <seed>.
  startRunSeed(DEFAULT_SEED);
}

void resume() { enterPlay(); }

void startFight() {
  s_menu.close();
  fight::begin(g.fight, esp_random() | 1u);
  g.fightPaused = false;
  s_fbestShown = 0;
  g.tickAccum = 0;
  g.lastUs = micros();
  go(SCR_FIGHT);
}

uint32_t fightBest() { return s_fbest; }

void startCloud() {
  s_menu.close();
  cloud::begin(g.cloud, esp_random() | 1u);
  g.tickAccum = 0;
  g.lastUs = micros();
  sfx::play(sfx::kNeigh);
  go(SCR_CLOUD);
}

uint32_t cloudBest() { return s_cbest; }

// ---- app.h ------------------------------------------------------------------

void begin() {
  s_prefs.begin(NVS_NS, false);
  // A new game is the whole globe where it can carry the town (the browser):
  // 2240 cells round, nothing seen twice. The board keeps Small, which is all
  // its memory holds a town in. The pause card's New world still picks a size.
  if (world::canHoldTown()) world::setNextSize(world::WS_GLOBE);
  s_fbest = s_prefs.getUInt("fbest", 0);
  s_cbest = s_prefs.getUInt("cbest", 0);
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
  ui::setMinimap(s_prefs.getBool("map", false));

  // The rest of Settings: the day tune, a fixed draw distance (0 is Auto, the
  // governor) and the turn speed step, as a factor on the turn tune's default.
  s_music = s_prefs.getBool("music", true);
  int dist = (int)s_prefs.getInt("dist", ui::DIST_DEFAULT);
  if (dist < 0 || dist > raycast::MAX_DIST_CAP) dist = 0;
  if (dist > 0 && dist < 2) dist = 2;
  applyDist(dist);
  s_distSaved = currentDist();
  if (const game::TuneInfo* t = game::findTune("turn")) s_turnBase = *t->value;
  s_turn = ui::turnStep((int)s_prefs.getInt("turn", ui::TURN_NORMAL), 0, false);
  applyTurn();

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
  s_changed = true;

  // A frame that begins with the console open belongs to it: typed codes go
  // to the console, no Buttons are read, and the simulation stands still,
  // whether it was opened from play or from the pause card's Mod menu.
  if (console::isOpen()) {
    for (uint8_t c; (c = hal::typed()) != 0;) console::feedTyped(c);
    console::tick(dtMs);
    if (!console::isOpen()) {
      // Closed this frame: the key that closed it must not act on play.
      g.lockout = LOCKOUT_FRAMES;
      g.enterStale = true;   // the ENTER that ran the last line is still down
      g.tickAccum = 0;
      g.lastUs = micros();
      s_stillDrawn = 0;
      // diag and dist changed from the console are saved like the Settings rows.
      if (DEV_BUILD && ui::diagnostics() != s_diagSaved) {
        s_diagSaved = ui::diagnostics();
        s_prefs.putBool("diag", s_diagSaved);
      }
      saveDist();
      // Opened from the pause card: back to it, on the Mod menu row (a newworld
      // from the console has already left for the loading screen).
      const bool toPause = s_consoleFromPause && g.scr == SCR_PAUSE;
      s_consoleFromPause = false;
      if (toPause) {
        backToPause(ui::PR_MOD);
        scene::draw(g.game, true, false);
        s_menu.draw(nullptr);
        sound();
        return;
      }
    }
    drawConsoleFrame();
    touchpad::draw(true);          // the pad works over the console
    sound();
    return;
  }
  if (g.scr == SCR_PLAY && !g.lockout && b.consoleEdge) {
    s_consoleFromPause = false;
    console::open();
    while (hal::typed()) {}        // the key that opened it is not typed
    drawConsoleFrame();
    touchpad::draw(true);          // the pad works over the console
    sound();
    return;
  }
  while (hal::typed()) {}          // closed: typing goes nowhere

  // A still screen is drawn until both fields carry it, then left on the glass:
  // no drawing, and main.cpp sends nothing, until a key goes down or something
  // it shows changes.
  const bool still = stillScreen();
  const uint32_t key = still ? stillKey(b) : 0;
  // The world map moves for as long as a key is held, not only as it goes down.
  const bool mapHeld = g.scr == SCR_MAP && (b.left || b.right || b.fwd || b.back ||
                                            b.lookUp || b.lookDown);
  if (!still || key != s_stillKey || anyKey(b) || b.step || b.consoleEdge || mapHeld) {
    s_stillKey = key;
    s_stillDrawn = 0;
  }
  if (still && g.lockout == 0 && s_stillDrawn >= 2) {
    s_changed = false;
    sound();
    return;
  }
  if (still) ++s_stillDrawn;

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
    case SCR_UNUSED7:  break;
    case SCR_GONE:     screenGone(confirm);             break;
    case SCR_MAP:      screenMap(confirm, cancel, dtMs);  break;
    case SCR_FIGHT:    screenFight(confirm, cancel);    break;
    case SCR_CLOUD:    screenCloud(confirm, cancel);    break;
    case SCR_COUNT:    break;
  }
  touchpad::draw(g.scr == SCR_PLAY || g.scr == SCR_FIGHT || g.scr == SCR_CLOUD);

  sound();
}

bool frameChanged() { return s_changed; }

}  // namespace app
