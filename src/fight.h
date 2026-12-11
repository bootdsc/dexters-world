// =============================================================================
//  fight.h — the fight mode: a side view, one against one, survival
//
//  A second game beside the block world, reached from the title. Dexter stands
//  on the left of a flat arena and opponents come one after another, each a
//  little stronger. A knocked out opponent gives some health back; Dexter
//  knocked out ends the run, and the score is how many went down first.
//
//  Everything here is the rules, with no drawing and no board in it, so the
//  host tests play it: positions are logical pixels on the 480 x 320 canvas,
//  time is ticks (game::TICK_HZ a second), and the only randomness is the
//  generator in State, seeded by begin().
//
//  The moves, facing right (they mirror):
//    walk            left, right          jump    up
//    crouch          down                 block   hold back (down-back for low)
//    punch, kick     the two buttons; crouching kick is a sweep, a kick in the
//                    air is a jump kick
//    dash, hop back  forward twice, back twice
//    fire blast      down, forward, punch     a fast shot, the hardest hit
//    ice blast       down, back, punch        a slow shot that freezes
//    uppercut        down, down, punch        rises, beats a jumper, knocks down
//    quake           down, down, kick         a wave along the floor: jump it
//    comet           punch and kick together with the power bar full
//
//  The view is fight_view.inl (hud.cpp); the screen is in app.cpp.
// =============================================================================
#pragma once

#include <stdint.h>

namespace fight {

constexpr int ARENA_L = 28, ARENA_R = 452;   // where a fighter's middle may stand
constexpr int FLOOR_Y = 262;                 // the floor's top row on the canvas
constexpr int HP_PLAYER = 100;
constexpr int POWER_MAX = 100;

// What the player holds this tick.
struct Input {
  bool left = false, right = false, up = false, down = false;
  bool punch = false, kick = false;
};

enum Kind : uint8_t {
  K_DEXTER,     // the player
  K_BRAWLER,    // fists and feet only
  K_EMBER,      // throws fire
  K_FROST,      // throws ice
  K_QUAKER,     // shakes the floor
  K_PIG,        // a pig that spits piglets
  K_CHAMPION,   // everything, every sixth round
  K_COUNT
};
const char* kindName(Kind k);

enum Act : uint8_t {
  A_IDLE, A_WALK, A_CROUCH, A_JUMP,
  A_PUNCH, A_KICK, A_SWEEP, A_JUMPKICK,
  A_CAST,       // throwing a blast (fire, ice or the comet)
  A_UPPER,      // the rising uppercut
  A_STOMP,      // the quake's stamp
  A_DASH, A_HOP,
  A_BLOCK,      // guard up, in block stun
  A_HIT,        // hit stun
  A_DOWN,       // knocked down, then getting up
  A_FROZEN,
  A_KO,
  A_COUNT
};

// SH_PIG is the pig's own: a piglet that bounces along. Dexter cannot throw it.
enum ShotKind : uint8_t { SH_NONE, SH_FIRE, SH_ICE, SH_QUAKE, SH_COMET, SH_PIG };
enum PickKind : uint8_t { PK_NONE, PK_HEART, PK_FIRE, PK_ICE, PK_STAR };
const char* pickName(PickKind k);

struct Fighter {
  Kind    kind = K_DEXTER;
  float   x = 0, y = 0;         // middle of the feet; y is the height off the floor
  float   vx = 0, vy = 0;
  int8_t  face = 1;             // +1 looks right
  Act     act = A_IDLE;
  int16_t t = 0;                // ticks into act
  bool    struck = false;       // this attack has already landed or been blocked
  int16_t hp = HP_PLAYER, hpMax = HP_PLAYER;
  int16_t power = 0;            // 0 .. POWER_MAX
  int16_t safe = 0;             // ticks nothing can hit him (getting up, uppercut)
  int16_t fireUp = 0, iceUp = 0;   // ticks a charm has left
  uint8_t cast = SH_NONE;       // what A_CAST is throwing
  bool    crouchBlock = false;  // the guard is low
};

struct Shot {
  ShotKind kind = SH_NONE;
  bool     fromPlayer = false;
  bool     strong = false;      // thrown under a charm
  float    x = 0, y = 0;        // middle; y is the height off the floor
  float    vx = 0;
  int16_t  t = 0;
};
constexpr int SHOTS = 6;

struct Pickup {
  PickKind kind = PK_NONE;
  float    x = 0, y = 0;        // y is the height off the floor; it falls to 0
  int16_t  t = 0;               // ticks on the floor
};

// Events a tick raised, for the sounds and the tests.
enum : uint32_t {
  FE_HIT = 1u << 0, FE_BLOCK = 1u << 1, FE_SWING = 1u << 2, FE_JUMP = 1u << 3,
  FE_FIRE = 1u << 4, FE_ICE = 1u << 5, FE_FREEZE = 1u << 6, FE_QUAKE = 1u << 7,
  FE_COMET = 1u << 8, FE_KO = 1u << 9, FE_PICKUP = 1u << 10, FE_ROUND = 1u << 11,
  FE_OVER = 1u << 12, FE_HURT = 1u << 13, FE_UPPER = 1u << 14, FE_DROP = 1u << 15,
  FE_PIG = 1u << 16,
};

enum Phase : uint8_t {
  PH_INTRO,     // the opponent's name is up; nobody can be hit
  PH_FIGHT,
  PH_KO,        // the opponent is down; the next one is on the way
  PH_OVER,      // Dexter is down: the run has ended
};

struct State {
  Fighter  p, e;                // the player, the opponent
  Shot     shots[SHOTS];
  Pickup   pick;
  Phase    phase = PH_INTRO;
  int16_t  phaseT = 0;
  uint16_t round = 1;           // the opponent's number, from 1
  uint16_t kos = 0;             // opponents knocked out: the score
  uint32_t tick = 0;
  uint32_t rng = 1;

  // The player's last direction presses, newest last, for the combos:
  // 'U', 'D', 'F', 'B' as he faced when each went down, and when.
  char     seq[4] = { 0, 0, 0, 0 };
  uint32_t seqT[4] = { 0, 0, 0, 0 };
  Input    was;                 // last tick's keys, for the edges

  // Hits in a row on the opponent without a break, and when the last landed.
  uint8_t  combo = 0;
  uint32_t comboT = 0;
  uint8_t  bestCombo = 0;

  // The opponent's thinking: ticks until it next decides, and what it holds.
  int16_t  think = 0;
  Input    ai;
  int16_t  nextPick = 0;        // ticks until the next power-up drops

  // The last line worth saying ("Fire blast", "Frozen"), and the tick it was
  // raised, for the view.
  const char* call = nullptr;
  uint32_t    callT = 0;
  bool        callMine = true;  // the player's move, not the opponent's
};

void     begin(State& s, uint32_t seed = 1);
uint32_t tick(State& s, const Input& in);   // returns FE_* bits

// The opponent a round brings: its kind and health.
Kind    roundKind(int round);
int     roundHp(int round);

// For the tests and the dev tools: makes the player do one special now, as if
// the keys had been pressed. False when he is not free to.
bool    doSpecial(State& s, ShotKind k);
// For the tests and the dev tools: brings on the opponent of that round now.
void    skipTo(State& s, int round);

}  // namespace fight
