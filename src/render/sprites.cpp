// =============================================================================
//  render/sprites.cpp — mobs and dropped items
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"

#include "../content/special_art.h"
#include "../content/ride_art.h"

#include "../facing.h"
#include "../hud.h"  // topClear: the bubbles keep below the points and chat
#include "../ui.h"

namespace render {

// kBlockItem is indexed by world::Block; make-sprites.py checks its order
// against the enum, this checks the count.
static_assert(sprites::BLOCKITEM_N == (int)world::B_ITEMS,
              "sprites::kBlockItem has one entry per block that can be held");

// ---- mobs -------------------------------------------------------------------

// Mobs are drawn from authored pixel art — see tools/make-sprites.py and the
// generated src/sprites.h — rather than from stacks of coloured rectangles.
//
// The rectangles were the wrong tool twice over. They scaled continuously, so
// every edge crawled as a mob walked toward you and small ones dissolved into
// mush; and a body assembled from nine axis-aligned boxes has no shading, no
// outline that follows its silhouette, and no way to animate without adding
// more boxes. An indexed bitmap has all three for less work per pixel: the
// palette is shaded once per mob and the inner loop is an index and a store.
//
// Nearest-neighbour, with the source column worked out once per destination
// column and the source row stepped in fixed point down it. No filtering: the
// chunky pixels are the point.

constexpr float OUTLINE_H = 10.0f;   // below this, a blob reads better than art

// Where a committed blow stops being a wind-up and becomes the strike. The
// zombie's windup is 16 ticks, so this is the last six of them — a tenth of a
// second of arms-out, which is as long as a strike should ever hang.
constexpr uint16_t ATTACK_STRIKE = 6;

// Palette shaded for one mob at one instant: distance, torch light, and any
// flash it happens to be showing. Small enough to live on the stack, rebuilt
// per drawn mob rather than per band — a table indexed by band would be 768
// bytes rebuilt every frame to save a hundred and ninety lerps.
struct MobPal { uint16_t c[24]; };
static_assert(sprites::SALARYMAN_COLOURS <= 24 && sprites::VILLAGER_COLOURS <= 24,
              "a figure has more colours than MobPal holds");

static void buildMobPal(MobPal& out, const sprites::MobArt& art,
                        int band, int lit, float flash) {
  for (int i = 1; i < art.colours; ++i) {
    uint8_t r = art.pal[i][0], g = art.pal[i][1], b = art.pal[i][2];
    // A struck mob washes toward white for a few ticks, and a creeper does the
    // same in time with its fuse. Folding it into the palette costs nothing:
    // the blit does not know it happened.
    if (flash > 0.0f) {
      r = mix(r, 255, flash); g = mix(g, 255, flash); b = mix(b, 255, flash);
    }
    out.c[i] = shadeMob(r, g, b, band, lit);
  }
}

// The villagers ride the mob list under a kind no mob has.
constexpr uint8_t KIND_VILLAGER = 0xFF;
constexpr int VILLAGER_BODY = 11;    // the tunic, or the company man's suit, for the far silhouette
// The shop keeper (version 4) rides it too, standing in his corner of the room.
constexpr uint8_t KIND_KEEPER = 0xFE;
constexpr int KEEPER_BODY = 12;      // kKeeperPal's waistcoat

// Where the keeper stands, while the camera is in the shop room.
static bool shopKeeperAt(const raycast::Camera& cam, float& x, float& y) {
  if (!world::shopRoom().on || !world::inShopRoom((int)cam.px, (int)cam.py)) return false;
  int cx, cy;
  if (!world::shopCell(world::SHOP_KEEPER_R, world::SHOP_KEEPER_C, cx, cy)) return false;
  x = (float)cx + 0.5f;
  y = (float)cy + 0.5f;
  return true;
}

// A speech bubble over a villager who is talking: a white box with three dots
// and a tail down to the head. Its shape, not a color, says who is speaking.
// The tail sits at column tx of the box: the middle over a hat, the edge
// nearest the head when the bubble had to go beside it.
// Clipped the way the body is, so a wall in front hides it too.
constexpr int TAIL = 3 * S;   // rows of tail under a speech bubble
static void drawBubble(uint16_t* base, int cx, int bottom, int bw, int bh, int tx, int bucket) {
  const int x0 = cx - bw / 2, y0 = bottom - TAIL - bh;
  const uint16_t ink = pack(20, 20, 26), paper = pack(240, 240, 234);
  const int ds = bw >= 20 * S ? 2 * S : S;       // dot size
  const int mid = bw / 2, gap = bw / 4, dotY = bh / 2 - ds / 2;
  // Stored columns, the first and last standing for the bubble's two edges,
  // so its one-pixel ink border survives storing every other column.
  const int cFirst = colOf(x0), cLast = colOf(x0 + bw - 1);
  for (int c = cFirst < 0 ? 0 : cFirst; c <= cLast && c < FB_W; ++c) {
    const int lim = (int)s_limit[c][bucket];
    const int hi = (int)s_slabHi[c][bucket];
    const int lo = (int)s_slabLo[c][bucket];
    int ox = (c << XSHIFT) - x0;
    if (c == cFirst || ox < 0) ox = 0;
    if (c == cLast || ox > bw - 1) ox = bw - 1;
    for (int y = fieldStart(y0 < 0 ? 0 : y0); y < bottom && y < H; y += RSTEP) {
      if (y >= lim) break;
      if (hi < lo && y >= hi && y < lo) continue;
      const int oy = y - y0;
      uint16_t col;
      if (oy < bh) {
        const bool xe = ox == 0 || ox == bw - 1, ye = oy == 0 || oy == bh - 1;
        if (xe && ye) continue;                    // rounded corners
        col = (xe || ye) ? ink : paper;
        const int tdx = ox - tx;                   // the tail opens the bottom edge
        if (oy == bh - 1 && tdx >= -(TAIL - 2) && tdx <= TAIL - 2) col = paper;
        if (!(xe || ye) && oy >= dotY && oy < dotY + ds) {
          for (int k = -1; k <= 1; ++k) {
            const int dx = ox - (mid + k * gap - ds / 2);
            if (dx >= 0 && dx < ds) col = ink;
          }
        }
      } else {
        // The tail, a point three rows long: outlined so it reads on a dark
        // sky as well as a light one, paper inside so it is part of the box.
        // Row by row: five wide, three, one; ink edges, paper inside.
        const int dx = ox - tx, half = TAIL - 2 - (oy - bh);
        const int adx = dx < 0 ? -dx : dx;
        if (adx > half + 1) continue;
        col = adx == half + 1 ? ink : paper;
      }
      base[(y >> YSHIFT) * FB_W + c] = col;
    }
  }
}

static void probeShopRoom(const raycast::Camera& cam, void (*add)(void*, float, float),
                          void* ctx);   // shoproom.inl

// The depth of every sprite this frame will draw, culled as drawMobs,
// drawDrops and drawPortal cull, and off-screen ones left out (a billboard is
// under a cell wide; the margin is 1.5 cells either side), handed to the
// walker so each one's occlusion sample is taken just in front of it.
void probeSprites(const game::State& s, const raycast::Camera& cam) {
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) { raycast::setZbucketProbes(nullptr, 0); return; }
  const float invDet = 1.0f / det;
  float depth[game::VILLAGERS + game::MAX_MOBS + game::MAX_DROPS + 1
              + game::WAY_N + game::TOY_N + 1
              + 1 + world::SHOP_STANDS + 1 + 2];   // keeper, goods, pad, the mounts
  int n = 0;
  auto add = [&](float x, float y, float nearest) {
    const float spx = world::deltaX(cam.px, x), spy = world::deltaY(cam.py, y);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    if (ty < nearest || ty > raycast::g_maxDist) return;
    if (fabsf(tx) > ty + 1.5f) return;
    depth[n++] = ty;
  };
  for (int i = 0; i < game::VILLAGERS; ++i)
    if (s.villagers[i].alive) add(s.villagers[i].x, s.villagers[i].y, 0.15f);
  for (int i = 0; i < game::MAX_MOBS; ++i)
    if (s.mobs[i].alive) add(s.mobs[i].x, s.mobs[i].y, 0.15f);
  for (int i = 0; i < game::MAX_DROPS; ++i)
    if (s.drops[i].alive) add(s.drops[i].x, s.drops[i].y, 0.20f);
  if (s.portalOn) add((float)s.portalX + 0.5f, (float)s.portalY + 0.5f, 0.20f);
  // The v4 toys (sprites_juice.inl).
  for (int i = 0; i < game::WAY_N; ++i)
    if (s.ways[i].on) add((float)s.ways[i].x + 0.5f, (float)s.ways[i].y + 0.5f, 0.20f);
  for (int i = 0; i < game::TOY_N; ++i)
    if (s.toys[i].life) add(s.toys[i].x, s.toys[i].y, 0.20f);
  if (s.petOut) add(s.petX, s.petY, 0.20f);
  if (game::ride().chOut) add(game::ride().chX, game::ride().chY, 0.20f);
  if (game::ride().boatOut) add(game::ride().boatX, game::ride().boatY, 0.20f);
  float kx, ky;
  if (shopKeeperAt(cam, kx, ky)) add(kx, ky, 0.15f);
  probeShopRoom(cam, [](void* f, float x, float y) {
    (*static_cast<decltype(add)*>(f))(x, y, 0.20f);
  }, &add);
  raycast::setZbucketProbes(depth, n);
}

