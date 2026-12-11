// =============================================================================
//  test_fight — the fight mode's rules (fight.h): the key combos, the blasts,
//  the guard, the rounds, the power-ups, and a long run of random keys.
//  Host only, env native.
// =============================================================================
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "fight.h"

using namespace fight;

void setUp(void) {}
void tearDown(void) {}

// A run past its intro, with an opponent that stands still and thinks of
// nothing, and no power-up on the way, unless a test asks for them.
static State fresh(uint32_t seed = 7) {
  State s;
  begin(s, seed);
  Input none;
  while (s.phase == PH_INTRO) tick(s, none);
  s.think = 30000;
  s.ai = Input();
  s.nextPick = 30000;
  return s;
}

static void hush(State& s) { s.think = 30000; s.ai = Input(); s.nextPick = 30000; }

// Holds `in` for n ticks, the opponent kept still; returns every event raised.
static uint32_t hold(State& s, const Input& in, int n) {
  uint32_t ev = 0;
  for (int i = 0; i < n; ++i) { hush(s); ev |= tick(s, in); }
  return ev;
}

// Taps a key: down for three ticks, up for two.
static uint32_t tap(State& s, const Input& in) {
  Input none;
  uint32_t ev = hold(s, in, 3);
  ev |= hold(s, none, 2);
  return ev;
}

static Input key(char c) {
  Input in;
  switch (c) {
    case 'L': in.left = true; break;
    case 'R': in.right = true; break;
    case 'U': in.up = true; break;
    case 'D': in.down = true; break;
    case 'P': in.punch = true; break;
    case 'K': in.kick = true; break;
    case 'B': in.punch = in.kick = true; break;
    default: break;
  }
  return in;
}

// Taps each key of a combo in turn (the player faces right at the start).
static uint32_t combo(State& s, const char* keys) {
  uint32_t ev = 0;
  for (const char* k = keys; *k; ++k) ev |= tap(s, key(*k));
  return ev;
}

static int playerShots(const State& s, ShotKind k) {
  int n = 0;
  for (const Shot& sh : s.shots) n += sh.kind == k && sh.fromPlayer;
  return n;
}

static void test_a_run_starts_on_round_one(void) {
  State s;
  begin(s, 3);
  TEST_ASSERT_EQUAL_INT(PH_INTRO, s.phase);
  TEST_ASSERT_EQUAL_INT(1, s.round);
  TEST_ASSERT_EQUAL_INT(K_BRAWLER, s.e.kind);
  TEST_ASSERT_EQUAL_INT(HP_PLAYER, s.p.hp);
  TEST_ASSERT_TRUE(s.p.x < s.e.x);
  // Nobody is hurt during the intro, whatever is pressed.
  Input in = key('P');
  for (int i = 0; i < 40; ++i) tick(s, in);
  TEST_ASSERT_EQUAL_INT(PH_INTRO, s.phase);
  for (int i = 0; i < 200 && s.phase == PH_INTRO; ++i) tick(s, Input());
  TEST_ASSERT_EQUAL_INT(PH_FIGHT, s.phase);
}

static void test_rounds_cycle_and_grow(void) {
  TEST_ASSERT_EQUAL_INT(K_BRAWLER, roundKind(1));
  TEST_ASSERT_EQUAL_INT(K_EMBER, roundKind(2));
  TEST_ASSERT_EQUAL_INT(K_PIG, roundKind(3));
  TEST_ASSERT_EQUAL_INT(K_FROST, roundKind(4));
  TEST_ASSERT_EQUAL_INT(K_QUAKER, roundKind(5));
  TEST_ASSERT_EQUAL_INT(K_CHAMPION, roundKind(6));
  TEST_ASSERT_EQUAL_INT(K_BRAWLER, roundKind(7));
  TEST_ASSERT_EQUAL_INT(K_CHAMPION, roundKind(12));
  for (int r = 1; r < 40; ++r) {
    TEST_ASSERT_TRUE(roundHp(r + 1) >= roundHp(r) || (r % 6 == 0));
    TEST_ASSERT_TRUE(roundKind(r) != K_DEXTER);
  }
}

