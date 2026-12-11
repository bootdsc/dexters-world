// =============================================================================
//  content/blocks.h — the materials
//
//  Colour, toughness and yield per block. Textures are tools/make-textures.py.
//  Included by world.cpp only; edit here, the host tests say what broke.
// =============================================================================
#pragma once

#include <stdint.h>

#include "../world.h"

namespace world {

// Colours are chosen for separation *after* distance shading flattens them
// together — hence grass being unnaturally saturated, and coal not being black
// (a black block is indistinguishable from a far-away anything).
// Toughness is in effort, and the player supplies EFFORT_PER_TICK of it at
// TICK_HZ — so 960/second at level zero, and a value here divided by 960 is
// roughly the seconds that block takes by hand. Grass comes away in under half
// a second and iron takes a committed two: with one-metre cubes, anything
// faster breaks blocks by the handful and mining has no weight at all.
// Distance fog pulls every colour toward the same grey, so blocks have to be
// separated by *brightness* as much as by hue — two materials of the same hue
// and the same value are the same block as soon as they are six cells away. The
// warm family (dirt, wood, plank, iron) is spread from very dark to very light
// for exactly that reason.
//
// Rough luminance of each, for reference: wood 67, coal 80, dirt 102, brick
// 116, leaves 90, grass 132, stone 131, plank 155, iron 179, sand 208,
// torch 208, snow 241, lava 132, bedrock 46, masonry 103.
//
// Masonry is cut stone and it is deliberately not B_STONE. It is darker and
// cooler than natural rock, so a tower against a stone hillside is still a
// tower — and, the part that forces it, it is a *structure* material: matAt
// makes a structure column out of itself all the way down, while a
// non-structure one gets the soil profile. A keep built out of B_STONE would
// have two courses of dirt inside it, one block under its own battlements.
static const BlockInfo kInfo[B_COUNT] = {
  // name       r    g    b   tough  blk
  { "grass",   82, 168,  62,   360,   1 },   // saturated green
  { "dirt",   140,  92,  50,   400,   1 },   // mid orange-brown
  { "stone",  128, 132, 138,  1150,   2 },   // neutral grey
  { "wood",    92,  60,  36,   760,   3 },   // very dark brown, the trunk
  { "leaves",  46, 120,  44,   220,   1 },   // darker than grass
  // Coal and iron carry their old ore yields as block yields now. They are the
  // slowest things on the map to dig and the only reason to go down, so a
  // single lump for two thousand effort would make the mine not worth entering.
  { "coal",    78,  80,  88,  1540,   2 },   // stone shot through with black
  { "iron",   192, 180, 166,  2100,   3 },   // stone shot through with pale ore
  { "sand",   228, 208, 148,   340,   1 },   // pale yellow, fine grained
  { "snow",   236, 242, 250,   300,   1 },   // white, almost smooth
  { "brick",  168,  96,  84,  1400,   2 },   // terracotta, not brown
  { "plank",  206, 152,  88,   470,   1 },   // light tan, clearly milled
  { "masonry", 96, 104, 122,  1500,   2 },   // cut stone, cool and dark
  { "torch",  252, 178,  56,   200,   1 },   // flame orange, not sand
  { "lava",   238,  96,  30,     0,   0 },   // unbreakable: bridge over it
  { "bedrock", 44,  46,  52,     0,   0 },
  // The deep reward. Toughness above iron's so the tier that mines it fastest
  // is the one it makes, and a single block per break because three would make
  // one lucky seam kit you out for the whole run. Cyan because every other
  // material on the map is warm or grey, and its luminance (~195) sits in the
  // gap between iron's 179 and sand's 208 -- fog flattens hue long before it
  // flattens brightness, so the gap is what keeps it readable at range.
  { "diamond",110, 232, 228,  3000,   1 },   // pale cyan, unmistakable in stone
  // Neo Tokyo. Glass is darker than anything but bedrock (~50) so a tower reads
  // as a dark slab against any hillside. The two neons are told apart by
  // lightness first: neon ~220, sign ~107.
  { "glass",   40,  52,  70,   300,   1 },   // dark blue-black tower glass
  { "neon",   190, 255, 110,   250,   1 },   // lit lime tube, the light neon
  { "sign",   210,  44, 160,   250,   1 },   // lit magenta panel, the dark neon
  // The secret shop's walls. Ten times diamond's toughness and no yield: a
  // player can cut through one, slowly, for nothing, so the way in stays the
  // glyph or the portal. Not zero like bedrock: every flattening loop (tests,
  // tools) that mines a cell down to the ground would spin forever on a room
  // under it. Full bright at any hour (shade.cpp), but it emits nothing, so it
  // spreads no light and does not stop building next to it.
  { "glow",   176, 150, 232, 30000,   0 },   // lilac tiles, luminance ~162
  // The realms' ground. Water is unbreakable like lava (bridge it or wade it).
  // Basalt is the lava land's rock: dark, purple-grey, slower than stone.
  // Magma is basalt with lit cracks. Ice is pale blue, quick to break.
  { "water",   44, 112, 196,     0,   0 },   // lake blue
  { "basalt",  58,  50,  62,  1300,   1 },   // near-black purple-grey rock
  { "magma",  112,  44,  26,  1300,   1 },   // dark red rock, fire in the cracks
  { "ice",    168, 208, 240,   500,   1 },   // pale blue, glassy
};

}  // namespace world
