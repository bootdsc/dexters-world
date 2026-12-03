// =============================================================================
//  render/hand.cpp — the held tool or block, and the hurt border
//
//  Part of the renderer; see render.h for the frame order and internal.h for
//  the state the parts share. Built as one translation unit on the board
//  (src/unity.cpp) and as separate ones on the host.
// =============================================================================
#include "internal.h"

#include "../content/special_art.h"
#include "../hud.h"  // BAR_Y: the strike lands on the hotbar instead of under it

namespace render {

// ---- the tool ---------------------------------------------------------------
//
// The pickaxe is authored pixel art now (tools/make-sprites.py), not a shape
// assembled at runtime from rotated squares. The old one had a correct
// silhouette and nothing inside it: one flat colour for the head, one for the
// haft, and a single lit edge. Art with an outline and four steps of metal
// reads as a tool made of something.
//
// Rotation happens in *texel* space, not pixel space. Each source texel becomes
// a solid SCALE x SCALE block on the panel, so the chunky pixels stay chunky
// through the whole swing instead of dissolving into a resampled smear —
// rotating the pixels would throw away exactly what makes it pixel art.

// Offsets only. The tool is never rotated — see drawTool for why — so the third
// column is what the arc *would* have leaned by, kept because it is what shapes
// the dx/dy curve and reads as the swing's phase.
struct SwingFrame { int8_t dx, dy, ang; };

// Hand-authored rather than generated from a curve: a swing is not symmetric.
// It winds up slowly, strikes in three frames, and recovers unhurried, and that
// asymmetry is the whole reason it reads as effort.
static const SwingFrame kSwing[game::TOOL_ANIM] = {
  {  0,   0,   0 }, {  2,  -3,   6 }, {  5,  -6,  13 }, {  7,  -9,  20 },
  {  8, -11,  26 }, {  4,  -4,   4 }, { -6,   8, -22 }, { -13, 16, -38 },
  { -11, 14, -32 }, { -8,  10, -22 }, { -5,   6, -14 }, { -3,   4,  -8 },
  { -2,   2,  -4 }, { -1,   1,  -2 }, {  0,   1,  -1 }, {  0,   0,   0 },
};


// Both tools and the empty hand go through the same blit: same palette layout,
// same swing arc, and the tool art agrees that 'a'..'d' are the four metal
// steps. The texel array, its dimensions, the palette and the anchor all differ
// per family, so the caller passes those and everything below is shared.
//
// The palette SIZE has to agree, because the blit builds one fixed-length table
// on the stack; dimensions do not, which is why the width is a parameter (the
// hand is 17x25 against the tools' 16x16). Said here rather than discovered as
// a stack overrun if make-sprites.py ever gives a family more colours.
static_assert(sprites::SWORD_W == sprites::PICK_W &&
              sprites::SWORD_H == sprites::PICK_H &&
              sprites::SWORD_COLOURS == sprites::PICK_COLOURS &&
              sprites::HAND_COLOURS == sprites::PICK_COLOURS,
              "held-item art must share a palette size, and the two tools a size");

// The palette comes in whole: a tier is a different palette end to end, so the
// caller picks it and this just packs it.
//
// The caller places it, too. The hand and the tool must rotate about the grip
// they SHARE — rotation about two different centres is not one rigid body, and
// the handle walks out of the fingers as the swing progresses. drawTool turns
// the frame into one anchor and one angle for both.
// The torch light where the player stands, plus the glow the player carries
// (two of world::LIGHT_MAX's six), for the held palette. Set by drawTool.
static int s_heldLit = 0;

// rows: only the art's rows above this are drawn (the fist again, over the
// item it holds); the whole sprite by default.
// ncol: the palette's entries; the block items use 16, the rest 11.
static void blitHeld(const uint8_t* art, int aw, int ah,
                     const uint8_t (*srcPal)[3], int cx, int cy,
                     int SCALE, int angDeg, int rows = 255,
                     int ncol = sprites::PICK_COLOURS) {

  // Panel pixels per texel, and the caller's, not a constant. The tools are
  // 32x32 and take 2, for the 64 pixels a held item has always occupied; the
  // hand is 10x21 and takes the same 2, so its texels are the same size as
  // theirs and the sprite is simply smaller.
  const int ax = cx, ay = cy;

  // Shaded once per frame: eleven entries against up to a thousand texels.
  // Lit like the world where the player stands (the hour, torch light and the
  // glow the player carries), never fogged: a hand at full daylight brightness
  // after dark reads as a lamp.
  uint16_t pal[sprites::BLOCKITEM_COLOURS];
  if (ncol > sprites::BLOCKITEM_COLOURS) ncol = sprites::BLOCKITEM_COLOURS;
  for (int i = 1; i < ncol; ++i)
    pal[i] = shadeMob(srcPal[i][0], srcPal[i][1], srcPal[i][2], 0, s_heldLit);

  // The swing leans as well as moves, and the direction of the loop is what
  // makes that work. It walks the *destination* — every panel pixel the tool
  // could cover — and asks each one which source texel it came from, by
  // rotating it backwards. A hole is then impossible by construction: every
  // pixel in the box is written or deliberately skipped.
  //
  // Walking the SOURCE instead drops destination pixels at any angle off ninety
  // degrees, which tears a one-texel outline open and comes apart mid-swing.
  // Nearest-neighbour, so no colour is invented and the palette stays exactly
  // the nine entries above.
  const int hw = aw / 2, hh = ah / 2;

  // The backwards rotation, in 16.16, with the texel-to-pixel scale folded in
  // so the inner loop divides by nothing.
  const float rad = (float)angDeg * 0.017453292f;
  const int32_t cs = (int32_t)(cosf(rad) * (65536.0f / SCALE));
  const int32_t sn = (int32_t)(sinf(rad) * (65536.0f / SCALE));

  // How far the leaned sprite can reach from its centre: half its width times
  // |cos| + |sin|. Computed rather than fixed at the diagonal because most
  // frames are barely leaned and the whole box is scanned — an upright tool
  // should not pay for the slack a fully leaned one needs.
  const int32_t acs = cs < 0 ? -cs : cs, asn = sn < 0 ? -sn : sn;
  // From the art's LONGER side, so a family taller than it is wide — the hand —
  // does not get its bottom clipped away by a box sized for its width.
  const int longest = aw > ah ? aw : ah;
  const int R = (int)(((int32_t)(longest * SCALE / 2)
                       * (acs + asn) * SCALE) >> 16) + 2;

  const int x0 = ax - R < 0 ? 0 : ax - R, x1 = ax + R > W ? W : ax + R;
  const int y0 = ay - R < 0 ? 0 : ay - R, y1 = ay + R > H ? H : ay + R;

  // Stored columns and this field's rows only; the art is stepped across by
  // whole stored columns.
  const int sx0 = colUp(x0);
  const int32_t csX = cs * XSTEP, snX = sn * XSTEP;
  for (int py = fieldStart(y0); py < y1; py += RSTEP) {
    const int dy = py - ay;
    // Both source coordinates are linear in px, so the two multiplies happen
    // once a row and the inner loop is an add each.
    int32_t u = (int32_t)(sx0 - ax) * cs + (int32_t)dy * sn;
    int32_t v = (int32_t)dy * cs - (int32_t)(sx0 - ax) * sn;
    uint16_t* row = rowAt(py);
    for (int px = sx0; px < x1; px += XSTEP, u += csX, v -= snX) {
      // Unsigned compare catches negative and past-the-end in one test.
      const unsigned sx = (unsigned)((u >> 16) + hw);
      const unsigned sy = (unsigned)((v >> 16) + hh);
      if (sx >= (unsigned)aw || sy >= (unsigned)ah || sy >= (unsigned)rows)
        continue;
      const uint8_t val = art[sy * aw + sx];
      if (val) row[px >> XSHIFT] = pal[val];
    }
  }
}

// What is in the selected slot is what is in the hand. This is the item system
// where the player actually reads it — the hotbar says what is selected, and
// this says it again in the place they are already looking.
// The grip: where the fist's PALM lands on the panel, and the point everything
// held turns about. The tool anchors below are chosen so each tool's handle
// crosses it.
//
// It is solved from the art rather than guessed. blitHeld anchors a sprite by
// its centre, and the hand's centre is halfway down a 27-row cell — most of the
// way into the forearm. Setting the grip to that centre put the handle across
// the middle of the arm instead of through the fingers, which is exactly how it
// looked. HAND_X/Y below are what place the palm texel (5,5), turned by
// HAND_TILT, at GRIP_X/Y.
constexpr int GRIP_X = 204, GRIP_Y = 120;
// The hand's art stands straight up; a fist rising vertically out of the bottom
// of the panel does not read as an arm, so it is tilted before anything else.
constexpr int HAND_TILT = -35;
// 2026-12-01: the hand is 24x58 texels now, drawn at half a tool's texel size
// (S logical px a texel: one stored column by two rows on the board, a tool's
// texel is two by four), placed by the art's own preview.
constexpr int HAND_X = 214, HAND_Y = 134;
// Where a 16x16 item (the shop's items, the goods) is centred, in the same
// 240x160 layout as the grip: low enough that the fingers drawn over it hold
// its lower edge.
constexpr int ITEM_X = 206, ITEM_Y = 106;
// The two guns: placed by eye on the 2026-12-02 renders so the grip (art
// columns 10 to 13, rows 8 to 12) sits behind the redrawn fist and the body
// rests on the knuckles, barrel toward the crosshair.
constexpr int GUN_X = 195, GUN_Y = 111;
// A held block is its modeled 16x16 item (the hotbar's), drawn like the
// goods: the item's grip texel (sprites::blockItemGrip) lands here, low in the
// fingers, so the fist closes round its base, or round the torch's stick.
constexpr int BLOCK_X = 206, BLOCK_Y = 116;
// The fist's rows of the hand art (fingers, back of the hand and thumb, down
// to the wrist): drawn a second time over the held item, so the fingers wrap a
// haft, a grip or a block's lower edge instead of the item lying on top.
constexpr int FIST_ROWS = 26;

// The lowest row the fist and a held tool may paint. The hotbar is drawn after
// the hand, so a fist that sinks into the bar's rows goes behind it: at the
// bottom of the strike (kSwing frame 7) it sank about forty rows in, and at
// 20 fps that was one frame of every swing, the fist gone behind the slots.
// The pickaxe's head reaches lower than the fist there. The strike lands on the
// bar instead (drawTool). One row clear of the selected slot's frame.
constexpr int FIST_FLOOR = ui::BAR_Y - 3;

// How far below a sprite's centre, in panel rows, its lowest painted texel
// reaches with the art turned by angDeg at scale panel pixels a texel: the
// largest lowest corner of a painted texel in the first `rows` rows, through
// the rotation blitHeld draws with (a texel (k, r) covers u in [k - hw,
// k - hw + 1) and v in [r - hh, r - hh + 1), and lands at y = scale * (u sin
// + v cos)). Rounded up, so the floor holds whatever the blit's fixed point
// rounds to. The fist's 26 x 24 texels and a tool's 32 x 32, once a frame and
// only while the swing is below its rest height.
static int artLow(const uint8_t* art, int aw, int ah, int rows, int angDeg,
                  int scale) {
  const float rad = (float)angDeg * 0.017453292f;
  const float c = cosf(rad), sn = sinf(rad);
  const int hw = aw / 2, hh = ah / 2;
  float low = -1e9f;
  for (int r = 0; r < rows && r < ah; ++r)
    for (int k = 0; k < aw; ++k) {
      if (!art[r * aw + k]) continue;
      const float y = (float)(k - hw) * sn + (float)(r - hh) * c;
      if (y > low) low = y;
    }
  low += (sn > 0.0f ? sn : 0.0f) + (c > 0.0f ? c : 0.0f);
  return (int)ceilf(low * (float)scale);
}

static bool holdsGun(uint8_t held) {
  return held == game::specialId(game::SI_CREATOR) ||
         held == game::specialId(game::SI_ERASER);
}

// A shot kicks the gun back toward the player and it settles over the beam's
// few ticks. Panel pixels.
static int gunKick(const game::State& s) {
  return holdsGun(game::heldItem(s)) ? (int)s.beamTicks * S : 0;
}

// The muzzle on the panel: the barrel's end texel (column 1, row 5 of the gun
// art), at rest plus the kick. drawTool draws the gun at GUN_X, GUN_Y at
// three tool texels a pixel, so one art texel is 3 * S panel pixels.
static void muzzleAt(const game::State& s, int& mx, int& my) {
  const int k = gunKick(s);
  mx = GUN_X * S + (2 * (1 - 8) + 1) * 3 * S / 2 + k;
  my = GUN_Y * S + (2 * (5 - 8) + 1) * 3 * S / 2 + k / 2;
}

void drawBeam(const game::State& s, const raycast::Camera& cam) {
  if (!s.beamTicks) return;
  const uint8_t held = game::heldItem(s);
  if (!holdsGun(held) || game::specialKind(held) != s.beamKind) return;

  // Where the shot landed, projected the way particles are.
  const float det = cam.planeX * cam.dy - cam.dx * cam.planeY;
  if (fabsf(det) < 1e-6f) return;
  const float invDet = 1.0f / det;
  const float spx = world::deltaX(cam.px, s.beamX), spy = world::deltaY(cam.py, s.beamY);
  const float tx = invDet * (cam.dy * spx - cam.dx * spy);
  const float ty = invDet * (-cam.planeY * spx + cam.planeX * spy);
  int ex = W / 2, ey = cam.horizon;
  if (ty >= 0.20f) {
    const float invD = (float)raycast::PROJ / ty;
    ex = (int)((float)W * 0.5f * (1.0f + tx / ty));
    ey = (int)((float)cam.horizon + (cam.z - s.beamZ) * invD);
  }
  if (ex < 0) ex = 0; else if (ex >= W) ex = W - 1;
  if (ey < 0) ey = 0; else if (ey >= H) ey = H - 1;

  int mx, my;
  muzzleAt(s, mx, my);

  // The gun's own glow and core colours. The two beams differ in pattern as
  // well as colour: the creator's is solid, the eraser's dashed.
  const uint8_t k = s.beamKind;
  const uint8_t* g = special_art::kPal[k][8];
  const uint8_t* c = special_art::kPal[k][9];
  const uint16_t glow = pack(g[0], g[1], g[2]);
  const uint16_t core = pack(c[0], c[1], c[2]);
  const bool dashed = k == game::SI_ERASER;

  auto blob = [&](int x, int y, int half) {
    const int x0 = x - half < 0 ? 0 : x - half, x1 = x + half >= W ? W - 1 : x + half;
    const int y0 = y - half < 0 ? 0 : y - half, y1 = y + half >= H ? H - 1 : y + half;
    const int in = half / 2;
    for (int py = fieldStart(y0); py <= y1; py += RSTEP) {
      uint16_t* row = rowAt(py);
      const int dy = py - y;
      const bool rowCore = dy >= -in && dy <= in;
      for (int px = colUp(x0); px <= x1; px += XSTEP) {
        const int dx = px - x;
        row[px >> XSHIFT] = (rowCore && dx >= -in && dx <= in) ? core : glow;
      }
    }
  };

  const int ddx = ex - mx, ddy = ey - my;
  const int adx = ddx < 0 ? -ddx : ddx, ady = ddy < 0 ? -ddy : ddy;
  const int n = (adx > ady ? adx : ady) / 2 + 1;   // a sample every 2 px
  const float len = sqrtf((float)(ddx * ddx + ddy * ddy));
  for (int i = 0; i <= n; ++i) {
    const float t = (float)i / (float)n;
    // Dashes of 10 px with 8 px gaps along the beam.
    if (dashed && fmodf(t * len, 18.0f) >= 10.0f) continue;
    const int half = (int)(2.0f * S * (1.0f - t)) + S / 2 + 1;
    blob(mx + (int)((float)ddx * t), my + (int)((float)ddy * t), half);
  }
  // A flash where it landed, shrinking over the beam's ticks.
  blob(ex, ey, S + 3 * S * (int)s.beamTicks / game::BEAM_TICKS);
}

void drawTool(const game::State& s) {
  const SwingFrame& f = kSwing[s.toolPhase % game::TOOL_ANIM];
  const uint8_t held = game::heldItem(s);
  {
    const int lit = (int)world::light((int)floorf(s.cam.px), (int)floorf(s.cam.py)) + 2;
    s_heldLit = lit > world::LIGHT_MAX ? world::LIGHT_MAX : lit;
  }
  const bool tool = game::isTool(held);
  const bool sword = tool && game::toolKind(held) == game::TK_SWORD;

  // The swing's reach, in eighths. The sword takes more than the pickaxe: a
  // sword is swung and a pickaxe is driven, and one reach for both makes them
  // the same gesture.
  const int amp = sword ? 17 : 12;
  const int ang = (int)f.ang * amp / 12;
  const int kick = gunKick(s);
  const int dx  = (int)f.dx * amp * S / 8 + kick;
  int       dy  = (int)f.dy * amp * S / 8 + kick / 2;   // lifted at the floor below

  // Hand and tool are ONE rigid body. Both turn about the grip rather than each
  // about its own centre — rotate two sprites about two different points and
  // they come apart, which is exactly what the handle did: it walked out of the
  // fingers as the arc progressed.
  const float rad = (float)ang * 0.017453292f;
  const float cs = cosf(rad), sn = sinf(rad);
  auto place = [&](int x, int y, int& ox, int& oy) {
    // Laid out at 240x160 like the HUD; scaled here for a sharper view.
    const float vx = (float)((x - GRIP_X) * S), vy = (float)((y - GRIP_Y) * S);
    ox = GRIP_X * S + (int)lrintf(vx * cs - vy * sn) + dx;
    oy = GRIP_Y * S + (int)lrintf(vx * sn + vy * cs) + dy;
  };

  // The whole arm first, the item over it, then the fist again on top (the
  // FIST_ROWS blit at the end): the sleeve and cuff stay behind the item and the
  // fingers close in front of it.
  int hx, hy;
  place(HAND_X, HAND_Y, hx, hy);
  // A tool, or a shop pickaxe, is the 32x32 art at its own anchor: one anchor
  // per kind, as the two tools do not have their handle in the same place, so
  // one number cannot put both across the palm.
  const bool pickLike = tool || (game::isSpecial(held) &&
                                 special_art::usesPick(game::specialKind(held)));
  const uint8_t* toolArt = sword ? &sprites::kSword[0][0][0] : &sprites::kPick[0][0][0];
  const int toolX = sword ? 228 : 222, toolY = sword ? 98 : 104;
  // The strike lands on the hotbar: where the fist or the tool would sink
  // below FIST_FLOOR, hand and item rise together by the difference, so the
  // low frames of the swing ride along the bar's top and the rest pose and the
  // wind-up, which are above it, do not move. dy is the lift's carrier: place
  // reads it for the item below.
  if (dy > 0) {
    int low = hy + artLow(&sprites::kHand[0][0][0], sprites::HAND_W,
                          sprites::HAND_H, FIST_ROWS, HAND_TILT + ang, S);
    if (pickLike) {
      int tx, ty;
      place(toolX, toolY, tx, ty);
      const int tl = ty + artLow(toolArt, sprites::PICK_W, sprites::PICK_H,
                                 sprites::PICK_H, ang, 2 * S);
      if (tl > low) low = tl;
    }
    const int over = low - FIST_FLOOR;
    if (over > 0) { dy -= over; hy -= over; }
  }
  blitHeld(&sprites::kHand[0][0][0], sprites::HAND_W, sprites::HAND_H,
           sprites::kHandPal, hx, hy, S, HAND_TILT + ang);
  bool holding = true;

  if (tool) {
    const uint8_t tier = game::toolTier(held);
    int tx, ty;
    place(toolX, toolY, tx, ty);
    blitHeld(toolArt, sprites::PICK_W, sprites::PICK_H,
             sword ? sprites::kSwordTierPal[tier] : sprites::kPickTierPal[tier],
             tx, ty, 2 * S, ang);
  } else if (game::isSpecial(held)) {
    // The shop's pickaxes are held as a pickaxe is; the rest are 16x16 and go
    // in at one and a half times a tool's texel size: a solid square at a full
    // tool's size read as too big beside the hand.
    const uint8_t k = game::specialKind(held);
    int tx, ty;
    if (special_art::usesPick(k)) {
      place(toolX, toolY, tx, ty);
      blitHeld(toolArt, sprites::PICK_W, sprites::PICK_H,
               special_art::kPal[k], tx, ty, 2 * S, ang);
    } else {
      uint8_t art[special_art::N * special_art::N];
      for (int r = 0; r < special_art::N; ++r)
        for (int c = 0; c < special_art::N; ++c)
          art[r * special_art::N + c] = special_art::texel(k, r, c);
      if (holdsGun(held)) place(GUN_X, GUN_Y, tx, ty);
      else                place(ITEM_X, ITEM_Y, tx, ty);
      blitHeld(art, special_art::N, special_art::N, special_art::kPal[k],
               tx, ty, 3 * S, ang);
    }
  } else if (game::isGood(held) && game::goodKind(held) < special_art::ICON_COUNT) {
    // Food, the bed and the compass: their 16x16 icons, held like the shop's
    // items so the player sees what is in hand before eating or placing it.
    const uint8_t icon = game::goodKind(held);
    uint8_t art[special_art::N * special_art::N];
    for (int r = 0; r < special_art::N; ++r)
      for (int c = 0; c < special_art::N; ++c)
        art[r * special_art::N + c] = special_art::iconTexel(icon, r, c);
    int tx, ty;
    place(ITEM_X, ITEM_Y, tx, ty);
    blitHeld(art, special_art::N, special_art::N, special_art::kIconPal[icon],
             tx, ty, 3 * S, ang);
  } else if (held < world::B_COUNT) {
    // The art's centre sits so the grip texel's centre is at BLOCK_X/Y: one
    // texel is three layout units, and a texel's centre is (2c - 15) * 3 / 2
    // units from the art's centre. Worked: the torch grips at (7, 10), giving
    // (-3 / 2, 15 / 2) = (-1, 7) in integer division, so its centre goes to
    // (206 + 1, 116 - 7) = (207, 109).
    const uint8_t* g = sprites::blockItemGrip(held);
    const int gx = (2 * g[0] - 15) * 3 / 2, gy = (2 * g[1] - 15) * 3 / 2;
    int bx, by;
    place(BLOCK_X - gx, BLOCK_Y - gy, bx, by);
    blitHeld(&sprites::blockItemArt(held)[0][0], sprites::BLOCKITEM_W,
             sprites::BLOCKITEM_H, sprites::blockItemPal(held), bx, by, 3 * S,
             ang, 255, sprites::blockItemColours(held));
  } else {
    holding = false;                          // an empty hand: nothing to close over
  }

  // fistOver: the fingers in front of what they hold.
  if (holding)
    blitHeld(&sprites::kHand[0][0][0], sprites::HAND_W, sprites::HAND_H,
             sprites::kHandPal, hx, hy, S, HAND_TILT + ang, FIST_ROWS);
}

void drawHurt(const game::State& s) {
  if (!s.hurtFlash) return;
  // A border rather than a full-screen blend: 32k blends would cost more than
  // the whole wall pass, and at this panel size the frame reads just as loudly.
  const int t = 1 + (int)s.hurtFlash / 4;
  const uint16_t c = pack(200, 40, 40);
  // In logical pixels whatever unit the 2D layer is in.
  const int u = unit();
  setUnit(1);
  frameRect(0, 0, W, H, t * S, c);
  setUnit(u);
}

}  // namespace render
