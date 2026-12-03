// =============================================================================
//  game_mod.inl — the nephew's mod: points, the shop, the blasts
//
//  Included once, by game.cpp, just above playerAct: it uses the simulation's
//  own helpers (spark, kick, giveMat, spillAt, nextRand, the flow age), which
//  are file-static there. Not a translation unit of its own for that reason.
//
//  His one rule over all of it: nothing he owns ever hurts or pushes the
//  player. A blast takes blocks and mobs, never hearts; it cools any lava in
//  its reach first, so a crater cannot open onto lava under him; and nothing
//  here writes the player's position or velocity.
// =============================================================================

const SpecialInfo& specialInfo(uint8_t kind) {
  return kSpecial[kind < SI_COUNT ? kind : 0];
}

bool onBar(const State& s, uint8_t kind) {
  for (int i = 0; i < SLOT_N; ++i)
    if (s.slot[i] == specialId(kind)) return true;
  return false;
}

BuyResult buyCheck(const State& s, uint8_t kind) {
  if (kind == SI_SHOP || kind >= SI_SOLD_END) return BUY_NOT_SOLD;
  if (s.owned[kind]) return onBar(s, kind) ? BUY_ON_BAR : BUY_TAKEN;
  if (s.points < kSpecial[kind].price) return BUY_POOR;
  return BUY_OK;
}

// A slot for a shop item. Empty first; then a block stack, spilled at the
// player's feet; then a plain tool, dropped with its wear; then a shop item
// other than the spawner, the frame and the two building guns, which stays
// owned. Only a bar of nothing but those four could refuse, and the bar has
// ten slots.
static int freeSlotFor(State& s) {
  for (int i = 0; i < SLOT_N; ++i) if (s.slot[i] == SLOT_EMPTY) return i;
  for (int i = 0; i < SLOT_N; ++i) {
    const uint8_t it = s.slot[i];
    if (it >= world::B_COUNT) continue;
    // One pile carrying the whole stack. A pile per 255 was up to forty
    // drops into a sixteen-slot ring, which recycled most of the stack away.
    const int n = s.inv[it];
    s.inv[it] = 0;
    s.slot[i] = SLOT_EMPTY;
    spillAt(s, it, n, s.cam.px, s.cam.py, (float)s.feetZ + 0.3f);
    return i;
  }
  for (int i = 0; i < SLOT_N; ++i) {
    if (!isTool(s.slot[i])) continue;
    spawnDrop(s, s.slot[i], 1, s.dur[i], s.cam.px, s.cam.py,
              (float)s.feetZ + 0.3f, 0.0f, 0.0f, 0.0f, 0);
    s.slot[i] = SLOT_EMPTY;
    s.dur[i] = 0;
    return i;
  }
  // Goods next, spilled whole like a block stack. Without this pass the last
  // one below handed their slot over and left the count behind with no slot.
  for (int i = 0; i < SLOT_N; ++i) {
    const uint8_t it = s.slot[i];
    if (!isGood(it)) continue;
    const int n = s.goods[goodKind(it)];
    s.goods[goodKind(it)] = 0;
    s.slot[i] = SLOT_EMPTY;
    if (n > 0)
      spawnDrop(s, it, (uint16_t)n, 0, s.cam.px, s.cam.py, (float)s.feetZ + 0.3f,
                0.0f, 0.0f, 0.0f, 0);
    return i;
  }
  for (int k = 0; k < SLOT_N; ++k) {
    const int i = (s.sel + k) % SLOT_N;
    const uint8_t it = s.slot[i];
    if (it != specialId(SI_SHOP) && it != specialId(SI_FRAME) &&
        it != specialId(SI_CREATOR) && it != specialId(SI_ERASER))
      return i;
  }
  return -1;
}