void drawMobs(const game::State& s, const raycast::Camera& cam) {
#ifdef DEV_SERIAL
  const uint32_t t0 = micros();
  struct Timer { uint32_t t; ~Timer() { g_usMobs = micros() - t; } } timer{t0};
#endif
  static_assert((int)game::MOB_COUNT == 3, "kMobArt is indexed by MobKind");

  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;

  struct Draw {
    float depth, sx, standZ, flash, walk;
    uint8_t kind, lit, hurt;
    // Ticks left in whatever this mob's tell is: a committed blow for the two
    // that swing, the burning fuse for the one that does not. Named for the
    // tell rather than for the windup because a creeper's windup is always
    // zero -- it has no committed blow -- and keying the attack pose on windup
    // alone meant the creeper's swell frame was art that could never be drawn.
    uint16_t tell;
    uint8_t view;      // 0 front, 1 side, 2 back -- see the facing test below
    uint8_t mirror;    // the side view, flipped for the far side
    uint8_t talk;      // a villager with its bubble up
    uint8_t look;      // a villager's game::VillagerLook: farmer, company man, CEO
  };
  Draw list[game::MAX_MOBS + game::VILLAGERS + 1];
  int n = 0;

  // The shop keeper, facing the room. His two frames swap every couple of
  // seconds: a nod, not a walk.
  float kx, ky;
  if (shopKeeperAt(cam, kx, ky)) {
    static uint16_t s_idle = 0;
    if (field() == 0) ++s_idle;
    const float spx = world::deltaX(cam.px, kx), spy = world::deltaY(cam.py, ky);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    if (ty >= 0.15f && ty <= raycast::g_maxDist) {
      Draw& d = list[n++];
      d.depth  = ty;
      d.sx     = (float)W * 0.5f * (1.0f + tx / ty);
      d.standZ = (float)world::shopRoom().floorZ;
      d.kind   = KIND_KEEPER;
      d.lit    = world::LIGHT_MAX;     // the room is lit by its walls
      d.walk   = ((s_idle / 48u) % 5u == 4u) ? 0.5f : 0.0f;
      d.tell   = 0;
      d.hurt   = 0;
      d.flash  = 0.0f;
      d.talk   = 0;
      d.view   = 0;
      d.mirror = 0;
    }
  }

  // The villagers first, into the same list, so the depth sort puts a zombie
  // walking behind one where it belongs.
  for (int i = 0; i < game::VILLAGERS; ++i) {
    const game::Villager& v = s.villagers[i];
    if (!v.alive) continue;
    const float spx = world::deltaX(cam.px, v.x), spy = world::deltaY(cam.py, v.y);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    if (ty < 0.15f || ty > raycast::g_maxDist) continue;
    Draw& d = list[n++];
    d.depth  = ty;
    d.sx     = (float)W * 0.5f * (1.0f + tx / ty);
    d.standZ = (float)v.z;
    d.kind   = KIND_VILLAGER;
    d.lit    = world::light((int)v.x, (int)v.y);
    d.walk   = v.walk;
    d.tell   = 0;
    d.hurt   = 0;
    d.flash  = 0.0f;
    d.talk   = v.talk ? 1 : 0;
    d.look   = v.look;
    bool flip = false;
    d.view   = (uint8_t)facing::pickView(v.hx, v.hy, spx, spy, flip);
    d.mirror = (uint8_t)flip;
  }

  for (int i = 0; i < game::MAX_MOBS; ++i) {
    const game::Mob& m = s.mobs[i];
    if (!m.alive) continue;
    const float spx = world::deltaX(cam.px, m.x), spy = world::deltaY(cam.py, m.y);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    if (ty < 0.15f) continue;                       // behind, or on the lens
    // Past the fog there is nothing to see: a mob out there is already banded
    // to the fog colour and drawing it is a sprite's worth of work to paint the
    // background over itself. The cull only became worth writing when the fog
    // came in — at seventeen cells almost nothing was ever beyond it.
    if (ty > raycast::g_maxDist) continue;
    Draw& d = list[n++];
    d.talk   = 0;
    d.depth  = ty;
    d.sx     = (float)W * 0.5f * (1.0f + tx / ty);
    d.standZ = (float)m.z;      // whatever it is standing on, terrain or not
    d.kind   = m.kind;
    d.lit    = world::light((int)m.x, (int)m.y);
    d.walk   = m.walk;
    // A mob committing to a blow stands still, so its stride freezes and the
    // walk cycle says nothing about what it is doing. The windup is the only
    // thing that knows, and until now the renderer never saw it: a zombie
    // winding up to hit you looked exactly like a zombie standing there.
    d.tell = m.windup;
    // A lit fuse is the creeper's whole telegraph, so it drives the pose the
    // way a windup drives everyone else's.
    if (m.kind == game::MOB_CREEPER && m.timer) d.tell = m.timer;
    // A struck mob flashes white and jolts. It is the only feedback a hit gives
    // at range, and without it combat is two numbers changing somewhere the
    // player cannot see them.
    // Clamped, not scaled: hitFlash is a tick count and nothing stops it being
    // set higher than the nominal five, so the strength has to saturate rather
    // than run past white and wrap the mix.
    d.hurt   = m.hitFlash > 5 ? 5 : m.hitFlash;
    d.flash  = d.hurt ? 0.30f + 0.55f * (float)d.hurt / 5.0f : 0.0f;
    // Creepers strobe while their fuse burns, faster as it runs out.
    if (m.kind == game::MOB_CREEPER && m.timer && d.flash == 0.0f)
      d.flash = ((m.timer / 5u) & 1u) ? 0.75f : 0.0f;

    // Which of the three authored views, and whether to mirror it. The rule
    // itself is in facing.h so the host tests can ask the same question.
    bool flip = false;
    d.view   = (uint8_t)facing::pickView(m.hx, m.hy, spx, spy, flip);
    d.mirror = (uint8_t)flip;
  }

  // Back to front, so a near mob covers a far one. Insertion sort: n is at
  // most MAX_MOBS and usually a handful.
  for (int i = 1; i < n; ++i) {
    const Draw key = list[i];
    int j = i - 1;
    while (j >= 0 && list[j].depth < key.depth) { list[j + 1] = list[j]; --j; }
    list[j + 1] = key;
  }

  uint16_t* base = raw();
  static int16_t srcX[FB_W];        // destination column -> source column

  for (int i = 0; i < n; ++i) {
    const Draw& d = list[i];
    const bool vil = d.kind == KIND_VILLAGER, keeper = d.kind == KIND_KEEPER;
    const sprites::MobArt& art = keeper ? sprites::kKeeperArt
                               : !vil   ? sprites::kMobArt[d.kind]
                               : d.look == game::LOOK_CEO     ? sprites::kCeoArt
                               : d.look == game::LOOK_COMPANY ? sprites::kSalarymanArt
                                                              : sprites::kVillagerArt;
    const float invD = (float)raycast::PROJ / d.depth;

    int band = distQ8Of(d.depth);   // 8.8 cells, for shadeMob
    if (band < 0) band = 0;

    // Which occlusion sample applies at this distance: the last edge at or
    // before the mob, which is its own probe 1/64 cell in front of it
    // (probeSprites) unless more than ZB_PROBES sprites are in view.
    const int bucket = raycast::zbucketOf(d.depth);

    // Feet on the terrain, not on the horizon: a mob on top of a wall has to
    // draw up there or the whole height system stops being legible.
    float feetRow = (float)cam.horizon + (cam.z - d.standZ) * invD;
    float fullH   = art.worldH * invD;

    // The jolt. A struck mob is knocked up and squashed for a few ticks, which
    // is what a hit looks like; the white flash alone reads as a lighting
    // glitch. Both decay together, so the recoil is over before the next swing.
    if (d.hurt) {
      const float k = (float)d.hurt / 5.0f;
      feetRow -= fullH * 0.10f * k;
      fullH   *= 1.0f - 0.14f * k;
    }
    const float fullW = art.worldH * invD * (float)art.w / (float)art.h;
    if (fullH < 2.0f || fullW < 2.0f) continue;

    const int y0 = (int)(feetRow - fullH), y1 = (int)feetRow;
    const int x0 = (int)(d.sx - fullW * 0.5f), x1 = (int)(d.sx + fullW * 0.5f);
    if (x1 <= x0 || y1 <= y0) continue;

    const int cx0 = x0 < 0 ? 0 : x0, cx1 = x1 > W ? W : x1;
    const int cy0 = y0 < 0 ? 0 : y0, cy1 = y1 > H ? H : y1;
    if (cx0 >= cx1 || cy0 >= cy1) continue;

    MobPal pal;
    buildMobPal(pal, art, band, (int)d.lit, d.flash);

    // The bubble is sized to the body but never too small to find, and it
    // stays below the points and chat at the top: under that text it hides the
    // words or the words hide it. Over the hat when there is room, squashed
    // when there is a little, and beside the head when a villager stands so
    // close that his hat is up in the text.
    int bubW = (int)(fullW * 0.9f);
    if (bubW < 11 * S) bubW = 11 * S;
    if (bubW > 34 * S) bubW = 34 * S;
    int bubH = bubW * 3 / 5 < 6 * S ? 6 * S : bubW * 3 / 5;
    int bubX = (int)d.sx, bubB = y0, bubT = bubW / 2;
    if (d.talk) {
      const int top = ui::topClear(s) * ui::HUD_UNIT;   // HUD units to rows
      if (bubB - TAIL - bubH < top) {
        if (bubB - TAIL - 6 * S >= top) {
          bubH = bubB - TAIL - top;
        } else {
          const int side = (int)(fullW * 0.5f) + bubW / 2 + S;
          bubX = (int)d.sx + side;
          bubT = TAIL - 1;
          if (bubX + bubW / 2 >= W) { bubX = (int)d.sx - side; bubT = bubW - TAIL; }
          bubB = top + TAIL + bubH;
          const int head = y0 + (int)(fullH * 0.3f);
          if (bubB < head) bubB = head;
        }
      }
    }

    // Too small for the art to survive being resampled into it: two or three
    // pixels of a face is noise, and noise on a moving object reads as a fault.
    // A solid silhouette in the body colour is honest at that size and is what
    // the eye is using anyway.
    if (fullH < OUTLINE_H) {
      const uint16_t body = pal.c[keeper ? KEEPER_BODY : vil ? VILLAGER_BODY : 3];
      for (int c = colOf(cx0); c <= colOf(cx1 - 1); ++c) {
        const int lim = (int)s_limit[c][bucket];
        const int cut = cy1 > lim ? lim : cy1;
        for (int y = fieldStart(cy0); y < cut; y += RSTEP)
          base[(y >> YSHIFT) * FB_W + c] = body;
      }
      if (d.talk) drawBubble(base, bubX, bubB, bubW, bubH, bubT, bucket);
      continue;
    }

    // Legs swap every half-block walked, so the stride matches the speed
    // instead of a timer, and two mobs side by side never march in step.
    //
    // Modulo art.walk, not art.frames: the frames past the walk cycle are
    // attack poses, and dealing one out as part of a stride would make a
    // zombie throw a punch every other step.
    // View-major: view V's stride frames live at V * walk, and everything from
    // views * walk onward is an attack pose.
    int frame = (int)d.view * art.walk + (((int)(d.walk * 2.0f)) % art.walk);
    const int atk = (int)art.views * (int)art.walk;
    if (d.tell && art.frames > atk) {
      // Wind up, then strike. The blow lands on the tick windup reaches
      // zero, so the arms are out for the tenth of a second before it and
      // drop on the tick it arrives — which is the tick the screen kicks and
      // the hurt flash covers anyway.
      //
      // The attack poses are drawn front-on and are used whichever view the
      // walk cycle would have picked, because a mob winding up at you has
      // turned to face you -- see the heading update in game.cpp, which points
      // it at the player for exactly as long as `windup` lasts.
      const bool strike = d.tell <= ATTACK_STRIKE;
      frame = atk + ((strike && art.frames > atk + 1) ? 1 : 0);
    }
    const uint8_t* pix = art.pix + (size_t)frame * art.h * art.w;

    // One divide per mob, not one per pixel.
    const int32_t stepX = (int32_t)(((int32_t)art.w << 16) / (x1 - x0));
    const int32_t stepY = (int32_t)(((int32_t)art.h << 16) / (y1 - y0));

    const int32_t stepYF = stepY * RSTEP;     // per stored row
    for (int x = colUp(cx0); x < cx1; x += XSTEP) {
      int32_t sx = (int32_t)(x - x0) * stepX >> 16;
      if (sx < 0) sx = 0;
      if (sx >= art.w) sx = art.w - 1;
      // The side view is drawn once and flipped here rather than authored
      // twice. A mirrored column is the whole of the difference between a mob
      // walking left and one walking right, and this table is already a
      // per-destination-column indirection -- so the flip is one subtraction in
      // a loop that exists, and it halves what has to be drawn by hand.
      srcX[x >> XSHIFT] = (int16_t)(d.mirror ? (art.w - 1 - sx) : sx);
    }

    for (int x = colUp(cx0); x < cx1; x += XSTEP) {
      // Everything nearer than this mob painted rows from s_limit downward,
      // so the mob can only show above that line. One test per column is
      // exactly the resolution the walker gives us.
      const int lim = (int)s_limit[x >> XSHIFT][bucket];
      const int cut = cy1 > lim ? lim : cy1;
      if (cy0 >= cut) continue;

      // A nearer overhang owns [hi, lo). Those rows are in front of this mob,
      // so what is left of it is at most the piece above the band and the piece
      // below it — which is exactly what you see of something standing on the
      // far side of a bridge.
      const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
      const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
      int a0 = cy0, a1 = cut, b0 = 0, b1 = 0;
      if (hi < lo && hi < cut && lo > cy0) {
        a1 = hi < cy0 ? cy0 : hi;
        b0 = lo > cut ? cut : lo;
        b1 = cut;
      }

      const uint8_t* col = pix + srcX[x >> XSHIFT];
      for (int part = 0; part < 2; ++part) {
        const int ya = fieldStart(part ? b0 : a0), yb = part ? b1 : a1;
        if (ya >= yb) continue;
        int32_t sy = (int32_t)(ya - y0) * stepY;
        uint16_t* p = base + (ya >> YSHIFT) * FB_W + (x >> XSHIFT);
        for (int y = ya; y < yb; y += RSTEP, p += FB_W, sy += stepYF) {
          int row = sy >> 16;
          if (row >= art.h) row = art.h - 1;
          const uint8_t v = col[row * art.w];
          if (v) *p = pal.c[v];
        }
      }
    }
    if (d.talk) drawBubble(base, bubX, bubB, bubW, bubH, bubT, bucket);
  }
}

