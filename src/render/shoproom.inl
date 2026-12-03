// =============================================================================
//  render/shoproom.inl — the secret shop room's goods and pad
//
//  Included at the end of render/sprites.cpp, inside namespace render, so it
//  shares the blit's tables and helpers. Version 4, WORKLIST 20. The room is
//  world_shoproom.inl; the keeper rides drawMobs' list (KIND_KEEPER).
//
//  Each stand carries its item's own 16x16 art (the HUD's and the old shop
//  screen's picture) on a billboard over the plank, turning slowly up and
//  down. The pad in the middle is the portal's art, one cell high, so the way
//  out looks like the way in. The room is lit by its walls: everything here
//  is drawn at full torch light and only fogs with distance.
// =============================================================================

// Room sprites are drawn only from inside the footprint: from outside the room
// is under the ground and the walker hides it anyway.
static bool shopRoomInView(const raycast::Camera& cam) {
  return world::shopRoom().on && world::inShopRoom((int)cam.px, (int)cam.py);
}

// Where a room sprite stands on screen. False when it is behind or too far.
struct RoomSprite { int cx, cy, bucket, band; float invD; };
static bool roomProject(const raycast::Camera& cam, float invDet, float wx, float wy,
                        float wz, RoomSprite& o) {
  const float spx = world::deltaX(cam.px, wx), spy = world::deltaY(cam.py, wy);
  const float tx = invDet * (cam.dy * spx - cam.dx * spy);
  const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
  if (ty < 0.20f || ty > raycast::g_maxDist) return false;
  o.invD = (float)raycast::PROJ / ty;
  o.cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
  o.cy = (int)((float)cam.horizon + (cam.z - wz) * o.invD);
  o.bucket = raycast::zbucketOf(ty);
  o.band = distQ8Of(ty);
  if (o.band < 0) o.band = 0;
  return true;
}

// An n x m art map onto a w x h billboard centred on (cx, cy), clipped by the
// occlusion sample. texel(r, c) gives a palette index, 0 clear.
template <class Texel>
static void roomBlit(int cx, int cy, int w, int h, int bucket, int n, int m,
                     const uint16_t* pal, Texel texel) {
  uint16_t* base = raw();
  const int x0 = cx - w / 2, y0 = cy - h / 2;
  const int stepX = (m << 16) / w, stepY = (n << 16) / h;
  for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + w > W ? W : x0 + w); x += XSTEP) {
    const int lim = (int)s_limit[x >> XSHIFT][bucket];
    const int cut = y0 + h > lim ? lim : y0 + h;
    const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
    const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
    const int c = ((x - x0) * stepX) >> 16;
    if ((unsigned)c >= (unsigned)m) continue;
    for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
      if (y >= H) break;
      if (hi < lo && y >= hi && y < lo) continue;
      const int r = ((y - y0) * stepY) >> 16;
      if ((unsigned)r >= (unsigned)n) continue;
      const uint8_t k = texel(r, c);
      if (k) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[k];
    }
  }
}

// The room's probes for probeSprites: the nine goods and the pad.
static void probeShopRoom(const raycast::Camera& cam, void (*add)(void*, float, float),
                          void* ctx) {
  if (!shopRoomInView(cam)) return;
  int x, y;
  for (int i = 0; i < world::SHOP_STANDS; ++i)
    if (world::shopCell(world::kShopStand[i][0], world::kShopStand[i][1], x, y))
      add(ctx, (float)x + 0.5f, (float)y + 0.5f);
  if (world::shopCell(world::SHOP_PAD_R, world::SHOP_PAD_C, x, y))
    add(ctx, (float)x + 0.5f, (float)y + 0.5f);
}

void drawShopRoom(const game::State& s, const raycast::Camera& cam) {
  if (!shopRoomInView(cam)) return;
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  const world::ShopRoom& room = world::shopRoom();
  static uint8_t s_turn = 0;
  if (field() == 0) ++s_turn;

  // Back to front: the pad and the nine stands, sorted by depth.
  struct Item { float depth; int8_t stand; int x, y; };
  Item list[world::SHOP_STANDS + 1];
  int n = 0;
  auto push = [&](int row, int col, int8_t stand) {
    int x, y;
    if (!world::shopCell(row, col, x, y)) return;
    const float spx = world::deltaX(cam.px, (float)x + 0.5f);
    const float spy = world::deltaY(cam.py, (float)y + 0.5f);
    list[n++] = { invDet * (-cam.planeY * spx + cam.planeX * spy), stand, x, y };
  };
  push(world::SHOP_PAD_R, world::SHOP_PAD_C, -1);
  for (int i = 0; i < world::SHOP_STANDS; ++i)
    push(world::kShopStand[i][0], world::kShopStand[i][1], (int8_t)i);
  for (int i = 1; i < n; ++i) {
    const Item key = list[i];
    int j = i - 1;
    while (j >= 0 && list[j].depth < key.depth) { list[j + 1] = list[j]; --j; }
    list[j + 1] = key;
  }

  for (int i = 0; i < n; ++i) {
    const Item& it = list[i];
    const float fx = (float)it.x + 0.5f, fy = (float)it.y + 0.5f;
    if (it.stand < 0) {
      // The pad: the portal's picture standing on the floor, its middle
      // turning, a cell high and most of one wide.
      RoomSprite p;
      if (!roomProject(cam, invDet, fx, fy, (float)room.floorZ + 0.5f, p)) continue;
      int w = (int)(0.8f * p.invD);
      if (w < 2) w = 2;
      if (w > 160 * S) w = 160 * S;
      const uint8_t (*sp)[3] = special_art::kPal[game::SI_SHOP];
      uint16_t pal[special_art::PAL_N];
      for (int k = 1; k < special_art::PAL_N; ++k)
        pal[k] = shadeMob(sp[k][0], sp[k][1], sp[k][2], p.band, world::LIGHT_MAX);
      const int phase = (s_turn >> 3) & 3;
      roomBlit(p.cx, p.cy, w, w, p.bucket, special_art::N, special_art::N, pal,
               [phase](int r, int c) {
                 uint8_t k = special_art::texel(game::SI_SHOP, r, c);
                 if (k >= 2 && k <= 5) k = (uint8_t)(2 + (k - 2 + phase) % 4);
                 return k;
               });
      continue;
    }
    // A stand's goods, over the plank, bobbing out of step with its
    // neighbours.
    const uint8_t kind = game::shopKind(it.stand);
    const float bob = 0.05f * sinf((float)s_turn * 0.08f + (float)it.stand * 1.7f);
    RoomSprite p;
    if (!roomProject(cam, invDet, fx, fy, (float)room.floorZ + 1.38f + bob, p)) continue;
    int sz = (int)(0.62f * p.invD);
    if (sz < 2) sz = 2;
    if (sz > 120 * S) sz = 120 * S;
    const uint8_t (*sp)[3] = special_art::kPal[kind];
    uint16_t pal[special_art::PAL_N];
    for (int k = 1; k < special_art::PAL_N; ++k)
      pal[k] = shadeMob(sp[k][0], sp[k][1], sp[k][2], p.band, world::LIGHT_MAX);
    if (special_art::usesPick(kind))
      roomBlit(p.cx, p.cy, sz, sz, p.bucket, sprites::PICK_H, sprites::PICK_W, pal,
               [](int r, int c) { return sprites::kPick[0][r][c]; });
    else
      roomBlit(p.cx, p.cy, sz, sz, p.bucket, special_art::N, special_art::N, pal,
               [kind](int r, int c) { return special_art::texel(kind, r, c); });
  }
  (void)s;
}