BuyResult buy(State& s, uint8_t kind) {
  const BuyResult r = buyCheck(s, kind);
  if (r != BUY_OK && r != BUY_TAKEN) return r;
  const int i = freeSlotFor(s);
  if (i < 0) return BUY_NOT_SOLD;
  if (r == BUY_OK) {
    s.points -= kSpecial[kind].price;
    s.owned[kind] = true;
    reachMilestone(s, ML_FIRST_BUY);
  }
  s.slot[i] = specialId(kind);
  s.dur[i] = 0;
  s.sel = (uint8_t)i;            // in his hand when he walks out
  return r;
}

void grantFrame(State& s) {
  if (onBar(s, SI_FRAME)) return;
  const int i = freeSlotFor(s);
  if (i < 0) return;
  s.owned[SI_FRAME] = true;
  s.slot[i] = specialId(SI_FRAME);
  s.dur[i] = 0;
}

// The frame against the face the crosshair is on. Side faces only: a picture
// lying on a floor or a ceiling reads as a rug, not a picture.
static uint32_t placeFrame(State& s) {
  if (!s.aimValid || s.aimNZ != 0) return EV_CANT_PLACE;
  const int side = s.aimNX < 0 ? 0 : s.aimNX > 0 ? 1 : s.aimNY < 0 ? 2 : 3;
  // The face has to be open: a frame against a block already touching
  // another could never be seen.
  if (world::solidAt(s.aimX + s.aimNX, s.aimY + s.aimNY, s.aimZ)) return EV_CANT_PLACE;
  if (!world::addFrame(s.aimX, s.aimY, s.aimZ, side, s.frameSeq)) return EV_NO_ROOM;
  ++s.frameSeq;
  return EV_PLACE;
}

// A frame whose block has gone (mined, blasted, the world ended) comes down.
// Sixteen checks a tick at most, and none in a run with no frames.
static void sweepFrames() {
  for (int i = world::frameCount() - 1; i >= 0; --i) {
    const world::Frame& f = world::frame(i);
    if (!world::solidAt(f.x, f.y, f.z)) world::removeFrame(i);
  }
}

void leaveShop(State& s) {
  s.portalArmed = false;
  // He walks out of the portal facing away from it: in front of him is the
  // world, and the portal is one turn behind him to go back in.
  s.angle += 3.14159265f;
  raycast::setAngle(s.cam, s.angle);
  s.actHeld = s.buildHeld = true;   // the key that left the shop does nothing
}

// ---- blasts -------------------------------------------------------------------

static void queueBlast(State& s, int x, int y, int r, int delay) {
  for (int i = 0; i < MAX_BLASTS; ++i) {
    Blast& b = s.blasts[i];
    if (b.alive) continue;
    b.x = (int16_t)x; b.y = (int16_t)y;
    b.r = (uint8_t)(r > 255 ? 255 : r);
    b.delay = (uint16_t)delay;
    b.alive = true;
    return;
  }
}

// One blast from something he owns. Blocks go and score, mobs in reach go,
// the camera shakes; the player keeps every heart and stays where he is (the
// ground may leave from under him, and a fall never hurts here).
static uint32_t modBlast(State& s, int cx, int cy, int r) {
  world::quenchLava(cx, cy, r);
  const int n = world::explode(cx, cy, r);
  s.points += (uint32_t)n;

  const float r2 = (float)(r * r);
  for (int i = 0; i < MAX_MOBS; ++i) {
    Mob& m = s.mobs[i];
    if (!m.alive) continue;
    const float dx = world::deltaX(((float)cx + 0.5f), m.x), dy = world::deltaY(((float)cy + 0.5f), m.y);
    if (dx * dx + dy * dy > r2) continue;
    ++s.mobsDefeated;
    m.alive = false;               // gone, not detonated: a creeper's own
    spark(s, SP_DEATH, m.x, m.y, (float)m.z + 0.8f, 0, 255);   // blast hurts
  }

  // A puff at the centre and, for a big one, a ring that says how big.
  const float gz = (float)world::height(cx, cy) + 0.6f;
  spark(s, SP_BLAST, (float)cx + 0.5f, (float)cy + 0.5f, gz, 0, 255);
  const int ring = r > 4 ? 4 : 0;
  const float rr = (float)(r < 8 ? r : 8) * 0.7f;
  for (int k = 0; k < ring; ++k) {
    const float a = (float)k * 1.5708f + 0.785f;
    const float x = (float)cx + 0.5f + cosf(a) * rr;
    const float y = (float)cy + 0.5f + sinf(a) * rr;
    spark(s, SP_BLAST, x, y, (float)world::height((int)x, (int)y) + 0.6f, 0,
          180);
  }
  kick(s, (uint8_t)(r >= 20 ? 14 : 8));
  s_flowAge = FLOW_PERIOD;
  return EV_EXPLODE;
}