// ---- dropped items ----------------------------------------------------------

// Billboarded, and what gets drawn depends on what the item is.
//
// A BLOCK is its modeled item art (2026-12-02): a small lit object per
// material, a clod, a log end, a gem, made by tools/make-sprites.py, so a drop
// reads by outline and lightness and not by a coloured square. The face
// texture is not used: stretched to a few pixels it averages to one colour.
//
// A TOOL is its own sprite, the same art the first-person view and the hotbar
// use. A silhouette is the whole point of a dropped item: it says what is worth
// crossing the room for, which a coloured box cannot.
//
// It bobs. A stationary flat square on ground of a similar colour is genuinely
// hard to find, and the bob is what separates "an item is lying there" from a
// texture artefact, for about six instructions a frame.
// The light level a heart is drawn at, however dark the cell it is lying in.
// Every other item on the floor takes the world's shading so it does not read
// as a lamp after dark; a heart is the one thing whose whole purpose is to be
// found at night while you are losing, so it carries its own floor.
//
// Four of world::LIGHT_MAX's six, not the maximum: shadeMob clamps to
// LIGHT_MAX and full brightness there is exactly what a torch looks like, so
// asking for more would both lie about the number and make the heart read as a
// light source rather than as a lit object. It still fogs with distance.
constexpr int HEART_GLOW = 4;

