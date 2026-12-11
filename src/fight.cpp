// =============================================================================
//  fight.cpp — the fight mode's rules (fight.h)
//
//  One tick: read the player's keys into a command, let the opponent think up
//  its own, move both, land their blows, fly the shots, drop a power-up now
//  and then, and move the round on when someone is down.
// =============================================================================
#include "fight.h"

#include <math.h>
#include <string.h>

namespace fight {

namespace {

// ---- numbers ------------------------------------------------------------------

constexpr float WALK_F = 2.3f, WALK_B = 1.7f;   // pixels a tick
constexpr float JUMP_V = 8.2f, JUMP_X = 2.7f;
constexpr float GRAV   = 0.42f;
constexpr float DASH_V = 6.2f;
constexpr int   DASH_T = 10, HOP_T = 14;
constexpr int   BODY_HALF = 15;                 // half a fighter's width
constexpr int   BODY_GAP  = 34;                 // two fighters stand no closer
constexpr int   STAND_H = 86, CROUCH_H = 54;

constexpr int   HIT_STUN = 15, BLOCK_STUN = 10;
constexpr int   DOWN_T = 56, RISE_SAFE = 24;
constexpr int   FREEZE_T = 80, FREEZE_STRONG = 140;
constexpr int   CHARM_T = 720;
constexpr int   COMBO_GAP = 45;                 // ticks between hits of one combo
constexpr int   SEQ_GAP = 26;                   // ticks between a combo's presses
constexpr int   TAP_GAP = 14;                   // ... and between a double tap's

constexpr int   INTRO_T = 80, KO_T = 110;
constexpr int   KO_HEAL = 30;

enum : uint8_t { F_MID = 0, F_LOW = 1, F_HIGH = 2, F_KNOCK = 4 };

struct Move { int8_t start, active, recover; int8_t reach; int8_t lo, hi; int8_t dmg; uint8_t flags; };
constexpr Move M_PUNCH = { 4, 4, 7, 50, 52, 74, 6, F_MID };
constexpr Move M_KICK  = { 7, 5, 11, 62, 30, 62, 9, F_MID };
constexpr Move M_SWEEP = { 8, 5, 14, 60, 0, 18, 8, F_LOW | F_KNOCK };
constexpr int  JK_FROM = 5, JK_REACH = 46, JK_DMG = 10;
constexpr int  UP_START = 3, UP_ACTIVE = 16, UP_SAFE = 10, UP_REACH = 42, UP_DMG = 13, UP_RECOVER = 16;
constexpr float UP_V = 7.6f;
constexpr int  CAST_START = 9, CAST_RECOVER = 16, COMET_START = 14, COMET_RECOVER = 22;
constexpr int  STOMP_START = 10, STOMP_RECOVER = 16;

constexpr float FIRE_V = 5.5f, ICE_V = 3.4f, ICE_V_STRONG = 4.6f, QUAKE_V = 4.2f, COMET_V = 7.0f;
constexpr int   FIRE_DMG = 14, FIRE_STRONG = 20, ICE_DMG = 6, QUAKE_DMG = 10, COMET_DMG = 30;
constexpr float PIG_V = 3.9f;
constexpr int   PIG_DMG = 8;
constexpr int   SHOT_Y = 58;                   // a blast flies at chest height
constexpr int   QUAKE_LIFE = 70;

// ---- helpers -------------------------------------------------------------------

uint32_t rnd(State& s) {
  uint32_t x = s.rng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  return s.rng = x ? x : 0x9E3779B9u;
}
int   pct(State& s) { return (int)(rnd(s) % 100u); }
float absf(float v) { return v < 0 ? -v : v; }

bool grounded(const Fighter& f) { return f.y <= 0.0f; }
bool freeToAct(const Fighter& f) {
  return f.act == A_IDLE || f.act == A_WALK || f.act == A_CROUCH;
}
bool lowStance(const Fighter& f) {
  return f.act == A_CROUCH || f.act == A_SWEEP || (f.act == A_BLOCK && f.crouchBlock);
}
void setAct(Fighter& f, Act a) { f.act = a; f.t = 0; f.struck = false; }

void say(State& s, const char* what, bool mine) {
  s.call = what; s.callT = s.tick; s.callMine = mine;
}

// What a fighter is asked to do this tick: the keys held, the ones that went
// down, and a special worked out from the presses (or chosen by the AI).
struct Cmd {
  Input in;
  bool  upEdge = false, punchEdge = false, kickEdge = false;
  bool  dash = false, hop = false;
  uint8_t special = SH_NONE;   // SH_FIRE, SH_ICE, SH_QUAKE, SH_COMET
  bool  upper = false;
};

bool ownShotLive(const State& s, bool mine) {
  for (const Shot& sh : s.shots)
    if (sh.kind != SH_NONE && sh.kind != SH_QUAKE && sh.fromPlayer == mine) return true;
  return false;
}

Shot* freeShot(State& s) {
  for (Shot& sh : s.shots) if (sh.kind == SH_NONE) return &sh;
  return nullptr;
}

// Starts a special if the fighter is free to. Returns the events it raises.
uint32_t startSpecial(State& s, Fighter& f, uint8_t k, bool mine) {
  if (!freeToAct(f) || !grounded(f)) return 0;
  switch (k) {
    case SH_FIRE: case SH_ICE:
      if (ownShotLive(s, mine)) return 0;
      setAct(f, A_CAST); f.cast = k;
      say(s, k == SH_FIRE ? "Fire blast" : "Ice blast", mine);
      return FE_SWING;
    case SH_COMET:
      if (f.power < POWER_MAX) return 0;
      f.power = 0;
      setAct(f, A_CAST); f.cast = SH_COMET;
      say(s, "Comet", mine);
      return FE_SWING;
    case SH_PIG: {
      // Two piglets in the air at most.
      int live = 0;
      for (const Shot& sh : s.shots) live += sh.kind == SH_PIG && sh.fromPlayer == mine;
      if (live >= 2) return 0;
      setAct(f, A_CAST); f.cast = SH_PIG;
      say(s, "Piglet", mine);
      return FE_SWING;
    }
    case SH_QUAKE:
      setAct(f, A_STOMP);
      say(s, "Quake", mine);
      return FE_SWING;
    default: return 0;
  }
}

uint32_t startUpper(State& s, Fighter& f, bool mine) {
  if (!freeToAct(f) || !grounded(f)) return 0;
  setAct(f, A_UPPER);
  f.safe = UP_SAFE;
  say(s, "Uppercut", mine);
  return FE_UPPER;
}

// ---- the player's keys --------------------------------------------------------

void pushSeq(State& s, char c) {
  for (int i = 0; i < 3; ++i) { s.seq[i] = s.seq[i + 1]; s.seqT[i] = s.seqT[i + 1]; }
  s.seq[3] = c; s.seqT[3] = s.tick;
}

// The last two presses are a then b, close together and not long ago.
bool seqIs(const State& s, char a, char b) {
  return s.seq[2] == a && s.seq[3] == b && s.tick - s.seqT[3] <= (uint32_t)SEQ_GAP &&
         s.seqT[3] - s.seqT[2] <= (uint32_t)SEQ_GAP;
}

Cmd playerCmd(State& s, const Input& in) {
  Cmd c;
  c.in = in;
  const Input& w = s.was;
  const bool fwdNow = s.p.face > 0 ? in.right : in.left, fwdWas = s.p.face > 0 ? w.right : w.left;
  const bool backNow = s.p.face > 0 ? in.left : in.right, backWas = s.p.face > 0 ? w.left : w.right;
  c.upEdge = in.up && !w.up;
  c.punchEdge = in.punch && !w.punch;
  c.kickEdge = in.kick && !w.kick;

  if (fwdNow && !fwdWas) {
    if (s.seq[3] == 'F' && s.tick - s.seqT[3] <= (uint32_t)TAP_GAP) c.dash = true;
    pushSeq(s, 'F');
  }
  if (backNow && !backWas) {
    if (s.seq[3] == 'B' && s.tick - s.seqT[3] <= (uint32_t)TAP_GAP) c.hop = true;
    pushSeq(s, 'B');
  }
  if (in.down && !w.down) pushSeq(s, 'D');
  if (c.upEdge) pushSeq(s, 'U');

  if ((c.punchEdge || c.kickEdge) && in.punch && in.kick && s.p.power >= POWER_MAX) {
    c.special = SH_COMET;
  } else if (c.punchEdge) {
    if (seqIs(s, 'D', 'F'))      c.special = SH_FIRE;
    else if (seqIs(s, 'D', 'B')) c.special = SH_ICE;
    else if (seqIs(s, 'D', 'D')) c.upper = true;
  } else if (c.kickEdge) {
    if (seqIs(s, 'D', 'D')) c.special = SH_QUAKE;
  }
  if (c.special != SH_NONE || c.upper) { memset(s.seq, 0, sizeof s.seq); c.dash = c.hop = false; }
  return c;
}

// ---- the opponent's thinking ---------------------------------------------------

bool canThrow(Kind k, uint8_t shot, int round) {
  switch (k) {
    case K_EMBER:    return shot == SH_FIRE;
    case K_FROST:    return shot == SH_ICE;
    case K_QUAKER:   return shot == SH_QUAKE;
    case K_PIG:      return shot == SH_PIG;
    case K_CHAMPION: return shot == SH_FIRE || shot == SH_ICE || shot == SH_QUAKE;
    case K_BRAWLER:  return false;
    default:         (void)round; return false;
  }
}

Cmd foeCmd(State& s) {
  Fighter& e = s.e;
  const Fighter& p = s.p;
  Cmd c;
  const int round = s.round;
  const int skill = 25 + 5 * round > 90 ? 90 : 25 + 5 * round;   // per cent
  const float dx = p.x - e.x, d = absf(dx);
  const bool pRight = dx > 0;

  // A threat is answered between thoughts: a shot coming in, a blow starting.
  if (freeToAct(e) && grounded(e)) {
    for (const Shot& sh : s.shots) {
      if (sh.kind == SH_NONE || !sh.fromPlayer) continue;
      const float gap = (sh.x - e.x) * (sh.vx > 0 ? -1.0f : 1.0f);   // ahead of it
      if (gap < 0 || gap > 96) continue;
      if (pct(s) >= skill / 3) continue;
      if (sh.kind == SH_QUAKE || pct(s) < 30) {
        s.ai = Input(); s.ai.up = true; c.upEdge = true;
      } else {
        s.ai = Input(); (pRight ? s.ai.left : s.ai.right) = true;
      }
      s.think = 14;
    }
    const bool swinging = p.act == A_PUNCH || p.act == A_KICK || p.act == A_SWEEP ||
                          p.act == A_JUMPKICK;
    if (swinging && p.t <= 2 && d < 76 && pct(s) < skill) {
      s.ai = Input();
      (pRight ? s.ai.left : s.ai.right) = true;
      s.ai.down = p.act == A_SWEEP;
      s.think = 12;
    }
  }

  // In the air and close: the jump kick.
  if (e.act == A_JUMP && d < 64 && e.vy < 2.0f && pct(s) < 20) c.kickEdge = true;

  if (--s.think > 0) { c.in = s.ai; return c; }
  s.think = (int16_t)((22 - round < 7 ? 7 : 22 - round) + (int)(rnd(s) % 6u));
  s.ai = Input();
  if (!freeToAct(e)) { c.in = s.ai; return c; }

  bool& fwd = pRight ? s.ai.right : s.ai.left;
  bool& back = pRight ? s.ai.left : s.ai.right;
  const int r = pct(s);
  const int lazy = 30 - 2 * round < 6 ? 6 : 30 - 2 * round;   // per cent doing nothing
  const uint8_t kShots[4] = { SH_FIRE, SH_ICE, SH_QUAKE, SH_PIG };
  uint8_t shot = SH_NONE;
  {
    const uint8_t pick = kShots[rnd(s) % 4u];
    if (canThrow(e.kind, pick, round)) shot = pick;
    else for (uint8_t k : kShots) if (canThrow(e.kind, k, round)) shot = k;
  }

  // A power-up on the floor is worth a walk, some of the time.
  if (s.pick.kind != PK_NONE && s.pick.y <= 0 && pct(s) < 30) {
    (s.pick.x > e.x ? s.ai.right : s.ai.left) = true;
    c.in = s.ai;
    return c;
  }

  if (r < lazy) {
    // stands and watches
  } else if (e.power >= POWER_MAX && d > 90 && pct(s) < 40 + skill / 2) {
    c.special = SH_COMET;
  } else if (d > 190) {
    if (shot != SH_NONE && pct(s) < 45) c.special = shot;
    else fwd = true;
  } else if (d > 76) {
    const int q = pct(s);
    if (q < 38) fwd = true;
    else if (q < 52) { fwd = true; s.ai.up = true; c.upEdge = true; }
    else if (q < 72 && shot != SH_NONE) c.special = shot;
    else if (q < 82) c.dash = true;
    else if (q < 92) back = true;
    else fwd = true;
  } else {
    const int q = pct(s);
    if (q < 34) c.punchEdge = true;
    else if (q < 58) c.kickEdge = true;
    else if (q < 72) { s.ai.down = true; c.kickEdge = true; }
    else if (q < 82 && (e.kind == K_CHAMPION || round >= 6)) c.upper = true;
    else if (q < 92) back = true;
    else c.hop = true;
  }
  c.in = s.ai;
  c.in.punch = c.punchEdge;
  c.in.kick = c.kickEdge;
  return c;
}

// ---- moving -------------------------------------------------------------------

// One fighter's own tick: timers, the act it is in, and what the command
// starts. Blows are landed afterwards, in strikes().
uint32_t drive(State& s, Fighter& f, const Fighter& foe, const Cmd& c, bool mine) {
  uint32_t ev = 0;
  ++f.t;
  if (f.safe > 0) --f.safe;
  if (f.fireUp > 0) --f.fireUp;
  if (f.iceUp > 0) --f.iceUp;

  switch (f.act) {
    case A_IDLE: case A_WALK: case A_CROUCH: {
      // Turn to face the opponent whenever free on the ground.
      f.face = foe.x >= f.x ? 1 : -1;
      const bool fw = f.face > 0 ? c.in.right : c.in.left;
      const bool bk = f.face > 0 ? c.in.left : c.in.right;
      f.vx = 0;
      if (c.special != SH_NONE) { ev |= startSpecial(s, f, c.special, mine); if (f.act == A_CAST || f.act == A_STOMP) break; }
      if (c.upper) { ev |= startUpper(s, f, mine); if (f.act == A_UPPER) break; }
      if (c.dash) { setAct(f, A_DASH); f.vx = DASH_V * (float)f.face; ev |= FE_JUMP; break; }
      if (c.hop)  { setAct(f, A_HOP); f.vx = -DASH_V * 0.8f * (float)f.face; f.vy = 3.6f; f.y = 0.01f; ev |= FE_JUMP; break; }
      if (c.kickEdge) {
        setAct(f, c.in.down ? A_SWEEP : A_KICK);
        ev |= FE_SWING;
        break;
      }
      if (c.punchEdge) { setAct(f, A_PUNCH); ev |= FE_SWING; break; }
      if (c.upEdge || (c.in.up && f.act != A_CROUCH && f.t > 6)) {
        setAct(f, A_JUMP);
        f.vy = JUMP_V; f.y = 0.01f;
        f.vx = fw ? JUMP_X * (float)f.face : (bk ? -JUMP_X * (float)f.face : 0.0f);
        ev |= FE_JUMP;
        break;
      }
      if (c.in.down) {
        if (f.act != A_CROUCH) setAct(f, A_CROUCH);
        break;
      }
      if (fw || bk) {
        if (f.act != A_WALK) setAct(f, A_WALK);
        f.vx = fw ? WALK_F * (float)f.face : -WALK_B * (float)f.face;
      } else if (f.act != A_IDLE) {
        setAct(f, A_IDLE);
      }
      break;
    }
    case A_JUMP:
      if (c.kickEdge) { setAct(f, A_JUMPKICK); ev |= FE_SWING; }
      break;
    case A_JUMPKICK:
      break;
    case A_PUNCH:
      if (f.t >= M_PUNCH.start + M_PUNCH.active + M_PUNCH.recover) setAct(f, A_IDLE);
      break;
    case A_KICK:
      if (f.t >= M_KICK.start + M_KICK.active + M_KICK.recover) setAct(f, A_IDLE);
      break;
    case A_SWEEP:
      if (f.t >= M_SWEEP.start + M_SWEEP.active + M_SWEEP.recover) setAct(f, c.in.down ? A_CROUCH : A_IDLE);
      break;
    case A_CAST: {
      const bool comet = f.cast == SH_COMET;
      const int start = comet ? COMET_START : CAST_START;
      if (f.t == start) {
        if (Shot* sh = freeShot(s)) {
          *sh = Shot();
          sh->kind = (ShotKind)f.cast;
          sh->fromPlayer = mine;
          sh->x = f.x + 26.0f * (float)f.face;
          sh->y = (float)SHOT_Y;
          if (f.cast == SH_FIRE) {
            sh->strong = f.fireUp > 0;
            sh->vx = FIRE_V * (float)f.face;
            ev |= FE_FIRE;
          } else if (f.cast == SH_ICE) {
            sh->strong = f.iceUp > 0;
            sh->vx = (sh->strong ? ICE_V_STRONG : ICE_V) * (float)f.face;
            ev |= FE_ICE;
          } else if (f.cast == SH_PIG) {
            sh->x = f.x + 26.0f * (float)f.face;   // the mouth, not the hands
            sh->y = 62.0f;                     // mouth height
            sh->vx = PIG_V * (float)f.face;
            ev |= FE_PIG;
          } else {
            sh->vx = COMET_V * (float)f.face;
            ev |= FE_COMET;
          }
        }
      }
      if (f.t >= start + (comet ? COMET_RECOVER : CAST_RECOVER)) setAct(f, A_IDLE);
      break;
    }
    case A_STOMP:
      if (f.t == STOMP_START) {
        if (Shot* sh = freeShot(s)) {
          *sh = Shot();
          sh->kind = SH_QUAKE;
          sh->fromPlayer = mine;
          sh->x = f.x + 20.0f * (float)f.face;
          sh->y = 0;
          sh->vx = QUAKE_V * (float)f.face;
          ev |= FE_QUAKE;
        }
      }
      if (f.t >= STOMP_START + STOMP_RECOVER) setAct(f, A_IDLE);
      break;
    case A_UPPER:
      if (f.t == UP_START) { f.vy = UP_V; f.y = 0.01f; f.vx = 1.2f * (float)f.face; }
      if (f.t > UP_START && grounded(f) && f.t >= UP_START + UP_ACTIVE + UP_RECOVER) setAct(f, A_IDLE);
      break;
    case A_DASH:
      if (f.t >= DASH_T) { f.vx = 0; setAct(f, A_IDLE); }
      break;
    case A_HOP:
      if (f.t >= HOP_T && grounded(f)) { f.vx = 0; setAct(f, A_IDLE); }
      break;
    case A_BLOCK:
      f.vx *= 0.8f;
      if (f.t >= BLOCK_STUN) {
        f.vx = 0;
        setAct(f, f.crouchBlock && c.in.down ? A_CROUCH : A_IDLE);
        f.crouchBlock = false;
      }
      break;
    case A_HIT:
      f.vx *= 0.85f;
      if (f.t >= HIT_STUN && grounded(f)) { f.vx = 0; setAct(f, A_IDLE); }
      break;
    case A_DOWN:
      if (grounded(f)) f.vx *= 0.8f;
      if (f.t >= DOWN_T && grounded(f)) { f.vx = 0; f.safe = RISE_SAFE; setAct(f, A_IDLE); }
      break;
    case A_FROZEN: {
      f.vx = 0;
      if (f.t >= (f.cast == 1 ? FREEZE_STRONG : FREEZE_T)) { f.cast = SH_NONE; setAct(f, A_IDLE); }
      break;
    }
    case A_KO:
      if (grounded(f)) f.vx *= 0.85f;
      break;
    default: break;
  }

  // Gravity, the floor and the walls.
  if (!grounded(f) || f.vy > 0) {
    f.y += f.vy;
    f.vy -= GRAV;
    if (f.y <= 0) {
      f.y = 0; f.vy = 0;
      if (f.act == A_JUMP || f.act == A_JUMPKICK) { f.vx = 0; setAct(f, A_IDLE); }
      else if (f.act == A_HIT) { f.vx *= 0.5f; }
    }
  }
  f.x += f.vx;
  if (f.x < (float)ARENA_L) f.x = (float)ARENA_L;
  if (f.x > (float)ARENA_R) f.x = (float)ARENA_R;
  return ev;
}

// Two fighters on the ground do not stand in each other.
void separate(Fighter& a, Fighter& b) {
  if (a.act == A_KO || b.act == A_KO || a.act == A_DOWN || b.act == A_DOWN) return;
  if (a.y > 40.0f || b.y > 40.0f) return;
  const float dx = b.x - a.x, d = absf(dx);
  if (d >= (float)BODY_GAP) return;
  const float push = ((float)BODY_GAP - d) * 0.5f, dir = dx >= 0 ? 1.0f : -1.0f;
  a.x -= push * dir; b.x += push * dir;
  if (a.x < (float)ARENA_L) { b.x += (float)ARENA_L - a.x; a.x = (float)ARENA_L; }
  if (b.x < (float)ARENA_L) { a.x += (float)ARENA_L - b.x; b.x = (float)ARENA_L; }
  if (a.x > (float)ARENA_R) { b.x -= a.x - (float)ARENA_R; a.x = (float)ARENA_R; }
  if (b.x > (float)ARENA_R) { a.x -= b.x - (float)ARENA_R; b.x = (float)ARENA_R; }
}

// ---- landing a blow ------------------------------------------------------------

// The height a fighter can be hit over, from lo to hi off the floor.
void hurtBand(const Fighter& f, float& lo, float& hi) {
  lo = f.y;
  hi = f.y + (float)(lowStance(f) ? CROUCH_H : STAND_H);
}

// A blow of dmg reaches def from the side dir (+1: it travels right). Works
// out the block, the damage, the stun and the knock-out. byPlayer: the player
// struck it. Returns the events; 0 with *landed false when nothing happened.
uint32_t land(State& s, Fighter& def, const Input& defIn, int dmg, uint8_t flags, int dir,
              bool byPlayer, int chip, bool freeze, bool strong, bool* landed) {
  *landed = false;
  if (def.safe > 0 || def.act == A_DOWN || def.act == A_KO) return 0;
  if (s.phase != PH_FIGHT) return 0;
  *landed = true;
  uint32_t ev = 0;
  Fighter& atk = byPlayer ? s.p : s.e;

  // The guard: back held, on the ground, not in the middle of anything.
  const bool away = dir > 0 ? defIn.right : defIn.left;
  const bool canGuard = grounded(def) && (freeToAct(def) || def.act == A_BLOCK);
  bool guarded = canGuard && away;
  if (guarded && (flags & F_LOW) && !defIn.down) guarded = false;
  if (guarded && (flags & F_HIGH) && defIn.down) guarded = false;
  if (guarded) {
    def.crouchBlock = defIn.down;
    setAct(def, A_BLOCK);
    def.vx = 2.6f * (float)dir;
    def.hp = (int16_t)(def.hp - chip < 1 ? 1 : def.hp - chip);   // chip never knocks out
    def.power = (int16_t)(def.power + 3 > POWER_MAX ? POWER_MAX : def.power + 3);
    if (byPlayer) s.combo = 0;
    return ev | FE_BLOCK;
  }

  const bool wasFrozen = def.act == A_FROZEN;
  if (wasFrozen) dmg = dmg * 3 / 2;
  if (byPlayer) {
    const bool chained = s.combo > 0 && s.tick - s.comboT <= (uint32_t)COMBO_GAP;
    s.combo = (uint8_t)(chained ? (s.combo < 99 ? s.combo + 1 : 99) : 1);
    s.comboT = s.tick;
    if (s.combo > s.bestCombo) s.bestCombo = s.combo;
    const int scale = 100 - 10 * (s.combo - 1) < 50 ? 50 : 100 - 10 * (s.combo - 1);
    dmg = dmg * scale / 100;
  } else {
    // An opponent hits softer in the early rounds and harder later on.
    const int scale = 75 + 5 * s.round > 140 ? 140 : 75 + 5 * s.round;
    dmg = dmg * scale / 100;
  }
  if (dmg < 1) dmg = 1;
  def.hp = (int16_t)(def.hp - dmg);
  atk.power = (int16_t)(atk.power + 8 > POWER_MAX ? POWER_MAX : atk.power + 8);
  def.power = (int16_t)(def.power + 4 > POWER_MAX ? POWER_MAX : def.power + 4);
  ev |= FE_HIT;
  if (!byPlayer) ev |= FE_HURT;

  if (def.hp <= 0) {
    def.hp = 0;
    setAct(def, A_KO);
    def.vx = 3.4f * (float)dir; def.vy = 5.0f;
    if (def.y <= 0) def.y = 0.01f;
    return ev | FE_KO;
  }
  if (freeze && !wasFrozen) {
    setAct(def, A_FROZEN);
    def.cast = strong ? 1 : 0;
    def.vx = 0;
    say(s, "Frozen", byPlayer);
    return ev | FE_FREEZE;
  }
  if ((flags & F_KNOCK) || !grounded(def)) {
    setAct(def, A_DOWN);
    def.vx = 3.0f * (float)dir;
    def.vy = 4.4f;
    if (def.y <= 0) def.y = 0.01f;
  } else {
    setAct(def, A_HIT);
    def.vx = 3.2f * (float)dir;
  }
  def.cast = SH_NONE;
  return ev;
}

// The blow atk is throwing, if it is in its active ticks and reaches def.
uint32_t strike(State& s, Fighter& atk, Fighter& def, const Input& defIn, bool byPlayer) {
  if (atk.struck) return 0;
  int reach = 0, dmg = 0;
  float lo = 0, hi = 0;
  uint8_t flags = F_MID;
  const Move* m = nullptr;
  switch (atk.act) {
    case A_PUNCH: m = &M_PUNCH; break;
    case A_KICK:  m = &M_KICK; break;
    case A_SWEEP: m = &M_SWEEP; break;
    case A_JUMPKICK:
      if (atk.t < JK_FROM) return 0;
      reach = JK_REACH; dmg = JK_DMG; flags = F_HIGH;
      lo = atk.y + 4.0f; hi = atk.y + 44.0f;
      break;
    case A_UPPER:
      if (atk.t < UP_START || atk.t > UP_START + UP_ACTIVE) return 0;
      reach = UP_REACH; dmg = UP_DMG; flags = F_MID | F_KNOCK;
      lo = atk.y + 30.0f; hi = atk.y + 112.0f;
      break;
    default: return 0;
  }
  if (m) {
    if (atk.t < m->start || atk.t >= m->start + m->active) return 0;
    reach = m->reach; dmg = m->dmg; flags = m->flags;
    lo = atk.y + (float)m->lo; hi = atk.y + (float)m->hi;
  }
  // In front of the attacker, as far as the limb reaches.
  const float gap = (def.x - atk.x) * (float)atk.face;
  if (gap < -8.0f || gap > (float)(reach + BODY_HALF)) return 0;
  float dLo, dHi;
  hurtBand(def, dLo, dHi);
  if (hi < dLo || lo > dHi) return 0;
  bool landed;
  const uint32_t ev = land(s, def, defIn, dmg, flags, atk.face, byPlayer, 0, false, false, &landed);
  if (landed) atk.struck = true;
  return ev;
}

// ---- shots --------------------------------------------------------------------

uint32_t shotsTick(State& s, const Input& pIn, const Input& eIn) {
  uint32_t ev = 0;
  for (Shot& sh : s.shots) {
    if (sh.kind == SH_NONE) continue;
    ++sh.t;
    sh.x += sh.vx;
    if (sh.kind == SH_PIG) {
      // It shoots straight out of the mouth, arcs down, and then bounces
      // along the floor.
      const float hop = fabsf(sinf((float)sh.t * 0.17f));
      const float bounce = 12.0f + 34.0f * hop;
      const float arc = 62.0f - 0.12f * (float)sh.t * (float)sh.t;
      sh.y = (sh.t < 24 && arc > bounce) ? arc : bounce;
    }
    if (sh.x < -30.0f || sh.x > 510.0f || (sh.kind == SH_QUAKE && sh.t > QUAKE_LIFE)) {
      sh.kind = SH_NONE;
      continue;
    }
    Fighter& def = sh.fromPlayer ? s.e : s.p;
    const Input& defIn = sh.fromPlayer ? eIn : pIn;
    const float half = sh.kind == SH_COMET ? 22.0f : (sh.strong ? 15.0f : 11.0f);
    if (absf(def.x - sh.x) > half + (float)BODY_HALF) continue;
    float lo, hi, dLo, dHi;
    if (sh.kind == SH_QUAKE)      { lo = 0; hi = 14; }
    else if (sh.kind == SH_COMET) { lo = sh.y - 30; hi = sh.y + 30; }
    else                          { lo = sh.y - half; hi = sh.y + half; }
    hurtBand(def, dLo, dHi);
    if (hi < dLo || lo > dHi) continue;
    int dmg = 0, chip = 0;
    uint8_t flags = F_MID;
    bool freeze = false;
    switch (sh.kind) {
      case SH_FIRE:  dmg = sh.strong ? FIRE_STRONG : FIRE_DMG; chip = 2; break;
      case SH_ICE:   dmg = ICE_DMG; chip = 1; freeze = true; break;
      case SH_QUAKE: dmg = QUAKE_DMG; chip = 2; flags = F_LOW | F_KNOCK; break;
      case SH_PIG:   dmg = PIG_DMG; chip = 1; break;
      default:       dmg = COMET_DMG; chip = 8; flags = F_MID | F_KNOCK; break;
    }
    bool landed;
    ev |= land(s, def, defIn, dmg, flags, sh.vx > 0 ? 1 : -1, sh.fromPlayer, chip, freeze,
               sh.strong, &landed);
    if (landed) sh.kind = SH_NONE;
  }
  // Two blasts that meet put each other out; a comet goes through.
  for (int i = 0; i < SHOTS; ++i)
    for (int j = i + 1; j < SHOTS; ++j) {
      Shot& a = s.shots[i];
      Shot& b = s.shots[j];
      if (a.kind == SH_NONE || b.kind == SH_NONE || a.fromPlayer == b.fromPlayer) continue;
      if (a.kind == SH_QUAKE || b.kind == SH_QUAKE) continue;
      if (absf(a.x - b.x) > 20.0f) continue;
      if (a.kind != SH_COMET) a.kind = SH_NONE;
      if (b.kind != SH_COMET) b.kind = SH_NONE;
    }
  return ev;
}

// ---- power-ups ----------------------------------------------------------------

uint32_t pickTick(State& s) {
  uint32_t ev = 0;
  Pickup& k = s.pick;
  if (k.kind == PK_NONE) {
    if (s.phase == PH_FIGHT && --s.nextPick <= 0) {
      const int r = pct(s);
      k.kind = r < 35 ? PK_HEART : (r < 60 ? PK_FIRE : (r < 85 ? PK_ICE : PK_STAR));
      k.x = (float)(80 + (int)(rnd(s) % 320u));
      k.y = 210.0f;
      k.t = 0;
      s.nextPick = (int16_t)(480 + (int)(rnd(s) % 300u));
      ev |= FE_DROP;
    }
    return ev;
  }
  if (k.y > 0) { k.y -= 3.0f; if (k.y < 0) k.y = 0; }
  else if (++k.t > 480) { k.kind = PK_NONE; return ev; }
  for (int i = 0; i < 2; ++i) {
    Fighter& f = i ? s.e : s.p;
    if (f.act == A_KO || f.act == A_DOWN || f.act == A_FROZEN) continue;
    if (absf(f.x - k.x) > 24.0f || absf(f.y - k.y) > 40.0f) continue;
    switch (k.kind) {
      case PK_HEART: f.hp = (int16_t)(f.hp + 25 > f.hpMax ? f.hpMax : f.hp + 25); break;
      case PK_FIRE:  f.fireUp = CHARM_T; break;
      case PK_ICE:   f.iceUp = CHARM_T; break;
      default:       f.power = (int16_t)(f.power + 50 > POWER_MAX ? POWER_MAX : f.power + 50); break;
    }
    say(s, pickName(k.kind), i == 0);
    k.kind = PK_NONE;
    ev |= FE_PICKUP;
    break;
  }
  return ev;
}

void nextOpponent(State& s) {
  Fighter e;
  e.kind = roundKind(s.round);
  e.hp = e.hpMax = (int16_t)roundHp(s.round);
  e.x = (float)(ARENA_R - 40);
  e.face = -1;
  s.e = e;
  for (Shot& sh : s.shots) sh.kind = SH_NONE;
  s.ai = Input();
  s.think = 30;
  s.combo = 0;
  s.phase = PH_INTRO;
  s.phaseT = 0;
  say(s, kindName(e.kind), false);
}

}  // namespace

// ---- the header's functions ------------------------------------------------------

const char* kindName(Kind k) {
  static const char* const kNames[K_COUNT] = { "Dexter", "Brawler", "Ember", "Frost", "Quaker",
                                               "Hamthrower", "Champion" };
  return kNames[k < K_COUNT ? k : 0];
}

const char* pickName(PickKind k) {
  switch (k) {
    case PK_HEART: return "Heart";
    case PK_FIRE:  return "Fire charm";
    case PK_ICE:   return "Ice charm";
    case PK_STAR:  return "Power star";
    default:       return "";
  }
}

Kind roundKind(int round) {
  if (round < 1) round = 1;
  if (round % 6 == 0) return K_CHAMPION;
  static const Kind kCycle[5] = { K_BRAWLER, K_EMBER, K_PIG, K_FROST, K_QUAKER };
  return kCycle[(round - 1 - round / 6) % 5];
}

int roundHp(int round) {
  if (round < 1) round = 1;
  int hp = 55 + 9 * round + (round % 6 == 0 ? 20 : 0);
  return hp > 190 ? 190 : hp;
}

void begin(State& s, uint32_t seed) {
  s = State();
  s.rng = seed ? seed : 1;
  s.p.kind = K_DEXTER;
  s.p.x = (float)(ARENA_L + 80);
  s.p.face = 1;
  s.round = 1;
  s.nextPick = 420;
  nextOpponent(s);
}

void skipTo(State& s, int round) {
  s.round = (uint16_t)(round < 1 ? 1 : round);
  nextOpponent(s);
}

bool doSpecial(State& s, ShotKind k) {
  if (s.phase != PH_FIGHT) return false;
  if (k == SH_NONE) return startUpper(s, s.p, true) != 0;
  return startSpecial(s, s.p, k, true) != 0;
}

uint32_t tick(State& s, const Input& in) {
  uint32_t ev = 0;
  ++s.tick;
  ++s.phaseT;

  if (s.phase == PH_INTRO) {
    // Nobody moves; keys pressed now still count toward a combo's first press.
    s.p.face = s.e.x >= s.p.x ? 1 : -1;
    (void)playerCmd(s, in);
    s.was = in;
    if (s.phaseT == 1) ev |= FE_ROUND;
    if (s.phaseT >= INTRO_T) { s.phase = PH_FIGHT; s.phaseT = 0; }
    return ev;
  }
  if (s.phase == PH_OVER) {
    // The fall plays out, then everything rests.
    Cmd none;
    ev |= drive(s, s.p, s.e, none, true);
    s.was = in;
    return 0;
  }

  Cmd pc = playerCmd(s, in);
  Cmd ec;
  if (s.phase == PH_FIGHT) ec = foeCmd(s);
  if (s.phase == PH_KO) { ec = Cmd(); }
  s.was = in;

  ev |= drive(s, s.p, s.e, pc, true);
  ev |= drive(s, s.e, s.p, ec, false);
  separate(s.p, s.e);
  ev |= strike(s, s.p, s.e, ec.in, true);
  ev |= strike(s, s.e, s.p, pc.in, false);
  ev |= shotsTick(s, pc.in, ec.in);
  ev |= pickTick(s);
  if (s.combo && s.tick - s.comboT > (uint32_t)COMBO_GAP * 2) s.combo = 0;

  if (s.phase == PH_FIGHT) {
    if (s.e.act == A_KO) {
      ++s.kos;
      s.phase = PH_KO;
      s.phaseT = 0;
    }
    if (s.p.act == A_KO) {
      s.phase = PH_OVER;
      s.phaseT = 0;
      ev |= FE_OVER;
    }
  } else if (s.phase == PH_KO && s.phaseT >= KO_T) {
    s.p.hp = (int16_t)(s.p.hp + KO_HEAL > s.p.hpMax ? s.p.hpMax : s.p.hp + KO_HEAL);
    ++s.round;
    nextOpponent(s);
  }
  return ev;
}

}  // namespace fight
