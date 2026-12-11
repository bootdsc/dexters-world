// =============================================================================
//  app_internal.h — the app's state, for app.cpp and the dev tools
//
//  Nothing else includes this. The dev tools drive the screens over USB the
//  same way the keyboard does, so they need the same handles.
// =============================================================================
#pragma once

#include <stdint.h>

#include "game.h"
#include "hud.h"
#include "ui.h"

namespace app {

// The seed every new game starts on (app.cpp, startRun): one world, the same
// each time. Picked from 400 Small worlds for its mix of grass, sand and snow
// and a castle whole inside the map.
constexpr uint32_t DEFAULT_SEED = 292;

// New screens go at the end: the web test reads these numbers. SCR_UNUSED7
// was the shop screen (retired 2026-12-03, the shop is a room in the world
// now); its number is kept so the ones after it stay put.
enum Screen : uint8_t { SCR_TITLE, SCR_PLAY, SCR_PAUSE, SCR_CRAFT, SCR_RECIPES,
                        SCR_CONTROLS, SCR_DEAD, SCR_UNUSED7, SCR_GONE,
                        SCR_BOOT, SCR_LOADING, SCR_CREDITS, SCR_MAP, SCR_FIGHT,
                        SCR_CLOUD,
                        SCR_COUNT };

// How long the empty grid is shown before the sign goes up, in frames.
constexpr int GONE_FRAMES = 90;

constexpr uint32_t TICK_US        = 1000000u / game::TICK_HZ;
constexpr int      MAX_CATCHUP    = 4;   // never simulate more than this per frame
constexpr int      LOCKOUT_FRAMES = 8;   // swallow the key that dismissed a card
constexpr uint32_t RUN_DOUBLE_MS = 250;  // two presses of the run key this close are ultra speed

struct Ctx {
  Screen      scr = SCR_BOOT;
  game::State game;
  uint32_t    tickAccum = 0;
  uint32_t    lastUs = 0;
  int         lockout = 0;
  // ENTER (lookCentre) still held from the press that changed screens: play
  // ignores it until it is let go, so Resume held past the lockout cannot
  // recentre the pitch.
  bool        enterStale = false;

  // Run is a toggle: each press of the run key flips runOn; runWas is the
  // key's state last frame, for the edge. Two presses within RUN_DOUBLE_MS
  // are ultra speed (ultraOn, with runOn), which the next single press ends,
  // back to a walk. runTapMs is when the last single press landed, 0 for none.
  bool        runOn = false;
  bool        runWas = false;
  bool        ultraOn = false;
  uint32_t    runTapMs = 0;

  // The book's cursor, the title's, and where the controls card goes back to:
  // it is reachable from two places, and "back" has to mean the one it was
  // opened from.
  int         book = 0;
  int         titleSel = 0;
  Screen      ctrlFrom = SCR_TITLE;

  // The frames since the world ender went off.
  int         goneFrames = 0;

  // The world map: where it looks, how it is turned and zoomed (kept from one
  // opening to the next, the middle put back on the player each time), and
  // the jump key's state last frame, for the touch pad's teleport.
  ui::MapView map;
  bool        mapJumpWas = false;

  // The fight mode (fight.h): its own little game, with nothing of the block
  // world in it. fightPaused: the moves list is up and the clock is stopped.
  fight::State fight;
  cloud::State cloud;   // the cloud kingdom's gate game (cloud.h)
  bool        fightPaused = false;

  // The old frame counter's switch. Nothing draws it now (the HUD engineer's
  // diagnostics overlay replaces it); the dev tools still flip it.
  bool        showFps = false;

  // The boot splash's start, in ms.
  uint32_t    bootMs = 0;

  // The loading screen: the run it starts, its phase (0 showing 0%, 1 about to
  // generate, 2 holding 100%), frames shown, progress, stage (-1: none; the
  // world::genStage names it from the percent) and tip. loadKeepTunes: the
  // console's newworld keeps the console tunables; every other new run resets them.
  uint32_t    loadSeed = 0;
  uint8_t     loadPhase = 0;
  uint8_t     loadFrames = 0;
  int         loadPct = 0;
  int         loadStage = -1;
  bool        loadKeepTunes = false;
  int         loadTip = 0;
  uint32_t    loadDoneMs = 0;
};

extern Ctx g;

// A new run on a fresh seed, through the loading screen.
void startRun();
// A new run on this seed, through the loading screen.
void startRunSeed(uint32_t seed);
void resume();
// Into the cloud kingdom, from play, on the chicken.
void startCloud();
uint32_t cloudBest();
// A new run of the fight mode, from its first opponent.
void startFight();
// The most opponents beaten in one fight run, as stored.
uint32_t fightBest();
void openPauseMenu();
// Every screen change goes through here: it swallows input for LOCKOUT_FRAMES.
void go(Screen s);

// What a save file keeps beside the run itself (web/main_web.cpp): the best
// night, the Settings card's values and the run toggle. dist in cells, 0 for
// Auto; turn a ui::turnStep index.
struct Kept {
  uint32_t best = 0;
  bool     sound = true, music = true, map = false;
  int      dist = 0;
  int      turn = ui::TURN_NORMAL;
  bool     runOn = false;
};
Kept kept();
// Takes them back, each applied and stored the way its Settings row does. The
// best night only ever goes up.
void keep(const Kept& k);

}  // namespace app