#include "shoproom.inl"   // the shop room's goods and pad, and their probes

// The portal: the spawner's own picture, a block wide and two high, its middle
// turning. It is not shaded by the hour: a portal is a light, and it has to be
// found again after dark.
void drawPortal(const game::State& s, const raycast::Camera& cam) {
  if (!s.portalOn) return;
  static uint8_t s_turn = 0;
  if (field() == 0) ++s_turn;     // once a whole picture, not once a field
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  uint16_t* base = raw();

  const float spx = world::deltaX(cam.px, (float)s.portalX + 0.5f);
  const float spy = world::deltaY(cam.py, (float)s.portalY + 0.5f);
  const float tx = invDet * (cam.dy * spx - cam.dx * spy);
  const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
  if (ty < 0.20f) return;
  const float invD = (float)raycast::PROJ / ty;

  const int cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
  const int cy = (int)((float)cam.horizon + (cam.z - ((float)s.portalZ + 1.0f)) * invD);
  const int bucket = raycast::zbucketOf(ty);

  int w = (int)(0.9f * invD);
  if (w < 2) w = 2;
  if (w > 200 * S) w = 200 * S;
  const int h = w * 2;

  const uint8_t (*sp)[3] = special_art::kPal[game::SI_SHOP];
  uint16_t pal[special_art::PAL_N];
  for (int k = 1; k < special_art::PAL_N; ++k)
    pal[k] = pack(sp[k][0], sp[k][1], sp[k][2]);
  const int phase = (s_turn >> 3) & 3;

  const int x0 = cx - w / 2, y0 = cy - h / 2;
  const int stepX = (special_art::N << 16) / w;
  const int stepY = (special_art::N << 16) / h;
  for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + w > W ? W : x0 + w); x += XSTEP) {
    const int lim = (int)s_limit[x >> XSHIFT][bucket];
    const int cut = y0 + h > lim ? lim : y0 + h;
    const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
    const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
    const int c = ((x - x0) * stepX) >> 16;
    if ((unsigned)c >= (unsigned)special_art::N) continue;
    for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
      if (y >= H) break;
      if (hi < lo && y >= hi && y < lo) continue;
      const int r = ((y - y0) * stepY) >> 16;
      if ((unsigned)r >= (unsigned)special_art::N) continue;
      uint8_t k = special_art::texel(game::SI_SHOP, r, c);
      if (!k) continue;
      if (k >= 2 && k <= 5) k = (uint8_t)(2 + (k - 2 + phase) % 4);
      base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[k];
    }
  }
}

