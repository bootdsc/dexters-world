// =============================================================================
//  render/sprites_juice.inl — the v4 toys in the world: waystones, the pet
//  rock, bubbles and balls in flight
//
//  Included at the end of sprites.cpp (it uses that file's helpers). Each is a
//  16x16 item picture on a billboard, clipped per column exactly like drops.
//  Bouncy blocks have no billboard: they glint (game_juice.inl).
// =============================================================================

namespace {

// One square billboard: centre (wx, wy), its middle at height zMid, sizeCells
// wide. tex(r, c) gives a palette index, 0 clear.
template <typename Tex>
void juiceBill(uint16_t* base, const raycast::Camera& cam, float invDet,
               float wx, float wy, float zMid, float sizeCells,
               const uint16_t* pal, Tex tex) {
  const float spx = world::deltaX(cam.px, wx), spy = world::deltaY(cam.py, wy);
  const float tx = invDet * (cam.dy * spx - cam.dx * spy);
  const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
  if (ty < 0.20f || ty > raycast::g_maxDist) return;
  const float invD = (float)raycast::PROJ / ty;
  const int cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
  const int cy = (int)((float)cam.horizon + (cam.z - zMid) * invD);
  const int bucket = raycast::zbucketOf(ty);
  int sz = (int)(sizeCells * invD);
  if (sz < 2) sz = 2;
  if (sz > 120 * S) sz = 120 * S;
  const int N = special_art::N;
  const int step = (N << 16) / sz;
  const int x0 = cx - sz / 2, y0 = cy - sz / 2;
  for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + sz > W ? W : x0 + sz); x += XSTEP) {
    const int lim = (int)s_limit[x >> XSHIFT][bucket];
    const int cut = y0 + sz > lim ? lim : y0 + sz;
    const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
    const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
    const int c = ((x - x0) * step) >> 16;
    if ((unsigned)c >= (unsigned)N) continue;
    for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
      if (y >= H) break;
      if (hi < lo && y >= hi && y < lo) continue;
      const int r = ((y - y0) * step) >> 16;
      if ((unsigned)r >= (unsigned)N) continue;
      const uint8_t k = tex(r, c);
      if (k) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[k];
    }
  }
}

void shadePal(const uint8_t (*sp)[3], float wx, float wy, float ty, uint16_t* out) {
  int band = distQ8Of(ty);
  if (band < 0) band = 0;
  const int lit = (int)world::light((int)wx, (int)wy);
  for (int k = 1; k < special_art::PAL_N; ++k)
    out[k] = shadeMob(sp[k][0], sp[k][1], sp[k][2], band, lit);
}

float depthOf(const raycast::Camera& cam, float invDet, float wx, float wy) {
  const float spx = world::deltaX(cam.px, wx), spy = world::deltaY(cam.py, wy);
  return invDet * (-cam.planeY * spx + cam.planeX * spy);
}

}  // namespace

void drawJuice(const game::State& s, const raycast::Camera& cam) {
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  uint16_t* base = raw();
  uint16_t pal[special_art::PAL_N];

  // Waystones: a stone a cell high. A lit one is drawn full bright, paler and
  // with its rune lit, and it glints; an unlit one is shaded like the land.
  for (int i = 0; i < game::WAY_N; ++i) {
    const game::Waystone& w = s.ways[i];
    if (!w.on) continue;
    const float wx = (float)w.x + 0.5f, wy = (float)w.y + 0.5f;
    if (w.lit) {
      for (int k = 1; k < special_art::PAL_N; ++k)
        pal[k] = pack(special_art::kWayLitPal[k][0], special_art::kWayLitPal[k][1],
                      special_art::kWayLitPal[k][2]);
    } else {
      shadePal(special_art::kPal[game::SI_WAYSTONE], wx, wy,
               depthOf(cam, invDet, wx, wy), pal);
    }
    juiceBill(base, cam, invDet, wx, wy, (float)w.z + 0.5f, 1.0f, pal,
              [](int r, int c) { return special_art::texel(game::SI_WAYSTONE, r, c); });
  }

  // The pet rock: knee high, a little bob as it rolls along.
  if (s.petOut) {
    shadePal(special_art::kPal[game::SI_PET_ROCK], s.petX, s.petY,
             depthOf(cam, invDet, s.petX, s.petY), pal);
    const float bob = 0.05f * fabsf(sinf(s.petWalk * 6.0f));
    juiceBill(base, cam, invDet, s.petX, s.petY, s.petZ + 0.25f + bob, 0.55f, pal,
              [](int r, int c) { return special_art::texel(game::SI_PET_ROCK, r, c); });
  }

  // Bubbles and balls in flight.
  for (int i = 0; i < game::TOY_N; ++i) {
    const game::Toy& t = s.toys[i];
    if (!t.life) continue;
    const uint8_t kind = t.kind == game::TOY_BALL ? 1 : 0;
    if (kind) {
      shadePal(special_art::kToyPal[kind], t.x, t.y, depthOf(cam, invDet, t.x, t.y), pal);
    } else {
      // A bubble is a lit film: not darkened by the hour.
      for (int k = 1; k < special_art::PAL_N; ++k)
        pal[k] = pack(special_art::kToyPal[0][k][0], special_art::kToyPal[0][k][1],
                      special_art::kToyPal[0][k][2]);
    }
    juiceBill(base, cam, invDet, t.x, t.y, t.z, kind ? 0.45f : 0.6f, pal,
              [kind](int r, int c) { return special_art::toyTexel(kind, r, c); });
  }

  // The mounts, where they were left: the saddled chicken and the boat.
  const game::Ride& rd = game::ride();
  if (rd.chOut) {
    shadePal(ride_art::kPal, rd.chX, rd.chY, depthOf(cam, invDet, rd.chX, rd.chY), pal);
    juiceBill(base, cam, invDet, rd.chX, rd.chY, rd.chZ + 0.65f, 1.3f, pal,
              [](int r, int c) { return ride_art::texel(ride_art::kChicken, r, c); });
  }
  if (rd.boatOut) {
    shadePal(ride_art::kPal, rd.boatX, rd.boatY, depthOf(cam, invDet, rd.boatX, rd.boatY), pal);
    juiceBill(base, cam, invDet, rd.boatX, rd.boatY, rd.boatZ + 0.8f, 1.8f, pal,
              [](int r, int c) { return ride_art::texel(ride_art::kBoat, r, c); });
  }
}
