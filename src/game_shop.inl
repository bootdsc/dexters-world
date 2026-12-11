// =============================================================================
//  game_shop.inl — the secret shop room, from the player's side
//
//  Included by game.cpp, inside namespace game, after game_mod.inl and
//  game_life.inl. Version 4, WORKLIST 20. The room itself (where it is, what
//  it is cut from) is world_shoproom.inl; this is getting in, buying, and
//  getting out.
//
//  Two ways in. The shop spawner's portal sends him onto the room's pad. Or
//  he digs the two soil blocks under a shop's glyph and walks down the stair.
//  Either way the pad, once he has stepped off it, sends him back where he
//  came in from: the portal's cell, or the last place he stood outside the
//  room's footprint before he went down, turned to face away from it.
//
//  The goods stand on planks along two walls. Aimed at a stand, the use keys
//  (act or build) buy on the press and never mine; prices and the rules for
//  owned items are buy()'s, the same as the old shop screen.
// =============================================================================

static void placePlayer(State& s, float x, float y, uint8_t z, float angle) {
  if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
  s.aimValid = false;
  s.cam.px = x;
  s.cam.py = y;
  s.feetZ = z;
  s.footZ = (float)z;
  s.airborne = false;
  s.jumpVel = 0.0f;
  s.airDX = s.airDY = 0.0f;
  s.eyeZ = (float)z + raycast::EYE;
  s.eyeVel = 0.0f;
  s.cam.z = s.eyeZ;
  s.hooked = false;
  s.angle = angle;
  raycast::setAngle(s.cam, angle);
  s_flowAge = FLOW_PERIOD;
}

// Standing in the room: over its floor and below its ceiling. The cells over
// the room are ordinary ground and do not count.
static bool standingInShop(const State& s) {
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on) return false;
  if (!world::inShopRoom((int)s.cam.px, (int)s.cam.py)) return false;
  return (int)s.feetZ <= (int)r.topZ - 3;
}

// Somewhere to stand on cell (x, y), from fromZ up: the room or the world may
// have been built into or dug out since the spot was taken. fromZ when the
// whole column is solid.
static uint8_t landingZ(int x, int y, int fromZ) {
  for (int f = fromZ; f < world::MAX_H; ++f) {
    const uint8_t z = world::surfaceUnder(x, y, f);
    if (z != world::NO_SURFACE) return z;
  }
  return (uint8_t)fromZ;
}

// Onto the pad, facing the keeper's corner across the room.
static bool enterShop(State& s, float bx, float by, uint8_t bz, float bAngle) {
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on) return false;
  int x, y;
  world::shopCell(world::SHOP_PAD_R, world::SHOP_PAD_C, x, y);
  const float a = atan2f((float)(r.ny + r.ty), (float)(r.nx + r.tx));
  // The pad's own surface: its floor block may have been dug out.
  const uint8_t z = landingZ(x, y, r.floorZ);
  placePlayer(s, (float)x + 0.5f, (float)y + 0.5f, z, a);
  s.backX = bx; s.backY = by; s.backZ = bz; s.backAngle = bAngle;
  s.inShop = true;
  s.padArmed = false;
  return true;
}

// A portal placed far from the shop in a big world: where it stood, in world
// coordinates, so the pad can send him back across the globe. Not kept in a
// save: after a load the pad puts him out on the street over the room.
static struct { bool on; float wx, wy, angle; } s_farBack = { false, 0, 0, 0 };

// The pad: back to where he came in, facing away from it.
static void leaveShopRoom(State& s) {
  if (s_farBack.on) {
    s_farBack.on = false;
    const float a = s_farBack.angle + 3.14159265f;
    if (teleportWorld(s, s_farBack.wx, s_farBack.wy)) {
      s.angle = a;
      raycast::setAngle(s.cam, s.angle);
      s.inShop = false;
      s.padArmed = false;
      s.actHeld = s.buildHeld = true;
      return;
    }
  }
  const uint8_t z = landingZ((int)s.backX, (int)s.backY, s.backZ);
  placePlayer(s, s.backX, s.backY, z, s.backAngle + 3.14159265f);
  s.inShop = false;
  s.padArmed = false;
  // Back on the portal's cell: it waits for him to step off, as before.
  s.portalArmed = false;
  s.actHeld = s.buildHeld = true;   // the key held through it does nothing
}

// The stand under the crosshair, or -1. Only the stand's own block, the plank
// on the floor, and only from inside.
static int aimedStand(const State& s) {
  if (!s.inShop || !s.aimValid) return -1;
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on || s.aimZ != (int)r.floorZ) return -1;
  return world::shopStandAt(s.aimX, s.aimY);
}

static uint32_t shopBuyAt(State& s, int stand) {
  const BuyResult r = buy(s, shopKind(stand));
  s.buyFx = (r == BUY_OK || r == BUY_TAKEN) ? 1 : 2;
  return 0;
}

// Every tick, after modStep. ev is what the tick has raised so far.
static uint32_t shopStep(State& s, uint32_t ev) {
  const world::ShopRoom& r = world::shopRoom();
  if (!r.on) {
    // In a big world the room may be anywhere on the globe: the portal still
    // goes to it. The window is moved onto the shop and he lands on its pad;
    // the pad brings him back to where the portal stood.
    int hx, hy;
    if ((ev & EV_PORTAL) && world::windowed() && world::shopHome(hx, hy)) {
      const float bwx = world::worldPX((float)s.portalX + 0.5f);
      const float bwy = world::worldPY((float)s.portalY + 0.5f);
      const float ang = s.angle;
      if (teleportWorld(s, (float)hx + 0.5f, (float)hy + 0.5f) && world::shopRoom().on) {
        int dx, dy;
        world::shopCell(0, 0, dx, dy);
        if (enterShop(s, (float)dx + 0.5f, (float)dy + 0.5f, world::shopRoom().topZ, ang)) {
          s_farBack = { true, bwx, bwy, ang };
          return 0;
        }
      }
    }
    s.inShop = false;
    return 0;
  }
  // The portal: into the room, and back to the portal's own cell after.
  if (ev & EV_PORTAL) {
    s_farBack.on = false;
    enterShop(s, (float)s.portalX + 0.5f, (float)s.portalY + 0.5f, s.portalZ, s.angle);
    return 0;
  }
  const bool in = standingInShop(s);
  if (in && !s.inShop) {
    // Walked in down the stair: back is the last place outside.
    s.backX = s.lastOutX; s.backY = s.lastOutY; s.backZ = s.lastOutZ;
    s.backAngle = s.lastOutAngle;
    s.padArmed = false;
  }
  s.inShop = in;
  if (!world::inShopRoom((int)s.cam.px, (int)s.cam.py) && !s.airborne) {
    s.lastOutX = s.cam.px; s.lastOutY = s.cam.py; s.lastOutZ = s.feetZ;
    s.lastOutAngle = s.angle;
  }
  if (!in) return 0;

  int px, py;
  world::shopCell(world::SHOP_PAD_R, world::SHOP_PAD_C, px, py);
  const bool onPad = (int)s.cam.px == px && (int)s.cam.py == py &&
                     (int)s.feetZ <= (int)r.floorZ;
  if (!onPad) {
    s.padArmed = true;
  } else if (s.padArmed) {
    leaveShopRoom(s);
    return EV_PORTAL;
  }
  return 0;
}
