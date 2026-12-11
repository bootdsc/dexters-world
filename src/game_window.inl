// =============================================================================
//  game_window.inl -- the game's side of a big world's window. Included from
//  game.cpp after game_life.inl. On Small none of this does anything.
//
//  The window moves under the player by 8-cell strips (world::windowFollow).
//  Local coordinates do not change when it moves, so the player, the mobs and
//  everything else keep theirs; only what stands near the far seam of the
//  window, where the cells were just replaced by others 96 cells away, is
//  dropped. Mobs are night monsters that respawn round the player anyway.
// =============================================================================

// How close to the window's seam a thing may be and still be kept: the strip
// that moves is 8 cells, plus room for what was standing beside it.
constexpr int WINDOW_KEEP = 8;

static void dropNearSeam(State& s) {
  for (int i = 0; i < MAX_MOBS; ++i)
    if (s.mobs[i].alive && world::nearWindowEdge(s.mobs[i].x, s.mobs[i].y, WINDOW_KEEP))
      s.mobs[i].alive = false;
  for (int i = 0; i < MAX_DROPS; ++i)
    if (s.drops[i].alive && world::nearWindowEdge(s.drops[i].x, s.drops[i].y, WINDOW_KEEP))
      s.drops[i].alive = false;
  for (int i = 0; i < MAX_ARROWS; ++i)
    if (s.arrows[i].alive && world::nearWindowEdge(s.arrows[i].x, s.arrows[i].y, WINDOW_KEEP))
      s.arrows[i].alive = false;
  for (int i = 0; i < MAX_SHOTS; ++i)
    if (s.shots[i].alive && world::nearWindowEdge(s.shots[i].x, s.shots[i].y, WINDOW_KEEP))
      s.shots[i].alive = false;
  for (int i = 0; i < MAX_BLASTS; ++i)
    if (s.blasts[i].alive
        && world::nearWindowEdge((float)s.blasts[i].x, (float)s.blasts[i].y, WINDOW_KEEP))
      s.blasts[i].alive = false;
  for (int i = 0; i < VILLAGERS; ++i)
    if (s.villagers[i].alive
        && world::nearWindowEdge(s.villagers[i].x, s.villagers[i].y, WINDOW_KEEP))
      s.villagers[i].alive = false;
  // The shop portal is a cell; once its cell leaves the window it is gone, and
  // the shop spawner places a new one.
  if (s.portalOn
      && world::nearWindowEdge((float)s.portalX + 0.5f, (float)s.portalY + 0.5f, WINDOW_KEEP))
    s.portalOn = false;
}

static void dropEverything(State& s) {
  for (int i = 0; i < MAX_MOBS; ++i)   s.mobs[i].alive = false;
  for (int i = 0; i < MAX_DROPS; ++i)  s.drops[i].alive = false;
  for (int i = 0; i < MAX_ARROWS; ++i) s.arrows[i].alive = false;
  for (int i = 0; i < MAX_SHOTS; ++i)  s.shots[i].alive = false;
  for (int i = 0; i < MAX_BLASTS; ++i) s.blasts[i].alive = false;
  for (int i = 0; i < VILLAGERS; ++i)  s.villagers[i].alive = false;
  s.portalOn = false;
}

// The town in a big world is there only while the window holds it: the yard's
// local cell is asked for again whenever the window has moved. Gone, its
// villagers go; back (or after a teleport emptied the place), they return.
static void townStep(State& s) {
  int vx, vy;
  if (world::villageAt(vx, vy)) {
    s.vilX = (int16_t)vx; s.vilY = (int16_t)vy;
    bool any = false;
    for (int i = 0; i < VILLAGERS; ++i) any = any || s.villagers[i].alive;
    if (!any && !s.worldGone) placeVillagers(s);
  } else {
    for (int i = 0; i < VILLAGERS; ++i) s.villagers[i].alive = false;
    s.vilX = s.vilY = -1;
  }
}

// Once a tick, after the player has moved.
static void windowStep(State& s) {
  if (!world::windowed()) return;
  if (world::windowFollow(s.cam.px, s.cam.py)) {
    if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
    s.aimValid = false;
    dropNearSeam(s);
    townStep(s);
    s_flowAge = FLOW_PERIOD;      // the map changed; repath next tick
  }
  if (!s.editsWarned && world::editsDropped() > 0) {
    s.editsWarned = true;
    sayLine(s, WHO_GAME, CL_EDITS_FULL);
  }
  // Crossing into a climate kingdom says which.
  const uint8_t k = world::kingdomAt((int)s.cam.px, (int)s.cam.py);
  if (k != s.kingdom) {
    if (k != world::KD_NONE) sayLine(s, WHO_GAME, (uint8_t)(CL_K_LAVA + k - world::KD_LAVA));
    s.kingdom = k;
  }
}

bool teleportWorld(State& s, float wx, float wy) {
  if (notFinite(wx) || notFinite(wy)) return false;
  if (!world::windowed()) return teleport(s, wx, wy);
  const float S = (float)world::worldCells();
  wx = fmodf(wx, S); if (wx < 0.0f) wx += S;
  wy = fmodf(wy, S); if (wy < 0.0f) wy += S;
  if (s.aimValid) world::resetDamage(s.aimX, s.aimY, s.aimZ);
  s.aimValid = false;
  float lx, ly;
  world::recenter(wx, wy, lx, ly);
  dropEverything(s);
  townStep(s);
  return teleport(s, lx, ly);
}