static void test_down_forward_punch_is_a_fire_blast(void) {
  State s = fresh();
  s.e.x = 420; s.p.x = 80;
  const int hp0 = s.e.hp;
  const uint32_t ev = combo(s, "DRP") | hold(s, Input(), 12);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_FIRE, "no fire blast from down, forward, punch");
  TEST_ASSERT_EQUAL_INT(1, playerShots(s, SH_FIRE));
  // It flies across and lands.
  const uint32_t ev2 = hold(s, Input(), 90);
  TEST_ASSERT_TRUE(ev2 & FE_HIT);
  TEST_ASSERT_TRUE(s.e.hp < hp0);
  TEST_ASSERT_EQUAL_INT(0, playerShots(s, SH_FIRE));
}

static void test_down_back_punch_is_an_ice_blast_that_freezes(void) {
  State s = fresh();
  s.e.x = 300; s.p.x = 120;
  const uint32_t ev = combo(s, "DLP") | hold(s, Input(), 12);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_ICE, "no ice blast from down, back, punch");
  const uint32_t ev2 = hold(s, Input(), 60);
  TEST_ASSERT_TRUE(ev2 & FE_FREEZE);
  TEST_ASSERT_EQUAL_INT(A_FROZEN, s.e.act);
  // Frozen, the next blow counts half as much again, and wakes him.
  const int hp0 = s.e.hp;
  s.p.x = s.e.x - 44;
  hold(s, key('P'), 3);
  hold(s, Input(), 8);
  // A 6 punch times 1.5 is 9; 8 when it chains on the blast as a second hit.
  TEST_ASSERT_TRUE(hp0 - s.e.hp == 9 || hp0 - s.e.hp == 8);
  TEST_ASSERT_TRUE(s.e.act != A_FROZEN);
}

static void test_a_freeze_wears_off(void) {
  State s = fresh();
  s.e.x = 300; s.p.x = 120;
  combo(s, "DLP");
  hold(s, Input(), 70);
  TEST_ASSERT_EQUAL_INT(A_FROZEN, s.e.act);
  hold(s, Input(), 100);
  TEST_ASSERT_TRUE(s.e.act != A_FROZEN);
}

static void test_down_down_punch_is_an_uppercut(void) {
  State s = fresh();
  s.e.x = s.p.x + 44;
  const int hp0 = s.e.hp;
  const uint32_t ev = combo(s, "DDP") | hold(s, Input(), 20);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_UPPER, "no uppercut from down, down, punch");
  TEST_ASSERT_TRUE(ev & FE_HIT);
  TEST_ASSERT_TRUE(s.e.hp < hp0);
  TEST_ASSERT_EQUAL_INT(A_DOWN, s.e.act);
}

static void test_down_down_kick_is_a_quake_you_can_jump(void) {
  State s = fresh();
  s.e.x = 300; s.p.x = 120;
  const uint32_t ev = combo(s, "DDK") | hold(s, Input(), 14);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_QUAKE, "no quake from down, down, kick");
  TEST_ASSERT_EQUAL_INT(1, playerShots(s, SH_QUAKE));
  const int hp0 = s.e.hp;
  // The opponent in the air as it passes is not touched.
  s.e.y = 60; s.e.vy = 4.0f; s.e.act = A_JUMP;
  for (int i = 0; i < 40; ++i) { hush(s); if (s.e.y < 40) { s.e.y = 60; s.e.vy = 2.0f; } tick(s, Input()); }
  TEST_ASSERT_EQUAL_INT(hp0, s.e.hp);
  // On the floor it lands. (Frozen, so he cannot jump it: left free, an
  // opponent often does.)
  State t = fresh();
  t.e.x = 260; t.p.x = 120;
  combo(t, "DDK");
  t.e.act = A_FROZEN; t.e.t = 0;
  const uint32_t ev2 = hold(t, Input(), 60);
  TEST_ASSERT_TRUE(ev2 & FE_HIT);
  TEST_ASSERT_TRUE(t.e.hp < hp0);
}