void drawDrops(const game::State& s, const raycast::Camera& cam) {
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  uint16_t* base = raw();

  for (int i = 0; i < game::MAX_DROPS; ++i) {
    const game::Drop& d = s.drops[i];
    if (!d.alive) continue;

    // Bobbing is driven by the item's own remaining life, so two drops side by
    // side are out of phase instead of pulsing as one block.
    const float bob = d.rest
        ? 0.055f * sinf((float)d.life * 0.06f + (float)i)
        : 0.0f;

    const float spx = world::deltaX(cam.px, d.x), spy = world::deltaY(cam.py, d.y);
    const float tx = invDet * (cam.dy * spx - cam.dx * spy);
    const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
    // Past the stop no terrain is drawn, so a fully fogged drop would be a
    // fog-colored speck on the background gradient: culled like the mobs.
    if (ty < 0.20f || ty > raycast::g_maxDist) continue;
    const float invD = (float)raycast::PROJ / ty;

    const int cx = (int)((float)W * 0.5f * (1.0f + tx / ty));
    const int cy = (int)((float)cam.horizon
                         + (cam.z - (d.z + 0.22f + bob)) * invD);

    const int bucket = raycast::zbucketOf(ty);

    // The drop's own floor does not hide it: probeSprites gave this drop an
    // edge 1/64 cell in front of it, and the walker's sample at an edge holds
    // only the part of the crossing cell in front of the edge, so the floor
    // under the drop reaches at most to the drop's bottom row. Everything
    // between the camera and the drop is in it, a low wall included. Before
    // 2026-12-02 the sample was taken a bucket edge short of the drop and a
    // cut no higher than the drop's own floor was retaken from a nearer
    // bucket, which let a low wall through (_retired/2026-12-02-groundcut).
    auto groundCut = [&](int c) { return (int)s_limit[c][bucket]; };

    int sz = (int)(0.32f * invD);
    if (sz < 2) sz = 2;
    if (sz > 26 * S) sz = 26 * S;   // the cap scales with the canvas, or near drops shrink

    int band = distQ8Of(ty);   // 8.8 cells, for shadeMob
    if (band < 0) band = 0;
    const int lit = (int)world::light((int)d.x, (int)d.y);

    // Everything goes through the world's shading, or an item would sit at full
    // daylight brightness after dark and read as a lamp.
    if (game::isTool(d.item)) {
      const bool sword = game::toolKind(d.item) == game::TK_SWORD;
      const uint8_t* art = sword ? &sprites::kSword[0][0][0]
                                 : &sprites::kPick[0][0][0];
      const uint8_t tier = game::toolTier(d.item);
      const uint8_t (*sp)[3] = sword ? sprites::kSwordTierPal[tier]
                                     : sprites::kPickTierPal[tier];

      // Shade the palette once, not once per pixel: eleven entries against up
      // to 676 texels, and the shade is constant across the whole billboard.
      uint16_t pal[sprites::PICK_COLOURS];
      for (int k = 1; k < sprites::PICK_COLOURS; ++k)
        pal[k] = shadeMob(sp[k][0], sp[k][1], sp[k][2], band, lit);

      // The art is square and the billboard is square, so one fixed-point step
      // walks both axes. Nearest-neighbour, like every other blit here.
      const int step = (sprites::PICK_W << 16) / (sz > 0 ? sz : 1);
      const int x0 = cx - sz / 2, y0 = cy - sz / 2;
      for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + sz > W ? W : x0 + sz); x += XSTEP) {
        const int lim = groundCut(x >> XSHIFT);
        const int cut = y0 + sz > lim ? lim : y0 + sz;
        const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
        const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
        const int sx = ((x - x0) * step) >> 16;
        if ((unsigned)sx >= (unsigned)sprites::PICK_W) continue;
        for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
          if (y >= H) break;
          if (hi < lo && y >= hi && y < lo) continue;
          const int sy = ((y - y0) * step) >> 16;
          if ((unsigned)sy >= (unsigned)sprites::PICK_H) continue;
          const uint8_t v = art[sy * sprites::PICK_W + sx];
          if (v) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[v];
        }
      }
      continue;
    }

    // Goods (apple, bread, bed, compass) are their 16x16 item icon on a
    // billboard, shaded like the world. Before 2026-12-01 they fell through to
    // the block path below and drew as a grass cube.
    if (game::isGood(d.item)
        && game::goodKind(d.item) < special_art::ICON_COUNT) {
      const uint8_t icon = game::goodKind(d.item);
      uint16_t pal[special_art::PAL_N];
      for (int k = 1; k < special_art::PAL_N; ++k)
        pal[k] = shadeMob(special_art::kIconPal[icon][k][0],
                          special_art::kIconPal[icon][k][1],
                          special_art::kIconPal[icon][k][2], band, lit);
      const int step = (special_art::N << 16) / (sz > 0 ? sz : 1);
      const int x0 = cx - sz / 2, y0 = cy - sz / 2;
      for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + sz > W ? W : x0 + sz); x += XSTEP) {
        const int lim = groundCut(x >> XSHIFT);
        const int cut = y0 + sz > lim ? lim : y0 + sz;
        const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
        const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
        const int sx = ((x - x0) * step) >> 16;
        if ((unsigned)sx >= (unsigned)special_art::N) continue;
        for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
          if (y >= H) break;
          if (hi < lo && y >= hi && y < lo) continue;
          const int sy = ((y - y0) * step) >> 16;
          if ((unsigned)sy >= (unsigned)special_art::N) continue;
          const uint8_t v = special_art::iconTexel(icon, sy, sx);
          if (v) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[v];
        }
      }
      continue;
    }

    // Before the block path. world::info() clamps an id it does not know back
    // to entry zero rather than reading off the end of its table, so an
    // unhandled pickup is a grass-green cube rather than a crash -- which is
    // worse in its way, because it looks deliberate.
    if (d.item == game::ITEM_HEART) {
      // Lifted out of the dark by its own light. Everything else here goes
      // through the world's shading so it cannot read as a lamp after sunset;
      // the heart is the one exception, because the situation it exists for is
      // that it is night, you are hurt, and you have to be able to FIND it.
      const int hl = lit < HEART_GLOW ? HEART_GLOW : lit;
      uint16_t pal[sprites::HEART_COLOURS];
      for (int k = 1; k < sprites::HEART_COLOURS; ++k)
        pal[k] = shadeMob(sprites::kHeartPal[k][0], sprites::kHeartPal[k][1],
                          sprites::kHeartPal[k][2], band, hl);

      const uint8_t* art = &sprites::kHeart[0][0][0];
      const int step = (sprites::HEART_W << 16) / (sz > 0 ? sz : 1);
      const int x0 = cx - sz / 2, y0 = cy - sz / 2;
      for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + sz > W ? W : x0 + sz); x += XSTEP) {
        const int lim = groundCut(x >> XSHIFT);
        const int cut = y0 + sz > lim ? lim : y0 + sz;
        const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
        const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
        const int sx = ((x - x0) * step) >> 16;
        if ((unsigned)sx >= (unsigned)sprites::HEART_W) continue;
        for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
          if (y >= H) break;
          if (hi < lo && y >= hi && y < lo) continue;
          const int sy = ((y - y0) * step) >> 16;
          if ((unsigned)sy >= (unsigned)sprites::HEART_H) continue;
          const uint8_t v = art[sy * sprites::HEART_W + sx];
          if (v) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[v];
        }
      }
      continue;
    }

    // A block is its modeled item art (sprites::kBlockItem, made by
    // tools/make-sprites.py): a turf clod, a log end, a snowball, the same
    // picture the hotbar shows, shaded like the world. A torch or lava drop is a
    // light, so it keeps the heart's floor and stays findable after dark.
    if (d.item < world::B_COUNT) {
      const uint8_t mat = d.item;
      const int bl = (world::emission(mat) > 0) && lit < HEART_GLOW
                         ? HEART_GLOW : lit;
      const uint8_t (*bp)[3] = sprites::blockItemPal(mat);
      const int nc = sprites::blockItemColours(mat);
      uint16_t pal[sprites::BLOCKITEM_COLOURS];
      for (int k = 1; k < nc; ++k) pal[k] = shadeMob(bp[k][0], bp[k][1], bp[k][2], band, bl);
      const uint8_t (*art)[sprites::BLOCKITEM_W] = sprites::blockItemArt(mat);
      const int step = (sprites::BLOCKITEM_W << 16) / (sz > 0 ? sz : 1);
      const int x0 = cx - sz / 2, y0 = cy - sz / 2;
      for (int x = colUp(x0 < 0 ? 0 : x0); x < (x0 + sz > W ? W : x0 + sz); x += XSTEP) {
        const int lim = groundCut(x >> XSHIFT);
        const int cut = y0 + sz > lim ? lim : y0 + sz;
        const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
        const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
        const int sx = ((x - x0) * step) >> 16;
        if ((unsigned)sx >= (unsigned)sprites::BLOCKITEM_W) continue;
        for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
          if (y >= H) break;
          if (hi < lo && y >= hi && y < lo) continue;
          const int sy = ((y - y0) * step) >> 16;
          if ((unsigned)sy >= (unsigned)sprites::BLOCKITEM_H) continue;
          const uint8_t v = art[sy][sx];
          if (v) base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = pal[v];
        }
      }
      continue;
    }

    // Anything else left is an id nothing above knows: a cube in entry zero's
    // colour (world::info clamps), so it is at least visible.
    const world::BlockInfo& bi = world::info(d.item);
    const uint8_t r = bi.r, g = bi.g, b = bi.b;
    const uint16_t body = shadeMob(r, g, b, band, lit);
    // A lid two shades up, so the thing reads as a cube with a top rather than
    // as a flat chip standing on the ground.
    auto up = [](uint8_t v) { const int q = v + 46; return (uint8_t)(q > 255 ? 255 : q); };
    const uint16_t lid = shadeMob(up(r), up(g), up(b), band, lit);
    const int lidH = sz / 4;

    const int x0 = cx - sz / 2, x1 = x0 + sz;
    const int y0 = cy - sz / 2, y1 = y0 + sz;
    for (int x = colUp(x0 < 0 ? 0 : x0); x < (x1 > W ? W : x1); x += XSTEP) {
      // The clip mobs and particles use: the ground cut, then the slab band.
      const int lim = groundCut(x >> XSHIFT);
      const int cut = y1 > lim ? lim : y1;
      const int hi = (int)s_slabHi[x >> XSHIFT][bucket];
      const int lo = (int)s_slabLo[x >> XSHIFT][bucket];
      for (int y = fieldStart(y0 < 0 ? 0 : y0); y < cut; y += RSTEP) {
        if (y >= H) break;
        if (hi < lo && y >= hi && y < lo) continue;
        base[(y >> YSHIFT) * FB_W + (x >> XSHIFT)] = (y < y0 + lidH) ? lid : body;
      }
    }
  }
}

#include "sprites_juice.inl"

}  // namespace render