static void fireShot(State& s, uint8_t kind, uint8_t r, float x, float y,
                     float z, float vx, float vy, float vz, uint16_t life) {
  for (int i = 0; i < MAX_SHOTS; ++i) {
    Shot& sh = s.shots[i];
    if (sh.alive) continue;
    sh.x = x; sh.y = y; sh.z = z;
    sh.vx = vx; sh.vy = vy; sh.vz = vz;
    sh.kind = kind; sh.r = r; sh.life = life;
    sh.alive = true;
    return;
  }
}

// Mega dynamite's chain: the throw lands, then four more go off ahead of it,
// along the way it was thrown.
static void dynamiteChain(State& s, int x, int y, float dx, float dy) {
  const float l = sqrtf(dx * dx + dy * dy);
  if (l < 1e-4f) { dx = s.cam.dx; dy = s.cam.dy; }
  else { dx /= l; dy /= l; }
  for (int k = 1; k <= DYN_FOLLOW_N; ++k)
    queueBlast(s, x + (int)(dx * 14.0f * (float)k),
               y + (int)(dy * 14.0f * (float)k), DYN_FOLLOW, 10 * k);
}

// ---- on each block broken, for the four shop pickaxes ---------------------------

static void breakNeighbour(State& s, int x, int y, int z) {
  uint8_t m = 0, b = 0;
  if (world::mine(x, y, z, 1 << 20, m, b) != world::MINE_BROKE) return;
  s.points += 1;
  noteMined(s, m);
  const uint8_t yield = (m == world::B_GRASS) ? (uint8_t)world::B_DIRT : m;
  giveMat(s, yield, b);           // what the bar cannot take is not spilled:
  spark(s, SP_BREAK, (float)x + 0.5f, (float)y + 0.5f, (float)z + 0.5f, m,
        120);                     // four piles a block would bury the floor
}

static uint32_t modOnBreak(State& s, uint8_t kind, int x, int y, int z) {
  uint32_t ev = 0;
  switch (kind) {
    case SI_XL_PICK: {
      // The four around it, in the plane of the face that was hit: a top face
      // takes its four flat neighbours, a side face the ones beside and above
      // and below.
      const int nx = s.aimNX, ny = s.aimNY, nz = s.aimNZ;
      if (nz != 0) {
        breakNeighbour(s, x + 1, y, z); breakNeighbour(s, x - 1, y, z);
        breakNeighbour(s, x, y + 1, z); breakNeighbour(s, x, y - 1, z);
      } else if (nx != 0) {
        breakNeighbour(s, x, y + 1, z); breakNeighbour(s, x, y - 1, z);
        breakNeighbour(s, x, y, z + 1); breakNeighbour(s, x, y, z - 1);
      } else {
        (void)ny;
        breakNeighbour(s, x + 1, y, z); breakNeighbour(s, x - 1, y, z);
        breakNeighbour(s, x, y, z + 1); breakNeighbour(s, x, y, z - 1);
      }
      world::resetDamage(x, y, z);
      break;
    }
    case SI_SUPER_PICK:
      ev |= modBlast(s, (int)s.cam.px, (int)s.cam.py, SUPER_BLAST);
      break;
    case SI_TNT_PICK: {
      // Four TNT, fanned a little, lobbed ahead.
      for (int k = 0; k < TNT_N; ++k) {
        const float a = ((float)k - 1.5f) * 0.14f;
        const float c = cosf(a), sn = sinf(a);
        const float dx = s.cam.dx * c - s.cam.dy * sn;
        const float dy = s.cam.dx * sn + s.cam.dy * c;
        const float sp = 0.30f + 0.08f * (float)k;
        fireShot(s, SH_TNT, TNT_BLAST, s.cam.px + dx * 0.5f,
                 s.cam.py + dy * 0.5f, s.cam.z - 0.2f, dx * sp, dy * sp,
                 0.16f, (uint16_t)(4 * TICK_HZ));
      }
      break;
    }
    case SI_ULTRA_PICK: {
      // A beam from the eye through the block that just broke, onward until
      // it hits something.
      float dx = (float)x + 0.5f - s.cam.px, dy = (float)y + 0.5f - s.cam.py;
      float dz = (float)z + 0.5f - s.cam.z;
      const float l = sqrtf(dx * dx + dy * dy + dz * dz);
      if (l > 1e-4f) { dx /= l; dy /= l; dz /= l; }
      fireShot(s, SH_BEAM, ULTRA_BLAST, s.cam.px, s.cam.py, s.cam.z - 0.1f,
               dx * 1.5f, dy * 1.5f, dz * 1.5f, (uint16_t)(2 * TICK_HZ));
      break;
    }
    default: break;
  }
  return ev;
}

