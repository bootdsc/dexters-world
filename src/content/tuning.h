// =============================================================================
//  content/tuning.h — how the player and the mobs move, fight and think
//
//  Speeds, reaches, timers and the per-mob table. Units are in the comments.
//  Included by game.cpp only; edit here, the host tests say what broke.
// =============================================================================
#pragma once

#include <stdint.h>

#include "../game.h"
#include "../world.h"

namespace game {

// ---- tunables ---------------------------------------------------------------

constexpr float PLAYER_RADIUS = 0.26f;
constexpr float MOB_RADIUS    = 0.30f;
constexpr float MOVE_SPEED    = 6.2f;    // cells/second (twice the old 3.1)

// Looking up and down, in horizon pixels per second.
//
// Scaled with the range: the sweep is 560 pixels end to end, and a look control
// that takes four seconds to cross it is one you stop using.
//
// There is no return speed. Pitch is a held position, exactly like the facing
// angle next to it, and Input::lookCentre puts it back — a view that drifts back
// to rest the moment you stop asking cannot be pointed at a canopy.
constexpr float PITCH_SPEED  = 320.0f;

// How hard the eye is pulled toward the height of the ground under it, and how
// much of its speed survives each tick. Critically damped would settle without
// overshoot; this is deliberately a little under-damped, so cresting a block
// gives a small hop at the top and landing gives a small dip. That overshoot is
// the whole feeling of the step.
constexpr float EYE_PULL     = 0.50f;
constexpr float EYE_DAMP     = 0.55f;
constexpr float EYE_SNAP     = 0.004f;   // below this, stop integrating
constexpr float STRAFE_SCALE  = 0.55f;   // walking backwards is deliberately slow
constexpr float TURN_SPEED    = 2.7f;    // radians/second
// How far the player can reach to mine or to place, as a distance from the eye
// to the block face — the same number for both, as Minecraft uses.
//
// It was 6.6, and 6.6 was not chosen for feel — it was the smallest number the
// geometry allowed. At the resting tilt the aim ray leaves the eye at EYE = 1.2
// and descends TILT / PROJ = 0.1875 per cell, so the crosshair meets flat
// ground 6.40 cells out, 6.51 from the eye; anything shorter cannot reach the
// floor it is pointing at. Reach was pinned to that, and the cost was a player
// who could pull a block out of a cliff face from most of seven cells away.
//
// 5.0 unpins it, and what pays for the difference is the look keys. Below 6.51
// open flat ground is out of reach AT REST: the crosshair sits on it and
// nothing highlights until the player tilts down, which for 5.0 is about ten
// rows of the 250 the shear allows — a tap, not a hold. Every other case is
// unaffected, because anything with height to it — a wall, a pit floor, the
// block you are standing against — is nearer than the flat-ground contact and
// was always well inside reach.
//
// This is the number to move if that trade reads wrong. Toward 6.51 gives the
// floor back at rest and the long arm with it; toward Minecraft's 4.5 tightens
// the arm and asks for more of a look-down. It is the same number for placing,
// so it sets how far away you can build as well.
constexpr float REACH         = 5.0f;
constexpr float MELEE_REACH   = 1.9f;
constexpr float MELEE_DOT     = 0.55f;   // roughly a 110 degree swing arc
constexpr int   SWING_TICKS   = 18;
constexpr int   BUILD_TICKS   = 9;       // ~6 blocks/second, fast enough to wall up
constexpr int   FLOW_PERIOD   = 20;      // rebuild pathing 3x/second
constexpr int   IFRAME_TICKS  = 26;     // immunity after a mob lands a blow
constexpr int   HIT_FLASH     = 5;      // ticks a struck mob shows white
constexpr int   WHIFF_FRAME   = 7;      // the strike frame of the swing animation
constexpr int   HURT_TICKS    = 12;
// Well past raycast::MAX_DIST, so a mob is always something that walks in out
// of the dark rather than something that appears at the fog line.
constexpr float MIN_SPAWN_DIST= 16.0f;
// Radius of the crater, in cells, and — through detonate() below — the reach of
// the damage as well, which is CREEPER_BLAST + 1.
//
// One, down from two. A five-across crater is most of what you can see at a
// ten-cell draw distance: you come over a rise and the ground is missing, with
// no way to judge how far the hole goes. It is a plus-shape now, two blocks
// deep at the centre and one at the arms.
//
// The damage goes with it, because it is the same number and pretending
// otherwise would be a second constant that has to be kept honest by hand. The
// consequence is real and deliberate: contact is still 4 of the player's 10,
// but the sphere ends at 2.0 cells rather than 3.0, so a creeper that lights
// its fuse and does not close does 1 rather than 2. CREEPER_LUNGE is what it
// has to spend to earn the rest.
//
// Walling yourself in still has an answer. The centre column loses 2 blocks
// instead of 3, so a three-high wall takes about three blasts rather than two.
constexpr int   CREEPER_BLAST = 1;       // radius, in cells
constexpr float KNOCKBACK     = 0.55f;   // cells a mob is shoved by a landed hit
constexpr int   BURN_PERIOD   = 24;      // ticks between lava ticks, for anything standing in it

// ---- the heart --------------------------------------------------------------
// HEART_HEAL is in game.h, beside the item id: how much a heart is worth is a
// fact about the item rather than about this file, and the host tests assert on
// it directly.
//
// Ticks before it can be collected. Longer than a thrown item's DROP_ARM: the
// player is usually standing on top of a creeper when it dies, and a heart that
// vanishes on the same tick the corpse does is one the player never saw and
// cannot learn to want.
constexpr uint8_t HEART_ARM  = 12;      // 0.2 s
constexpr float   HEART_LOFT = 2.0f;    // cells/second, popped up off the body
constexpr uint16_t STUCK_TICKS = 15 * TICK_HZ;   // give up after this long going nowhere
constexpr float STUCK_DIST     = 8.0f;           // ...but only this far out

// How a mob spends a reposition. This is the whole of its personality on the
// field, and it is a table column rather than three branches inside updateMob
// because "what is a skeleton like" should be readable in one place.
enum ReposMode : uint8_t {
  RM_STAND,    // stands there and thinks about it -- the zombie's shamble
  RM_STRAFE,   // sidesteps along its circling direction -- the skeleton, post-shot
  RM_BACK,     // walks straight away -- the creeper, having thought better of it
};

struct MobInfo {
  int16_t  hp;
  float    speed;      // cells/second
  float    range;      // melee reach, fuse trigger, or firing range
  float    standoff;   // stops closing here and circles instead
  int16_t  damage;
  uint16_t cooldown;   // ticks between attacks, or fuse length
  uint16_t windup;     // ticks of committed telegraph before the blow lands
  // ---- what it is like ------------------------------------------------------
  float    sight;      // how far it can spot the player, given a clear line
  float    kite;       // closer than this and it backs off; 0 = never
  uint16_t aggroHold;  // ticks it keeps hunting after losing sight of them
  uint8_t  hesitate;   // ticks one reposition lasts
  uint8_t  balkOdds;   // per cent per SECOND of repositioning unprompted
  uint8_t  reposMode;  // ReposMode
};

// standoff is deliberately just outside range: a mob that walks all the way
// into the player fills the screen, hides what is behind it, and reads as a
// bug. Holding at arm's length and circling reads as intent.
// The skeleton has the longest sight because it has the longest range: a thing
// that shoots from seven cells and cannot see seven cells never shoots. The
// creeper holds a grudge longest, because a stalker that forgets you in four
// seconds is not stalking anything. And the zombie is the only kind that balks
// unprompted -- it is the only one whose hesitation is characterful rather than
// tactical, because the other two stop for a reason.
static const MobInfo kMob[MOB_COUNT] = {
  //  hp  speed  range  stand  dmg  cool  wind | sight  kite   hold          hes balk repos
  {   3,  1.35f, 1.80f, 1.60f,   1,  50,   16,   10.0f, 0.0f,  6 * TICK_HZ,  40,  25, RM_STAND  },
  {   2,  1.85f, 2.15f, 1.75f,   4,  75,    0,   12.0f, 0.0f, 10 * TICK_HZ,  70,   0, RM_BACK   },
  {   2,  1.05f, 7.00f, 5.20f,   1, 130,   26,   14.0f, 3.2f,  4 * TICK_HZ,  45,   0, RM_STRAFE },
};

constexpr float SEPARATION_R = 1.05f;   // how far mobs hold off each other
constexpr int   LOS_PERIOD   = 6;       // ticks between line-of-sight refreshes
constexpr float CREEPER_LUNGE = 1.45f;  // speed multiplier once the fuse is lit
constexpr uint8_t FLOW_HOLD   = 45;     // ticks on the grid after walking into something

// A creeper that has got this close and then stopped getting closer for this
// long lights its fuse anyway. The range check alone was not enough to deliver
// what the fuse is documented to be for — see the creeper branch in updateMob.
constexpr float    CREEPER_PRESS_REACH = 3.5f;
constexpr uint16_t CREEPER_PRESS_TICKS = 90;    // 1.5 s

// A siege is a trickle, not a flood. Left uncapped it fills the mob array with
// creepers that hold each OTHER at arm's length — see the same branch.
constexpr int SIEGE_CAP = 4;

// ---- awareness ---------------------------------------------------------------
// Close enough to notice whatever the light is doing -- footsteps, or a body
// blundering into yours in the dark. Without it a mob on the far side of a
// doorway you are pressed against never reacts, which reads as blindness rather
// than as stealth.
constexpr float    AGGRO_NEAR   = 3.0f;
// NOISE_TICKS is in game.h, beside the State::noise field it fills: how long
// the player stays loud is part of that field's contract rather than a private
// fact of this file, and the host tests set it directly.
constexpr float    HEAR_DIST    = 10.0f;
// Arrived at the cell it thought you were in. Loose, because the memory is a
// cell and a cell is a whole block wide.
constexpr float    ALERT_ARRIVE = 1.6f;
constexpr float    ALERT_SPEED  = 0.85f;   // heading somewhere, not chasing

// ---- being forgiving ---------------------------------------------------------
// The camera plane is PLANE_LEN half-widths across at unit distance, so the
// edge of the panel sits at atan(0.75) = 36.9 degrees off the look direction
// and its cosine is 1/sqrt(1 + PLANE_LEN^2) = 0.800 exactly. This is
// deliberately a little wider than that: a mob half off the edge of the screen
// has still been seen, and a boundary drawn exactly at the panel edge would
// flicker every time one straddled it.
constexpr float    SEEN_COS   = 0.72f;    // ~44 degrees
constexpr float    SEEN_DIST  = 12.0f;    // past the fog it is a shape, not a mob
// What "forgiving" is worth, numerically. A blow from behind winds up almost
// twice as slowly, comes round half again as rarely, and is abandoned outright
// about half the time it is considered.
constexpr uint32_t UNSEEN_BALK_PCT   = 45;
constexpr uint16_t UNSEEN_BALK_TICKS = 25;
constexpr float    UNSEEN_WINDUP_MUL = 1.75f;
constexpr float    UNSEEN_COOL_MUL   = 1.60f;

// ---- wandering ---------------------------------------------------------------
constexpr int      WANDER_RADIUS = 6;      // cells, either axis
constexpr int      WANDER_LEG    = 240;    // 4 s, and it has to fit in one byte
static_assert(WANDER_LEG <= 255, "Mob::repos is one byte");
constexpr float    WANDER_ARRIVE = 0.7f;
constexpr float    WANDER_SPEED  = 0.55f;  // a drift, not a march

// ---- facing ------------------------------------------------------------------
// How fast a mob's drawn heading catches up with the way it is actually walking.
// Smoothed rather than snapped to the step just taken: separation and the
// standoff circle jitter the per-tick movement vector by tens of degrees, and a
// sprite that swaps between its side view and its back view every other frame
// reads as a flicker rather than as a turn. About a 0.14 s time constant.
constexpr float    FACE_SMOOTH   = 0.12f;

}  // namespace game
