// Felling (WORKLIST 22, 2026-12-03). Included by game.cpp after game_life.inl.
//
// Chop a trunk and the tree above it comes down: every log above the cut, the
// leaf cap, and the crown in the ring of eight around it. The pieces land on
// the ground along the line away from the player, as piles to walk over and
// collect: wood, leaves, and now and then an apple.
//
// What counts as a tree is what placeTree builds: a run of wood standing on
// something solid and topped by a single leaf block with air over it. A snag,
// a house corner post or a stack the player built has no leaf cap and is
// mined one block at a time as before.

// Piles a felled tree may use. The drop array holds sixteen and recycles the
// oldest, so a felling that spent all of them would throw away whatever the
// player had dropped a moment ago.
static constexpr int FELL_WOOD_PILES = 3;

static uint32_t fellTree(State& s, int x, int y, int z) {
  // The trunk left standing above the cut, and the cap on top of it.
  int top = z + 1;
  while (top < world::MAX_H && world::solidAt(x, y, top) &&
         world::blockAt(x, y, top) == world::B_WOOD)
    ++top;
  if (top >= world::MAX_H || !world::solidAt(x, y, top) ||
      world::blockAt(x, y, top) != world::B_LEAVES)
    return 0;                                      // no cap: not a tree
  if (top + 1 < world::MAX_H && world::solidAt(x, y, top + 1)) return 0;
  if (z > 0 && !world::solidAt(x, y, z - 1)) return 0;   // it was not standing

  uint32_t ev = 0;
  int wood = 0, leaves = 0, apples = 0, blocks = 0;
  uint8_t m = 0, n = 0;

  for (int zz = z + 1; zz < top; ++zz)
    if (world::mine(x, y, zz, 0xFFFF, m, n) == world::MINE_BROKE) {
      wood += n;
      ++blocks;
      ev |= noteMined(s, world::B_WOOD);
    }
  // The crown: the cap and every leaf block in the ring that hangs between the
  // cut and one over the cap. A leaf that belongs to a neighbor's crown in the
  // same ring comes down too; trees that close share their leaves anyway.
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx)
      for (int zz = z + 1; zz <= top + 1 && zz < world::MAX_H; ++zz) {
        const int cx = world::wrapX(x + dx), cy = world::wrapY(y + dy);
        if (!world::solidAt(cx, cy, zz) || world::blockAt(cx, cy, zz) != world::B_LEAVES)
          continue;
        if (world::mine(cx, cy, zz, 0xFFFF, m, n) != world::MINE_BROKE) continue;
        leaves += n;
        ++blocks;
        if (lootRoll(s) < appleChance()) ++apples;
      }
  world::resetDamage(x, y, z);

  // Away from the player, the way a cut tree falls.
  float fx = (float)x + 0.5f - s.cam.px, fy = (float)y + 0.5f - s.cam.py;
  const float len = sqrtf(fx * fx + fy * fy);
  if (len > 0.01f) { fx /= len; fy /= len; } else { fx = s.cam.dx; fy = s.cam.dy; }
  const float bx = (float)x + 0.5f, by = (float)y + 0.5f, bz = (float)z + 1.0f;

  int piles = (top - z) / 2;                       // one pile for two logs
  if (piles < 1) piles = 1;
  if (piles > FELL_WOOD_PILES) piles = FELL_WOOD_PILES;
  for (int p = 0, left = wood; p < piles && left > 0; ++p) {
    const int c = (p == piles - 1) ? left : wood / piles;
    const float d = 1.0f + (float)p;
    spillAt(s, world::B_WOOD, c, world::wrapPX(bx + fx * d), world::wrapPY(by + fy * d), bz);
    left -= c;
  }
  const float d = 1.0f + (float)piles;
  if (leaves > 0)
    spillAt(s, world::B_LEAVES, leaves, world::wrapPX(bx + fx * d), world::wrapPY(by + fy * d), bz);
  if (apples > 0)
    spawnDrop(s, ITEM_APPLE, (uint16_t)apples, 0, world::wrapPX(bx + fx * d + fy * 0.4f),
              world::wrapPY(by + fy * d - fx * 0.4f), bz, 0.0f, 0.0f, 0.0f, 0);

  spark(s, SP_BREAK, bx, by, bz + 1.0f, world::B_LEAVES, 255);
  s.points += blocks;                              // a point a block, as mining
  s_flowAge = FLOW_PERIOD;
  return ev;
}