// ---- tap items ------------------------------------------------------------------

static uint32_t placePortal(State& s) {
  if (!s.aimValid) return EV_CANT_PLACE;
  // The underside of an overhang: the side-face rule would put the portal on
  // the roof, out of sight. Refused, as placeFrame does.
  if (s.aimNZ < 0) return EV_CANT_PLACE;
  int x = s.aimX, y = s.aimY, fromZ = s.aimZ + 1;
  if (!s.aimOnTop) { x += s.aimNX; y += s.aimNY; fromZ = s.aimZ; }
  if (world::isBedrock(x, y)) return EV_CANT_PLACE;
  const uint8_t z = world::surfaceUnder(x, y, fromZ);
  if (z == world::NO_SURFACE) return EV_CANT_PLACE;
  s.portalOn = true;
  s.portalX = (int16_t)x; s.portalY = (int16_t)y; s.portalZ = z;
  s.portalArmed = !((int)s.cam.px == x && (int)s.cam.py == y);
  spark(s, SP_TRAIL, (float)x + 0.5f, (float)y + 0.5f, (float)z + 1.0f,
        TR_HOOK, 255);
  return EV_PLACE;
}

static uint32_t modUse(State& s, uint8_t kind) {
  switch (kind) {
    case SI_SHOP:
      return placePortal(s);

    case SI_ROD_PICK:
      if (!s.hooked) {
        if (!s.aimValid) return EV_WHIFF;
        s.hooked = true;
        s.hookX = s.aimX; s.hookY = s.aimY; s.hookZ = s.aimZ;
        return EV_SWING;
      } else {
        // The hooked block first, then three more on along the line from the
        // player through it.
        s.hooked = false;
        uint32_t ev = modBlast(s, s.hookX, s.hookY, ROD_BLAST);
        float dx = (float)s.hookX + 0.5f - s.cam.px;
        float dy = (float)s.hookY + 0.5f - s.cam.py;
        const float l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-4f) { dx = s.cam.dx; dy = s.cam.dy; }
        else { dx /= l; dy /= l; }
        for (int k = 1; k <= ROD_FOLLOW_N; ++k)
          queueBlast(s, s.hookX + (int)(dx * (float)ROD_BLAST * (float)k),
                     s.hookY + (int)(dy * (float)ROD_BLAST * (float)k),
                     ROD_BLAST, 10 * k);
        return ev;
      }

    case SI_MEGA_DYNAMITE:
      if (s.useCool) return 0;
      s.useCool = (uint16_t)DYN_COOL;
      fireShot(s, SH_DYNAMITE, DYN_BLAST, s.cam.px + s.cam.dx * 0.5f,
               s.cam.py + s.cam.dy * 0.5f, s.cam.z - 0.2f, s.cam.dx * 0.42f,
               s.cam.dy * 0.42f, 0.20f, (uint16_t)(5 * TICK_HZ));
      return EV_SWING;

    case SI_METEOR:
      if (s.useCool) return 0;
      s.useCool = (uint16_t)TAP_COOL;
      s.stormTicks = (uint16_t)(METEOR_N * METEOR_EVERY);
      return EV_SWING;

    case SI_BLACK_HOLE: {
      if (s.useCool) return 0;
      s.useCool = (uint16_t)TAP_COOL;
      // Where he is pointing, or twelve ahead when that is sky.
      int x = (int)(s.cam.px + s.cam.dx * 12.0f);
      int y = (int)(s.cam.py + s.cam.dy * 12.0f);
      if (s.aimValid) { x = s.aimX; y = s.aimY; }
      // On the map, inside the border ring: the bites and the swirl height
      // both read this cell, and twelve ahead from near an edge is off it.
      if (x < 2) x = 2;
      if (y < 2) y = 2;
      if (x > world::W - 3) x = world::W - 3;
      if (y > world::H - 3) y = world::H - 3;
      s.holeX = (int16_t)x; s.holeY = (int16_t)y;
      s.holeTicks = (uint16_t)HOLE_TICKS;
      return EV_SWING;
    }

    case SI_WORLD_ENDER: {
      if (s.worldGone) return 0;
      s.points += (uint32_t)world::destroyAll();
      s.worldGone = true;
      for (int i = 0; i < MAX_MOBS; ++i) s.mobs[i].alive = false;
      for (int i = 0; i < MAX_DROPS; ++i) s.drops[i].alive = false;
      for (int i = 0; i < MAX_ARROWS; ++i) s.arrows[i].alive = false;
      for (int i = 0; i < MAX_BLASTS; ++i) s.blasts[i].alive = false;
      for (int i = 0; i < MAX_SHOTS; ++i) s.shots[i].alive = false;
      s.hooked = false;
      s.portalOn = false;
      for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
      for (int i = 0; i < CHAT_LINES; ++i) s.chat[i].ticks = 0;
      s.stormTicks = s.holeTicks = 0;
      s_flowAge = FLOW_PERIOD;
      kick(s, 20);
      return EV_EXPLODE | EV_WORLD_GONE;
    }

    default:
      return 0;
  }
}