static void test_the_comet_needs_a_full_bar(void) {
  State s = fresh();
  s.e.x = 400; s.p.x = 80;
  s.p.power = POWER_MAX - 1;
  uint32_t ev = tap(s, key('B')) | hold(s, Input(), 30);
  TEST_ASSERT_FALSE(ev & FE_COMET);
  hold(s, Input(), 40);
  s.p.power = POWER_MAX;
  const int hp0 = s.e.hp;
  ev = tap(s, key('B')) | hold(s, Input(), 80);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_COMET, "no comet from punch and kick on a full bar");
  TEST_ASSERT_TRUE(s.p.power < POWER_MAX);
  TEST_ASSERT_TRUE(hp0 - s.e.hp >= 25);
}

static void test_forward_twice_is_a_dash(void) {
  State s = fresh();
  s.e.x = 420; s.p.x = 80;
  const float x0 = s.p.x;
  Input r = key('R'), none;
  hold(s, r, 2); hold(s, none, 2); hold(s, r, 2);
  TEST_ASSERT_EQUAL_INT(A_DASH, s.p.act);
  hold(s, none, 14);
  TEST_ASSERT_TRUE(s.p.x - x0 > 50.0f);
  // Back twice hops away.
  State t = fresh();
  t.p.x = 200; t.e.x = 420;
  Input l = key('L');
  hold(t, l, 2); hold(t, none, 2); hold(t, l, 2);
  TEST_ASSERT_EQUAL_INT(A_HOP, t.p.act);
}

// The opponent throws a blow at the player from punching range.
static void foeSwings(State& s, Act a) {
  s.e.x = s.p.x + 44;
  s.e.face = -1;
  s.e.act = a;
  s.e.t = 0;
  s.e.struck = false;
}

static void test_holding_back_blocks(void) {
  State s = fresh();
  s.p.x = 200;
  foeSwings(s, A_PUNCH);
  uint32_t ev = hold(s, key('L'), 12);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_BLOCK, "a punch got through a guard");
  TEST_ASSERT_EQUAL_INT(HP_PLAYER, s.p.hp);
  // Standing still, it lands.
  State t = fresh();
  t.p.x = 200;
  foeSwings(t, A_PUNCH);
  ev = hold(t, Input(), 12);
  TEST_ASSERT_TRUE(ev & FE_HURT);
  TEST_ASSERT_TRUE(t.p.hp < HP_PLAYER);
}

static void test_a_sweep_needs_a_low_guard(void) {
  State s = fresh();
  s.p.x = 200;
  foeSwings(s, A_SWEEP);
  uint32_t ev = hold(s, key('L'), 16);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_HURT, "a standing guard stopped a sweep");
  State t = fresh();
  t.p.x = 200;
  foeSwings(t, A_SWEEP);
  Input lowBack; lowBack.left = lowBack.down = true;
  ev = hold(t, lowBack, 16);
  TEST_ASSERT_TRUE(ev & FE_BLOCK);
  TEST_ASSERT_EQUAL_INT(HP_PLAYER, t.p.hp);
}

static void test_hits_in_a_row_count_and_scale(void) {
  State s = fresh();
  s.p.x = 200; s.e.x = 244;
  const int hp0 = s.e.hp;
  hold(s, key('P'), 3); hold(s, Input(), 14);
  TEST_ASSERT_EQUAL_INT(1, s.combo);
  const int first = hp0 - s.e.hp;
  s.e.x = s.p.x + 44;
  hold(s, key('P'), 3); hold(s, Input(), 14);
  TEST_ASSERT_EQUAL_INT(2, s.combo);
  const int second = hp0 - first - s.e.hp;
  TEST_ASSERT_EQUAL_INT(6, first);
  TEST_ASSERT_TRUE(second < first && second > 0);
  TEST_ASSERT_TRUE(s.p.power > 0);
  hold(s, Input(), 120);
  TEST_ASSERT_EQUAL_INT(0, s.combo);
}

