// =============================================================================
//  fight_view.inl — the fight mode's picture (fight.h holds the rules)
//
//  Included once, by ui.cpp, inside namespace ui, after its helpers.
//
//  Everything is rectangles on even columns, like the rest of the UI: an arena
//  of the world's own blocks under a sky, two block figures posed from the act
//  each is in, the shots, the power-up, and the bars and words along the top.
//
//  Nothing is told by color alone. Fire is a round ball with a tail and ice a
//  pointed shard; a frozen fighter stands in a pale box with the word over
//  him; each power-up carries its name; the player has a marker over his head.
//  Nothing flashes the whole screen.
// =============================================================================

namespace fv {

constexpr int FY = fight::FLOOR_Y;

struct Pal { uint16_t skin, tunic, trim, legs, dark; };

static Pal palOf(fight::Kind k) {
  switch (k) {
    case fight::K_DEXTER:   return { pack(0xe8, 0xc0, 0x98), pack(0x5c, 0xb8, 0x5c), pack(0xff, 0xe0, 0x66),
                                     pack(0x3a, 0x4a, 0x5a), pack(0x1c, 0x24, 0x2c) };
    case fight::K_BRAWLER:  return { pack(0xc8, 0xa0, 0x78), pack(0x8a, 0x8a, 0x8a), pack(0xd0, 0xd0, 0xd0),
                                     pack(0x4a, 0x3a, 0x2a), pack(0x20, 0x1a, 0x14) };
    case fight::K_EMBER:    return { pack(0xb0, 0x80, 0x58), pack(0xe0, 0x88, 0x30), pack(0xff, 0xe0, 0x66),
                                     pack(0x50, 0x30, 0x20), pack(0x24, 0x16, 0x10) };
    case fight::K_FROST:    return { pack(0xe0, 0xe8, 0xf0), pack(0x90, 0xc0, 0xd8), pack(0xf0, 0xf8, 0xff),
                                     pack(0x48, 0x60, 0x78), pack(0x1c, 0x28, 0x34) };
    case fight::K_QUAKER:   return { pack(0x9a, 0x94, 0x88), pack(0x6a, 0x50, 0x38), pack(0xb0, 0xa0, 0x80),
                                     pack(0x40, 0x38, 0x30), pack(0x1c, 0x18, 0x14) };
    case fight::K_PIG:      return { pack(0xf4, 0xa8, 0xb8), pack(0xe8, 0x88, 0xa0), pack(0xff, 0xd0, 0xd8),
                                     pack(0xd0, 0x70, 0x88), pack(0x70, 0x30, 0x40) };
    default:                return { pack(0xd8, 0xb0, 0x88), pack(0xe8, 0xe8, 0xe8), pack(0xec, 0xba, 0x38),
                                     pack(0x50, 0x48, 0x60), pack(0x20, 0x1c, 0x28) };
  }
}

// A rectangle on even columns, clipped to the canvas.
static void fr(int x, int y, int w, int h, uint16_t c) {
  x = even(x);
  w = even(w + 1);
  if (x < 0) { w += x; x = 0; }
  if (x + w > W) w = W - x;
  if (y < 0) { h += y; y = 0; }
  if (y + h > H) h = H - y;
  if (w <= 0 || h <= 0) return;
  render::rect(x, y, w, h, c);
}

// A filled circle, a row at a time.
static void disc(int cx, int cy, int r, uint16_t c) {
  for (int dy = -r; dy <= r; dy += 2) {
    int hw = 0;
    while ((hw + 1) * (hw + 1) + dy * dy <= r * r) ++hw;
    fr(cx - hw, cy + dy, 2 * hw, 2, c);
  }
}

// A diamond, wider than tall by `wide` over 8.
static void diamond(int cx, int cy, int r, int wide, uint16_t c) {
  for (int dy = -r; dy <= r; dy += 2) {
    const int a = dy < 0 ? -dy : dy;
    const int hw = (r - a) * wide / 8;
    if (hw > 0) fr(cx - hw, cy + dy, 2 * hw, 2, c);
  }
}

static void backdrop(int round) {
  // Four places, turn about: meadow, desert, snow, stone. The floor is the
  // world's own blocks, the sky a slow fade down to the horizon.
  struct Place { uint8_t top, under; uint8_t sky0[3], sky1[3]; uint8_t far[3], near[3]; };
  static const Place kPlace[4] = {
    { world::B_GRASS, world::B_DIRT,  { 0x10, 0x1c, 0x30 }, { 0x38, 0x58, 0x70 }, { 0x1c, 0x30, 0x2c }, { 0x16, 0x26, 0x1c } },
    { world::B_SAND,  world::B_SAND,  { 0x24, 0x18, 0x2c }, { 0x80, 0x58, 0x40 }, { 0x4a, 0x34, 0x28 }, { 0x3a, 0x28, 0x1c } },
    { world::B_SNOW,  world::B_STONE, { 0x0c, 0x14, 0x24 }, { 0x40, 0x54, 0x6c }, { 0x30, 0x3c, 0x4c }, { 0x24, 0x2c, 0x38 } },
    { world::B_MASONRY, world::B_STONE, { 0x0a, 0x0c, 0x14 }, { 0x2c, 0x2c, 0x38 }, { 0x20, 0x20, 0x28 }, { 0x16, 0x16, 0x1c } },
  };
  const Place& p = kPlace[(round - 1) & 3];
  for (int y = 0; y < FY; y += 2) {
    const int t = y * 256 / FY;
    render::rect(0, y, W, 2, pack((uint8_t)(p.sky0[0] + ((p.sky1[0] - p.sky0[0]) * t >> 8)),
                                  (uint8_t)(p.sky0[1] + ((p.sky1[1] - p.sky0[1]) * t >> 8)),
                                  (uint8_t)(p.sky0[2] + ((p.sky1[2] - p.sky0[2]) * t >> 8))));
  }
  // Far and near skylines of blocks, the same shapes every round.
  static const uint8_t kFar[15] = { 60, 44, 72, 90, 56, 40, 64, 100, 84, 48, 36, 70, 92, 58, 46 };
  static const uint8_t kNear[15] = { 24, 36, 20, 30, 48, 28, 18, 26, 40, 34, 22, 44, 26, 20, 32 };
  const uint16_t farC = pack(p.far[0], p.far[1], p.far[2]), nearC = pack(p.near[0], p.near[1], p.near[2]);
  for (int i = 0; i < 15; ++i) render::rect(i * 32, FY - kFar[i], 32, kFar[i], farC);
  for (int i = 0; i < 15; ++i) render::rect(i * 32, FY - kNear[i], 32, kNear[i], nearC);
  render::tileTex(0, FY, W, 16, p.top, true, 2);
  render::tileTex(0, FY + 16, W, H - FY - 16, p.under, false, 2, 150);
}

// One fighter, posed from his act. A box is given as a reach forward from his
// middle and a height off his feet, so the same lines draw him facing either
// way.
static void figure(const fight::Fighter& f, uint32_t tick, bool marker) {
  using namespace fight;
  Pal pal = palOf(f.kind);
  const bool frozen = f.act == A_FROZEN;
  if (frozen) {
    pal = { pack(0xd8, 0xec, 0xf4), pack(0xb0, 0xd4, 0xe4), pack(0xf0, 0xf8, 0xff),
            pack(0x90, 0xb4, 0xc8), pack(0x60, 0x80, 0x94) };
  }
  // Struck a moment ago: one shade lighter for four ticks, him only.
  if (f.act == A_HIT && f.t < 4) pal.tunic = pal.trim;
  const int cx = (int)f.x, feet = FY - (int)f.y;
  const int face = f.face;
  const bool heavy = f.kind == K_BRAWLER || f.kind == K_QUAKER || f.kind == K_CHAMPION;
  const int wide = heavy ? 4 : 0;
  auto box = [&](int dx, int dy, int w, int h, uint16_t c) {
    const int x = face > 0 ? cx + dx : cx - dx - w;
    fr(x, feet - dy - h, w, h, c);
  };

  // The shadow on the floor, smaller the higher he is.
  {
    const int sw = 34 - (int)f.y / 6 < 12 ? 12 : 34 - (int)f.y / 6;
    fr(cx - sw / 2, FY + 2, sw, 4, pack(0x08, 0x08, 0x08));
  }

  const bool lying = (f.act == A_DOWN || f.act == A_KO) && f.y <= 0;
  if (lying) {
    // Getting up: the last ticks of A_DOWN sit him up.
    box(-42, 0, 30, 10, pal.legs);
    box(-14, 0, 34, 16, pal.tunic);
    box(20, 0, 20, 18, pal.skin);
    box(20, 12, 20, 4, pal.trim);
    return;
  }

  const bool crouch = f.act == A_CROUCH || f.act == A_SWEEP || (f.act == A_BLOCK && f.crouchBlock);
  const bool air = f.y > 0 && f.act != A_DOWN && f.act != A_KO && f.act != A_HIT;
  int lean = 0;
  if (f.act == A_KICK) lean = -4;
  if (f.act == A_DASH) lean = 4;
  if (f.act == A_HIT || f.act == A_DOWN || f.act == A_KO) lean = -5;

  // Legs.
  int torsoY = 30;
  if (crouch) {
    box(-14, 0, 12, 14, pal.legs);
    box(4, 0, 12, 14, pal.legs);
    if (f.act == A_SWEEP && f.t >= 6) { box(6, 0, 50, 10, pal.legs); box(50, 0, 8, 12, pal.dark); }
    torsoY = 14;
  } else if (f.act == A_KICK) {
    box(-8, 0, 10, 30, pal.legs);
    if (f.t >= 5) { box(2, 34, 46, 10, pal.legs); box(44, 32, 10, 14, pal.dark); }
    else          { box(2, 14, 12, 18, pal.legs); }
  } else if (f.act == A_JUMPKICK) {
    box(-10, 12, 10, 18, pal.legs);
    box(2, 8, 38, 10, pal.legs);
    box(36, 4, 10, 14, pal.dark);
  } else if (air) {
    box(-10, 8, 10, 22, pal.legs);
    box(2, 12, 12, 18, pal.legs);
  } else if (f.act == A_STOMP && f.t < 10) {
    box(-10, 0, 10, 30, pal.legs);
    box(2, 14, 12, 16, pal.legs);
  } else {
    int a = 0, b = 0;
    if (f.act == A_WALK || f.act == A_DASH) {
      const int ph = (int)((tick / 5) & 3);
      a = ph == 1 ? 4 : 0;
      b = ph == 3 ? 4 : 0;
    }
    box(-10 - (f.act == A_DASH ? 4 : 0), a, 10, 30 - a, pal.legs);
    box(2 + (f.act == A_DASH ? 4 : 0), b, 10, 30 - b, pal.legs);
    box(-10, 0, 12, 4, pal.dark);
    box(2, 0, 12, 4, pal.dark);
  }

  // Back arm, torso, head.
  const int th = crouch ? 20 : 32;
  box(-17 + lean - wide / 2, torsoY + 6, 8, th - 10, pal.dark);
  box(-13 + lean - wide / 2, torsoY, 26 + wide, th, pal.tunic);
  box(-13 + lean - wide / 2, torsoY, 26 + wide, 4, pal.dark);            // belt
  const int headY = torsoY + th;
  const int hx = -9 + lean + (f.act == A_HIT ? -3 : 0);
  box(hx, headY, 22, crouch ? 20 : 22, pal.skin);
  box(hx, headY + (crouch ? 14 : 16), 22, 4, pal.trim);                  // headband
  if (!frozen) box(hx + 16, headY + 8, 4, 4, pal.dark);                  // the eye
  // What each kind wears on its head.
  switch (f.kind) {
    case K_EMBER:    box(hx + 4, headY + 22, 6, 8, pal.trim); box(hx + 12, headY + 22, 6, 12, pal.trim); break;
    case K_FROST:    box(hx - 2, headY + 20, 26, 4, pal.trim); box(hx + 6, headY + 24, 10, 6, pal.trim); break;
    case K_QUAKER:   box(hx - 2, headY + 18, 26, 6, pal.dark); break;
    case K_PIG:
      // Ears, a snout with its nostrils, a curl of tail; the mouth opens wide
      // to let a piglet out.
      box(hx, headY + 20, 6, 8, pal.legs); box(hx + 14, headY + 20, 6, 8, pal.legs);
      box(hx + 20, headY + 4, 10, 10, pal.trim);
      box(hx + 26, headY + 6, 2, 2, pal.dark); box(hx + 26, headY + 10, 2, 2, pal.dark);
      if (f.act == A_CAST) {
        // The piglet comes out of the MOUTH: the jaw drops open wide, dark
        // inside, and before it flies the piglet's snout shows between the
        // teeth. The hands stay down (see the front arm, below).
        box(hx + 8, headY - 8, 22, 12, pal.dark);           // the open mouth
        box(hx + 8, headY - 12, 22, 4, pal.skin);           // the dropped jaw
        box(hx + 26, headY + 2, 4, 2, pal.trim);            // teeth, top
        box(hx + 26, headY - 8, 4, 2, pal.trim);            // teeth, bottom
        if (f.t < 10) {                                     // on its way out
          box(hx + 18, headY - 6, 14, 8, pal.skin);
          box(hx + 30, headY - 4, 4, 4, pal.trim);
          box(hx + 24, headY - 2, 2, 2, pal.dark);
        }
      }
      box(-22 + lean, torsoY + 10, 6, 4, pal.trim); box(-24 + lean, torsoY + 14, 4, 6, pal.trim);
      break;
    case K_CHAMPION: box(hx, headY + 22, 4, 6, pal.trim); box(hx + 8, headY + 22, 6, 8, pal.trim);
                     box(hx + 18, headY + 22, 4, 6, pal.trim); break;
    case K_BRAWLER:  box(hx, headY + 20, 22, 2, pal.dark); break;
    default: break;
  }

  // Front arm.
  const int sh = torsoY + th - 10;   // shoulder height
  switch (f.act) {
    case A_PUNCH:
      if (f.t >= 3 && f.t < 10) { box(8, sh, 34, 8, pal.skin); box(40, sh - 2, 10, 12, pal.trim); }
      else                      { box(8, sh, 18, 8, pal.skin); box(24, sh - 2, 8, 12, pal.trim); }
      break;
    case A_CAST:
      if (f.kind == K_PIG) {
        // The pig throws nothing: its arm hangs at its side while it spits.
        box(8, torsoY + 4, 8, 20, pal.skin);
        break;
      }
      box(8, sh, 28, 8, pal.skin);
      box(8, sh - 12, 26, 8, pal.skin);
      break;
    case A_UPPER:
      box(6, sh + 4, 8, 34, pal.skin);
      box(4, sh + 36, 12, 10, pal.trim);
      break;
    case A_BLOCK:
      box(12, torsoY + 4, 8, th + 6, pal.skin);
      box(16, torsoY + 8, 6, th, pal.dark);
      break;
    case A_HIT: case A_DOWN: case A_KO:
      box(-22, sh + 6, 10, 8, pal.skin);
      break;
    default:
      box(8, sh - 2, 14, 8, pal.skin);
      box(18, sh, 8, 12, pal.trim);
      break;
  }

  if (frozen) {
    // The block of ice round him, and the word, so it does not rest on color.
    const int x = even(cx - 24), y = feet - 96;
    render::frameRect(x, y, 48, 96, 2, pack(0xf0, 0xf8, 0xff));
    render::textOutline(even(cx - render::textWidth("Frozen") / 2), y - 16, "Frozen", pack(0xf0, 0xf8, 0xff));
  }
  if (marker) {
    // A yellow arrow over the player's head.
    const int top = feet - (crouch ? 62 : 96) - 12;
    fr(cx - 6, top, 12, 2, YELLOW);
    fr(cx - 4, top + 2, 8, 2, YELLOW);
    fr(cx - 2, top + 4, 4, 2, YELLOW);
  }
}

static void shot(const fight::Shot& s) {
  using namespace fight;
  const int x = (int)s.x, y = FY - (int)s.y;
  const int back = s.vx > 0 ? -1 : 1;
  switch (s.kind) {
    case SH_FIRE: {
      // A round ball, a tail of smaller ones behind it.
      const int r = s.strong ? 14 : 10;
      for (int i = 3; i >= 1; --i)
        disc(x + back * i * (r - 1), y + ((s.t + i) & 2 ? 2 : -2), r - 2 * i, pack(0xd0, 0x30, 0x18));
      disc(x, y, r, pack(0xf0, 0x90, 0x20));
      disc(x, y, r - 4, pack(0xff, 0xe0, 0x66));
      disc(x - back * 2, y, r / 3, pack(0xff, 0xf8, 0xd0));
      break;
    }
    case SH_ICE: {
      // A long pointed shard, small crystals trailing.
      const int r = s.strong ? 14 : 10;
      diamond(x, y, r, 16, pack(0x40, 0x90, 0xf0));
      diamond(x, y, r - 4, 14, pack(0xe8, 0xf6, 0xff));
      for (int i = 1; i <= 2; ++i)
        diamond(x + back * (r * 2 + i * 10), y + (i & 1 ? -4 : 4), 4, 8, pack(0xc0, 0xe0, 0xf0));
      break;
    }
    case SH_QUAKE: {
      // The floor thrown up in steps, the tallest in front.
      const uint16_t c0 = pack(0x9a, 0x7a, 0x48), c1 = pack(0x5a, 0x44, 0x28);
      const int bob = (s.t & 4) ? 2 : 0;
      fr(x - 8, FY - 16 - bob, 16, 16 + bob, c0);
      fr(x - 8, FY - 16 - bob, 16, 4, c1);
      fr(x + back * 18 - 6, FY - 10, 12, 10, c0);
      fr(x + back * 32 - 4, FY - 6, 8, 6, c1);
      break;
    }
    case SH_PIG: {
      // A piglet, nose first: body, head and snout, an ear, legs that kick.
      const int f = -back;
      const uint16_t body = pack(0xf4, 0xa8, 0xb8), dark = pack(0x70, 0x30, 0x40), snout = pack(0xff, 0xd0, 0xd8);
      auto pb = [&](int dx, int dy, int w, int h, uint16_t c) {
        fr(f > 0 ? x + dx : x - dx - w, y + dy, w, h, c);
      };
      pb(-12, -8, 20, 14, body);
      pb(4, -12, 12, 12, body);
      pb(14, -8, 6, 6, snout);
      pb(10, -10, 2, 2, dark);
      pb(4, -16, 4, 4, dark);
      pb(-16, -8, 4, 4, snout);
      const int kick = (s.t & 4) ? 2 : 0;
      pb(-10 + kick, 6, 4, 6, dark);
      pb(2 - kick, 6, 4, 6, dark);
      break;
    }
    case SH_COMET: {
      for (int i = 5; i >= 1; --i)
        fr(x + (back > 0 ? i * 14 - 8 : -i * 14 - 8), y - 12 + i * 2, 16, 24 - i * 4, pack(0xb8, 0x82, 0x1e));
      disc(x, y, 20, pack(0xec, 0xba, 0x38));
      disc(x, y, 14, pack(0xff, 0xf0, 0xaa));
      disc(x, y, 6, pack(0xff, 0xff, 0xf0));
      break;
    }
    default: break;
  }
}

static void pickup(const fight::Pickup& k, uint32_t tick) {
  using namespace fight;
  if (k.kind == PK_NONE) return;
  // About to go: it blinks for its last two seconds.
  if (k.t > 360 && (tick & 8)) return;
  const int x = even((int)k.x - 12), y = FY - (int)k.y - 24;
  fr(x, y, 24, 24, pack(0x20, 0x20, 0x20));
  render::frameRect(x, y, 24, 24, 2, GRAY_LT);
  const int cx = x + 12, cy = y + 12;
  const char* word = "";
  switch (k.kind) {
    case PK_HEART:
      fr(cx - 8, cy - 6, 6, 6, pack(0xf0, 0xb4, 0xa4)); fr(cx + 2, cy - 6, 6, 6, pack(0xf0, 0xb4, 0xa4));
      fr(cx - 8, cy - 2, 16, 4, pack(0xf0, 0xb4, 0xa4)); fr(cx - 6, cy + 2, 12, 2, pack(0xf0, 0xb4, 0xa4));
      fr(cx - 4, cy + 4, 8, 2, pack(0xf0, 0xb4, 0xa4)); fr(cx - 2, cy + 6, 4, 2, pack(0xf0, 0xb4, 0xa4));
      word = "Heart";
      break;
    case PK_FIRE:
      disc(cx, cy + 2, 6, pack(0xf0, 0x90, 0x20));
      fr(cx - 2, cy - 8, 4, 6, pack(0xf0, 0x90, 0x20));
      disc(cx, cy + 2, 2, pack(0xff, 0xe0, 0x66));
      word = "Fire";
      break;
    case PK_ICE:
      diamond(cx, cy, 8, 8, pack(0xe8, 0xf6, 0xff));
      word = "Ice";
      break;
    default:
      fr(cx - 2, cy - 8, 4, 16, YELLOW);
      fr(cx - 8, cy - 2, 16, 4, YELLOW);
      fr(cx - 4, cy - 4, 8, 8, YELLOW);
      word = "Star";
      break;
  }
  render::textOutline(even(cx - render::textWidth(word) / 2), y - 16, word, TEXT_HI);
}

// A bar of w by h filled to num/den, from the left or from the right.
static void bar(int x, int y, int w, int h, int num, int den, bool fromRight, uint16_t fill) {
  fr(x - 2, y - 2, w + 4, h + 4, SHADOW);
  fr(x, y, w, h, pack(0x2a, 0x2a, 0x2a));
  if (num < 0) num = 0;
  if (num > den) num = den;
  const int f = even(w * num / (den > 0 ? den : 1));
  if (f > 0) fr(fromRight ? x + w - f : x, y, f, h, fill);
}

}  // namespace fv

