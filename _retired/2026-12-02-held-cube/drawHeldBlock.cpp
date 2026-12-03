// Retired 2026-12-02 from src/render/hand.cpp: the held block was a textured
// cube; version 2 holds the modeled block item the hotbar shows
// (sprites::blockItemArt). Kept for reference, not built.

// A block in the hand. Not art: a cube drawn from the material's own colour,
// three faces of it, on the same swing arc the pickaxe rides. Authoring thirteen
// held-block sprites to say "you are holding dirt" would be thirteen things to
// keep in step with the palette, and the palette is already the answer.
// cx, cy is where the cube's centre goes and ang is the swing's angle — both
// handed down by drawTool, so a held block orbits the grip and turns with the
// arm exactly as a tool does.
static void drawHeldBlock(uint8_t mat, int cx, int cy, int ang) {
  // The material's OWN texture, sampled the way a wall samples it, not a flat
  // fill of its average colour. A held block that is a plain orange square
  // while the wall in front of you is patterned brick reads as a different
  // material — and the whole job of the thing in your hand is to tell you what
  // you are about to place.
  const int m = mat < world::B_COUNT ? mat : (int)world::B_STONE;
  // The three faces' colours, lid lifted and cheek dropped, shaded once a
  // frame like the hand (the hour and the light where the player stands):
  // 24 colours against a few thousand pixels, and a held block no longer
  // glows after dark.
  uint16_t pal[3][TEXELS];
  {
    static const int kShift[3] = { 34, 0, -44 };
    auto add = [](int x, int d) {
      const int q = x + d;
      return (uint8_t)(q < 0 ? 0 : (q > 255 ? 255 : q));
    };
    for (int f = 0; f < 3; ++f)
      for (int k = 0; k < TEXELS; ++k) {
        const uint8_t* c = textures::kTexPal[m][k];
        pal[f][k] = shadeMob(add(c[0], kShift[f]), add(c[1], kShift[f]),
                             add(c[2], kShift[f]), 0, s_heldLit);
      }
  }
  auto texel = [&](int u, int v, int face) {
    return pal[face][textures::kTexel[m][u & (textures::TEX_N - 1)]
                                        [v & (textures::TEX_N - 1)]];
  };

  // 28 across. It was 40 and anchored where the hand now is, which — once the
  // hand started being drawn under everything — buried it completely.
  //
  // The three faces are laid out in the cube's OWN axes, and the panel is
  // walked BACKWARDS into them: every pixel the turned cube could cover asks
  // which face texel it came from. Mapping forwards — rotating each source
  // pixel onto the panel — drops destination pixels at 1:1 and punches holes
  // through the cube at any angle off ninety degrees. Same reason blitHeld
  // walks its destination rather than its source.
  constexpr int N = 28 * S, SKEW = 7 * S;
  constexpr int x0 = -(N + SKEW) / 2, y0 = -(N + SKEW) / 2;
  // The backwards rotation in 16.16, stepped per stored column: no float per
  // pixel.
  const float rad = (float)ang * 0.017453292f;
  const int32_t rc = (int32_t)lrintf(cosf(rad) * 65536.0f);
  const int32_t rs = (int32_t)lrintf(sinf(rad) * 65536.0f);

  // One dark rule where the lid meets the face. Without it the two planes read
  // as a gradient rather than as a corner.
  const world::BlockInfo& bi = world::info((uint8_t)m);
  auto dim = [](int v) { const int q = v - 80; return (uint8_t)(q < 0 ? 0 : q); };
  const uint16_t edge = shadeMob(dim(bi.r), dim(bi.g), dim(bi.b), 0, s_heldLit);

  const int R = N + SKEW + 2;                 // half-diagonal, rounded up
  const int py0 = cy - R < 0 ? 0 : cy - R, py1 = cy + R > H ? H : cy + R;
  const int px0 = cx - R < 0 ? 0 : cx - R, px1 = cx + R > W ? W : cx + R;
  const int sx0 = colUp(px0);
  for (int py = fieldStart(py0); py < py1; py += RSTEP) {
    uint16_t* row = rowAt(py);
    const int32_t fy = py - cy;
    int32_t ux = (sx0 - cx) * rc + fy * rs + 0x8000;
    int32_t uy = -(sx0 - cx) * rs + fy * rc + 0x8000;
    for (int px = sx0; px < px1; px += XSTEP, ux += rc * XSTEP, uy -= rs * XSTEP) {
      const int lx = (ux >> 16) - x0;
      const int ly = (uy >> 16) - y0;

      // The lid slides one pixel left per row, which is as much isometry as a
      // twenty-eight-pixel cube needs.
      if (ly >= 0 && ly < SKEW) {
        const int c = lx - (SKEW - ly);
        if (c >= 0 && c < N) {
          row[px >> XSHIFT] = texel(c * textures::TEX_N / N,
                                    ly * textures::TEX_N / SKEW, 0);
          continue;
        }
      }
      if (ly >= SKEW && ly < SKEW + N && lx >= 0 && lx < N) {
        row[px >> XSHIFT] = (ly < SKEW + S)
            ? edge
            : texel(lx * textures::TEX_N / N,
                    (ly - SKEW) * textures::TEX_N / N, 1);
        continue;
      }
      // The right cheek: a parallelogram of constant width, sheared upward by
      // the same pixel per column the lid slides by, so the two share an edge.
      const int c = lx - N;
      if (c >= 0 && c < SKEW) {
        const int r = ly - (SKEW - 1 - c);
        if (r >= 0 && r < N)
          row[px >> XSHIFT] = texel(c * textures::TEX_N / SKEW,
                                    r * textures::TEX_N / N, 2);
      }
    }
  }
}