static void test_a_knock_out_brings_the_next_opponent(void) {
  State s = fresh();
  s.p.x = 200; s.e.x = 244;
  s.p.hp = 40;
  s.e.hp = 3;
  const uint32_t ev = hold(s, key('P'), 3) | hold(s, Input(), 8);
  TEST_ASSERT_TRUE(ev & FE_KO);
  TEST_ASSERT_EQUAL_INT(PH_KO, s.phase);
  TEST_ASSERT_EQUAL_INT(1, s.kos);
  uint32_t ev2 = 0;
  for (int i = 0; i < 400 && s.phase != PH_FIGHT; ++i) ev2 |= tick(s, Input());
  TEST_ASSERT_EQUAL_INT(PH_FIGHT, s.phase);
  TEST_ASSERT_TRUE(ev2 & FE_ROUND);
  TEST_ASSERT_EQUAL_INT(2, s.round);
  TEST_ASSERT_EQUAL_INT(K_EMBER, s.e.kind);
  TEST_ASSERT_EQUAL_INT(roundHp(2), s.e.hp);
  TEST_ASSERT_EQUAL_INT(70, s.p.hp);   // 40, and 30 back for the win
}

static void test_dexter_down_ends_the_run(void) {
  State s = fresh();
  s.p.x = 200;
  s.p.hp = 1;
  foeSwings(s, A_KICK);
  const uint32_t ev = hold(s, Input(), 16);
  TEST_ASSERT_TRUE(ev & FE_OVER);
  TEST_ASSERT_EQUAL_INT(PH_OVER, s.phase);
  TEST_ASSERT_EQUAL_INT(0, s.kos);
  // And it stays ended.
  hold(s, key('P'), 200);
  TEST_ASSERT_EQUAL_INT(PH_OVER, s.phase);
  TEST_ASSERT_EQUAL_INT(0, s.p.hp);
}

static void test_power_ups_drop_and_are_picked_up(void) {
  static const PickKind kKinds[4] = { PK_HEART, PK_FIRE, PK_ICE, PK_STAR };
  for (PickKind k : kKinds) {
    State s = fresh();
    s.p.x = 200; s.e.x = 420;
    s.p.hp = 50;
    s.pick.kind = k; s.pick.x = 204; s.pick.y = 30; s.pick.t = 0;
    const uint32_t ev = hold(s, Input(), 30);
    TEST_ASSERT_TRUE_MESSAGE(ev & FE_PICKUP, pickName(k));
    TEST_ASSERT_EQUAL_INT(PK_NONE, s.pick.kind);
    switch (k) {
      case PK_HEART: TEST_ASSERT_EQUAL_INT(75, s.p.hp); break;
      case PK_FIRE:  TEST_ASSERT_TRUE(s.p.fireUp > 0); break;
      case PK_ICE:   TEST_ASSERT_TRUE(s.p.iceUp > 0); break;
      default:       TEST_ASSERT_EQUAL_INT(50, s.p.power); break;
    }
  }
  // Left alone, one drops by itself in time.
  State s = fresh();
  s.p.x = 60; s.e.x = 440;
  s.nextPick = 420;
  uint32_t ev = 0;
  for (int i = 0; i < 600; ++i) { s.think = 30000; s.ai = Input(); ev |= tick(s, Input()); }
  TEST_ASSERT_TRUE(ev & FE_DROP);
}

static void test_a_fire_charm_makes_the_blast_stronger(void) {
  State a = fresh(), b = fresh();
  a.e.x = b.e.x = 300; a.p.x = b.p.x = 120;
  b.p.fireUp = 600;
  combo(a, "DRP"); combo(b, "DRP");
  hold(a, Input(), 70); hold(b, Input(), 70);
  TEST_ASSERT_TRUE(b.e.hp < a.e.hp);
}