const char* fightHint(bool touch, int line) {
  static const char* const kKeys[2] = { "W punch  A kick  Arrows move, jump, crouch",
                                        "Hold back to block  ESC moves and pause" };
  static const char* const kTouch[2] = { "MINE punch  BUILD kick  Arrows move",
                                         "Hold back to block  PAUSE moves and pause" };
  return (touch ? kTouch : kKeys)[line ? 1 : 0];
}

// The moves list, one line each, for the pause card. p and k are the punch
// and kick keys' names.
int fightMoves(char lines[][48], int max, const char* p, const char* k) {
  int n = 0;
  auto add = [&](const char* fmt, const char* a, const char* b) {
    if (n < max) snprintf(lines[n++], 48, fmt, a, b);
  };
  add("Punch %s  Kick %s  Sweep: low kick", p, k);
  add("Block: hold back (low: down and back)", "", "");
  add("Fire blast: down, forward, %s", p, "");
  add("Ice blast: down, back, %s (it freezes)", p, "");
  add("Uppercut: down, down, %s", p, "");
  add("Quake: down, down, %s (jump it)", k, "");
  add("Dash: forward twice  Hop: back twice", "", "");
  add("Comet: %s + %s, power bar full", p, k);
  return n;
}

void fightScreen(const fight::State& s, uint32_t best, bool paused) {
  using namespace fight;
  fv::backdrop(s.round);
  fv::pickup(s.pick, s.tick);
  // The one who is down is drawn first, under the one standing.
  if (s.p.act == A_KO || s.p.act == A_DOWN) { fv::figure(s.p, s.tick, true); fv::figure(s.e, s.tick, false); }
  else                                      { fv::figure(s.e, s.tick, false); fv::figure(s.p, s.tick, true); }
  for (const Shot& sh : s.shots) fv::shot(sh);

  // The bars: names, health with its number, power under it.
  char buf[48];
  render::textOutline(12, 4, kindName(s.p.kind), TEXT_HI);
  rightText(468, 4, kindName(s.e.kind), TEXT_HI, true);
  fv::bar(12, 22, 190, 12, s.p.hp, s.p.hpMax, false, GREEN);
  fv::bar(278, 22, 190, 12, s.e.hp, s.e.hpMax, true, GRAY_LT);
  snprintf(buf, sizeof buf, "%d", (int)s.p.hp);
  render::textOutline(206, 20, buf, TEXT_HI);
  snprintf(buf, sizeof buf, "%d", (int)s.e.hp);
  rightText(274, 20, buf, TEXT_HI, true);
  fv::bar(12, 42, 120, 6, s.p.power, POWER_MAX, false, YELLOW);
  fv::bar(348, 42, 120, 6, s.e.power, POWER_MAX, true, COIN_SH);
  render::textOutline(138, 36, s.p.power >= POWER_MAX ? "Comet ready" : "Power", s.p.power >= POWER_MAX ? YELLOW : GRAY_LT);
  snprintf(buf, sizeof buf, "Round %u", (unsigned)s.round);
  centred(240, 4, buf, YELLOW, 1, true);
  int y = 54;
  if (s.p.fireUp > 0) { snprintf(buf, sizeof buf, "Fire charm %d", s.p.fireUp / 60 + 1); render::textOutline(12, y, buf, TEXT_HI); y += 16; }
  if (s.p.iceUp > 0)  { snprintf(buf, sizeof buf, "Ice charm %d", s.p.iceUp / 60 + 1); render::textOutline(12, y, buf, TEXT_HI); y += 16; }
  if (s.combo >= 2)   { snprintf(buf, sizeof buf, "%u hits", (unsigned)s.combo); render::textOutline(12, y, buf, YELLOW, 2); }
  if (s.e.fireUp > 0) rightText(468, 54, "Fire charm", GRAY_LT, true);
  if (s.e.iceUp > 0)  rightText(468, s.e.fireUp > 0 ? 70 : 54, "Ice charm", GRAY_LT, true);

  // The words in the middle: the round coming up, a move just made, the end.
  if (s.phase == PH_INTRO) {
    snprintf(buf, sizeof buf, "Round %u", (unsigned)s.round);
    render::textOutline(even(240 - render::textWidth(buf, 2) / 2), 96, buf, YELLOW, 2);
    render::textOutline(even(240 - render::textWidth(kindName(s.e.kind), 2) / 2), 130, kindName(s.e.kind), TEXT_HI, 2);
  } else if (s.phase == PH_KO) {
    render::textOutline(even(240 - render::textWidth("Knock out", 2) / 2), 104, "Knock out", YELLOW, 2);
  } else if (s.phase == PH_FIGHT && s.phaseT < 40) {
    render::textOutline(even(240 - render::textWidth("Fight", 2) / 2), 104, "Fight", YELLOW, 2);
  } else if (s.call && s.tick - s.callT < 50 && s.phase == PH_FIGHT) {
    const int w = render::textWidth(s.call);
    render::textOutline(s.callMine ? 12 : even(468 - w), 110, s.call, s.callMine ? YELLOW : TEXT_HI);
  }

  const bool touch = hal::caps().kFly == nullptr;
  if (s.phase == PH_OVER && s.phaseT > 50) {
    render::dim(0, 0, W, H, 110);
    card(100, 70, 280, 176, "Knocked out");
    snprintf(buf, sizeof buf, "Opponents beaten  %u", (unsigned)s.kos);
    centred(240, 110, buf, TEXT_HI);
    if (s.kos > best && s.kos > 0) centred(240, 132, "A new best", YELLOW);
    else { snprintf(buf, sizeof buf, "Best  %lu", (unsigned long)best); centred(240, 132, buf, GRAY_LT); }
    snprintf(buf, sizeof buf, "Longest combo  %u hit%s", (unsigned)s.bestCombo, s.bestCombo == 1 ? "" : "s");
    centred(240, 154, buf, GRAY_LT);
    const Hint h[] = { { okKey(), "again" }, { backKey(), "title" } };
    hints(240, 206, h, 2, false);
  } else if (paused) {
    render::dim(0, 0, W, H, 90);
    card(16, 30, 448, 262, "Paused: the moves");
    char lines[8][48];
    const hal::Caps& c = hal::caps();
    const int n = fightMoves(lines, 8, c.kAct, c.kBuild);
    for (int i = 0; i < n; ++i) render::text(32, 62 + 22 * i, lines[i], i < 2 ? GRAY_LT : TEXT);
    const Hint h[] = { { okKey(), "back to the fight" }, { backKey(), "title" } };
    hints(240, 254, h, 2, false);
  } else if (s.phase != PH_OVER) {
    render::textShadow(8, 284, fightHint(touch, 0), GRAY_LT);
    render::textShadow(8, 302, fightHint(touch, 1), GRAY);
  }
}