// ---- the village ------------------------------------------------------------------
// The villagers, their chat and their quests are in game_life.inl.

// ---- every tick -----------------------------------------------------------------

static float frand(State& s) {               // 0..1
  return (float)(nextRand(s) & 0xFFFF) * (1.0f / 65535.0f);
}

static uint32_t modStep(State& s) {
  uint32_t ev = 0;
  if (s.useCool) --s.useCool;
  ev |= villagerStep(s);

  // -- the portal: re-seated if a blast took the ground from under it, and
  // walked into from its own cell.
  if (s.portalOn) {
    const uint8_t z = world::surfaceUnder(s.portalX, s.portalY, s.portalZ);
    if (z != world::NO_SURFACE) s.portalZ = z;
    const bool inCell = (int)s.cam.px == s.portalX && (int)s.cam.py == s.portalY;
    const int dz = (int)s.feetZ - (int)s.portalZ;
    if (!inCell) s.portalArmed = true;
    else if (s.portalArmed && dz >= -1 && dz <= 1) {
      s.portalArmed = false;
      ev |= EV_PORTAL;
    }
  }

  // -- the hook line, a few beads from the hand to the block
  if (s.hooked) {
    const float t = frand(s);
    spark(s, SP_TRAIL, s.cam.px + ((float)s.hookX + 0.5f - s.cam.px) * t,
          s.cam.py + ((float)s.hookY + 0.5f - s.cam.py) * t,
          (s.cam.z - 0.3f) + ((float)s.hookZ + 0.5f - (s.cam.z - 0.3f)) * t,
          TR_HOOK, 90);
  }

  // -- the meteor storm: one at a time out of the sky around him
  if (s.stormTicks) {
    if (s.stormTicks % METEOR_EVERY == 0) {
      float x = s.cam.px + (frand(s) * 2.0f - 1.0f) * METEOR_SPREAD;
      float y = s.cam.py + (frand(s) * 2.0f - 1.0f) * METEOR_SPREAD;
      // The landing point stays inside the border ring, and far enough in that
      // the start, three cells back along the drift, is on the map too. A start
      // off the map was a hit on its first step: the blast went off at once on
      // the edge column, at sky height.
      const float lo = 2.0f + 3.0f, hiX = (float)(world::W - 3), hiY = (float)(world::H - 3);
      if (x < lo) x = lo;
      if (y < lo) y = lo;
      if (x > hiX) x = hiX;
      if (y > hiY) y = hiY;
      fireShot(s, SH_METEOR, METEOR_BLAST, x - 3.0f, y - 3.0f,
               (float)world::MAX_H + 6.0f, 0.06f, 0.06f, -0.55f,
               (uint16_t)(4 * TICK_HZ));
    }
    --s.stormTicks;
  }

  // -- the black hole: bites of growing size, and a swirl to show where
  if (s.holeTicks) {
    const int done = HOLE_TICKS - s.holeTicks;
    if (done % HOLE_EVERY == 0)
      ev |= modBlast(s, s.holeX, s.holeY, 3 + HOLE_GROW * (done / HOLE_EVERY));
    const float a = (float)done * 0.4f;
    const float gz = (float)world::height(s.holeX, s.holeY) + 1.2f;
    spark(s, SP_TRAIL, (float)s.holeX + 0.5f + cosf(a) * 1.2f,
          (float)s.holeY + 0.5f + sinf(a) * 1.2f, gz, TR_HOLE, 200);
    --s.holeTicks;
  }

  // -- things in flight
  for (int i = 0; i < MAX_SHOTS; ++i) {
    Shot& sh = s.shots[i];
    if (!sh.alive) continue;
    // Small steps, so a fast beam cannot pass through a wall between ticks.
    const float speed = sqrtf(sh.vx * sh.vx + sh.vy * sh.vy + sh.vz * sh.vz);
    int steps = (int)(speed / 0.4f) + 1;
    if (steps > 8) steps = 8;
    bool hit = false;
    for (int k = 0; k < steps && !hit; ++k) {
      sh.x = world::wrapPX(sh.x + sh.vx / (float)steps);
      sh.y = world::wrapPY(sh.y + sh.vy / (float)steps);
      sh.z += sh.vz / (float)steps;
      const int cx = (int)floorf(sh.x), cy = (int)floorf(sh.y);
      const int cz = (int)floorf(sh.z);
      if (cx < 0 || cy < 0 || cx >= world::W || cy >= world::H) { hit = true; break; }
      if (cz < 0 || (cz < world::MAX_H && world::solidAt(cx, cy, cz))) hit = true;
    }
    if (sh.kind != SH_BEAM) sh.vz -= 0.012f;   // the beam flies straight
    if (sh.life) --sh.life;
    const uint8_t look = sh.kind == SH_BEAM ? TR_BEAM : TR_FIRE;
    spark(s, SP_TRAIL, sh.x, sh.y, sh.z, look, sh.kind == SH_BEAM ? 255 : 150);
    if (!hit && sh.life) continue;

    sh.alive = false;
    int bx = (int)floorf(sh.x), by = (int)floorf(sh.y);
    if (bx < 0) bx = 0;
    if (by < 0) by = 0;
    if (bx >= world::W) bx = world::W - 1;
    if (by >= world::H) by = world::H - 1;
    ev |= modBlast(s, bx, by, sh.r);
    if (sh.kind == SH_DYNAMITE) dynamiteChain(s, bx, by, sh.vx, sh.vy);
  }

  // -- blasts waiting their turn
  for (int i = 0; i < MAX_BLASTS; ++i) {
    Blast& b = s.blasts[i];
    if (!b.alive) continue;
    if (b.delay) { --b.delay; continue; }
    b.alive = false;
    ev |= modBlast(s, b.x, b.y, b.r);
  }
  return ev;
}