// Two blasts that meet put each other out.
static void test_blasts_cancel(void) {
  State s = fresh();
  s.p.x = 100; s.e.x = 400;
  s.shots[0] = Shot(); s.shots[0].kind = SH_FIRE; s.shots[0].fromPlayer = true;
  s.shots[0].x = 200; s.shots[0].y = 58; s.shots[0].vx = 5;
  s.shots[1] = Shot(); s.shots[1].kind = SH_ICE; s.shots[1].fromPlayer = false;
  s.shots[1].x = 300; s.shots[1].y = 58; s.shots[1].vx = -4;
  hold(s, Input(), 30);
  TEST_ASSERT_EQUAL_INT(SH_NONE, s.shots[0].kind);
  TEST_ASSERT_EQUAL_INT(SH_NONE, s.shots[1].kind);
  TEST_ASSERT_EQUAL_INT(HP_PLAYER, s.p.hp);
}

// A piglet bounces along the floor, hurts on touch, and can be blocked.
static void test_a_piglet_bounces_and_bites(void) {
  State s = fresh();
  s.p.x = 100; s.e.x = 400;
  s.shots[0] = Shot(); s.shots[0].kind = SH_PIG; s.shots[0].fromPlayer = false;
  s.shots[0].x = 380; s.shots[0].y = 66; s.shots[0].vx = -3.9f;
  float lo = 999, hi = -999;
  uint32_t ev = 0;
  for (int i = 0; i < 120 && s.shots[0].kind == SH_PIG; ++i) {
    hush(s); ev |= tick(s, Input());
    if (s.shots[0].kind == SH_PIG) { if (s.shots[0].y < lo) lo = s.shots[0].y; if (s.shots[0].y > hi) hi = s.shots[0].y; }
  }
  TEST_ASSERT_TRUE_MESSAGE(hi - lo > 20.0f, "the piglet does not bounce");
  TEST_ASSERT_TRUE(lo >= 0.0f);
  TEST_ASSERT_TRUE_MESSAGE(ev & FE_HURT, "the piglet went through him");
  TEST_ASSERT_TRUE(s.p.hp < HP_PLAYER);
  // Guarded, it only chips.
  State t = fresh();
  t.p.x = 100; t.e.x = 400;
  t.shots[0] = Shot(); t.shots[0].kind = SH_PIG; t.shots[0].fromPlayer = false;
  t.shots[0].x = 380; t.shots[0].y = 66; t.shots[0].vx = -3.9f;
  ev = hold(t, key('L'), 120);
  TEST_ASSERT_TRUE(ev & FE_BLOCK);
  TEST_ASSERT_TRUE(t.p.hp >= HP_PLAYER - 1);
}

// The opponents play: left alone with a player who does nothing, each kind
// comes over and wins, and the ones with a blast use it.
static void test_every_opponent_fights(void) {
  for (int round = 1; round <= 6; ++round) {
    State s;
    begin(s, 11u * (uint32_t)round);
    s.round = (uint16_t)round;
    s.e.kind = roundKind(round);
    uint32_t ev = 0;
    for (int i = 0; i < 60 * 90 && s.phase != PH_OVER; ++i) { s.nextPick = 30000; ev |= tick(s, Input()); }
    char msg[64];
    snprintf(msg, sizeof msg, "%s never beat a player standing still", kindName(roundKind(round)));
    TEST_ASSERT_EQUAL_INT_MESSAGE(PH_OVER, s.phase, msg);
    if (roundKind(round) == K_EMBER) TEST_ASSERT_TRUE_MESSAGE(ev & FE_FIRE, "Ember threw no fire");
    if (roundKind(round) == K_FROST) TEST_ASSERT_TRUE_MESSAGE(ev & FE_ICE, "Frost threw no ice");
    if (roundKind(round) == K_QUAKER) TEST_ASSERT_TRUE_MESSAGE(ev & FE_QUAKE, "Quaker shook nothing");
    if (roundKind(round) == K_PIG) TEST_ASSERT_TRUE_MESSAGE(ev & FE_PIG, "the pig spat no piglet");
  }
}

// A plain player (walk in, punch and kick, throw fire from afar) beats the
// first opponent most of the time: round one is a way in, not a wall.
static void test_round_one_can_be_won(void) {
  int won = 0;
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    State s;
    begin(s, seed * 977u);
    for (int i = 0; i < 60 * 120 && s.kos == 0 && s.phase != PH_OVER; ++i) {
      Input in;
      const float d = s.e.x - s.p.x, ad = d < 0 ? -d : d;
      const bool fwdRight = d > 0;
      const int beat = i % 24;
      if (ad > 150) {
        // Down, forward, punch, over and over.
        const int ph = i % 40;
        if (ph < 3) in.down = true;
        else if (ph >= 5 && ph < 8) (fwdRight ? in.right : in.left) = true;
        else if (ph >= 10 && ph < 13) in.punch = true;
      } else if (ad > 56) {
        (fwdRight ? in.right : in.left) = true;
      } else {
        if (beat < 3) in.punch = true;
        else if (beat >= 12 && beat < 15) in.kick = true;
      }
      tick(s, in);
    }
    won += s.kos > 0;
  }
  printf("round one won %d of 20\n", won);
  TEST_ASSERT_TRUE_MESSAGE(won >= 12, "the first opponent is too hard for a plain player");
  TEST_ASSERT_TRUE_MESSAGE(won <= 20, "");
}

// Ten minutes of random keys over many runs: nothing leaves the arena, no
// number leaves its range, and a run that ends stays ended until begun again.
static void test_random_keys_keep_everything_in_range(void) {
  uint32_t r = 12345;
  auto rnd = [&]() { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
  State s;
  begin(s, 99);
  int runs = 1, maxRound = 1;
  Input in;
  for (int i = 0; i < 60 * 600; ++i) {
    if (i % 5 == 0) {
      const uint32_t v = rnd();
      in.left = v & 1; in.right = v & 2; in.up = (v & 12) == 12; in.down = v & 16;
      in.punch = v & 32; in.kick = v & 64;
    }
    tick(s, in);
    for (const Fighter* f : { &s.p, &s.e }) {
      TEST_ASSERT_TRUE(f->x >= (float)ARENA_L && f->x <= (float)ARENA_R);
      TEST_ASSERT_TRUE(f->y >= 0.0f && f->y < 200.0f);
      TEST_ASSERT_TRUE(f->hp >= 0 && f->hp <= f->hpMax);
      TEST_ASSERT_TRUE(f->power >= 0 && f->power <= POWER_MAX);
      TEST_ASSERT_TRUE(f->act < A_COUNT);
      TEST_ASSERT_TRUE(f->x == f->x && f->y == f->y);   // not NaN
    }
    if (s.round > maxRound) maxRound = s.round;
    if (s.phase == PH_OVER && s.phaseT > 120) { begin(s, rnd() | 1u); ++runs; }
  }
  printf("random keys: %d runs, furthest round %d\n", runs, maxRound);
  TEST_ASSERT_TRUE(runs >= 2);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_a_run_starts_on_round_one);
  RUN_TEST(test_rounds_cycle_and_grow);
  RUN_TEST(test_down_forward_punch_is_a_fire_blast);
  RUN_TEST(test_down_back_punch_is_an_ice_blast_that_freezes);
  RUN_TEST(test_a_freeze_wears_off);
  RUN_TEST(test_down_down_punch_is_an_uppercut);
  RUN_TEST(test_down_down_kick_is_a_quake_you_can_jump);
  RUN_TEST(test_the_comet_needs_a_full_bar);
  RUN_TEST(test_forward_twice_is_a_dash);
  RUN_TEST(test_holding_back_blocks);
  RUN_TEST(test_a_sweep_needs_a_low_guard);
  RUN_TEST(test_hits_in_a_row_count_and_scale);
  RUN_TEST(test_a_knock_out_brings_the_next_opponent);
  RUN_TEST(test_dexter_down_ends_the_run);
  RUN_TEST(test_power_ups_drop_and_are_picked_up);
  RUN_TEST(test_a_fire_charm_makes_the_blast_stronger);
  RUN_TEST(test_blasts_cancel);
  RUN_TEST(test_a_piglet_bounces_and_bites);
  RUN_TEST(test_every_opponent_fights);
  RUN_TEST(test_round_one_can_be_won);
  RUN_TEST(test_random_keys_keep_everything_in_range);
  return UNITY_END();
}
