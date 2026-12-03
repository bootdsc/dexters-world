// =============================================================================
//  content/shop.h — the nephew's shop: names, lines and prices
//
//  His prices are his numbers, kept as he gave them (D:\Dexters world mod.docx).
//  METEOR STORM and BLACK HOLE are ours, from his "you can make all the other
//  items". Included by game.cpp only.
// =============================================================================
#pragma once

#include "../game.h"

namespace game {

static const SpecialInfo kSpecial[SI_COUNT] = {
  { "Shop spawner",   "Opens a portal to the shop",        0 },
  { "XL pickaxe",     "Breaks 4 more around each block",   5 },
  { "Super pickaxe",  "Every block: a 10 blast around you", 50 },
  { "Rod pickaxe",    "Tap to hook, tap again to blast",   150 },
  { "XL TNT pickaxe", "Every block: 4 TNT, 20 blasts",     400 },
  { "Ultra pickaxe",  "Every block: a beam, 75 blast",     600 },
  { "Mega dynamite",  "Throw: 20 blast, then 4 at 30",     1200 },
  { "Meteor storm",   "Meteors rain down around you",      3000 },
  { "Black hole",     "A hole that eats the land",         6000 },
  { "World ender",    "Destroys every block",              10000 },
  { "Picture frame",  "Hangs your pictures on a block",    0 },
  { "Creation gun",   "Builds from afar; - + picks block", 0 },
  { "Eraser gun",     "Removes blocks from afar",          0 },
  // v4 toys (DESIGN-v4 section 6). Our prices, kept low: these are for play.
  { "Speed juice",    "Drink: run fast for 30 s",          20 },
  { "Jump juice",     "Drink: jump high for 30 s",         20 },
  { "Glow juice",     "Drink: light up the dark, 30 s",    20 },
  { "Big juice",      "Drink: grow big for 30 s",          30 },
  { "Tiny juice",     "Drink: shrink small for 30 s",      30 },
  { "Bouncy juice",   "Pour on a block: it bounces you",   30 },
  { "Plunger",        "Sticks to a block, pulls you there", 80 },
  { "Bubble wand",    "Bubbles float monsters away",       40 },
  { "Ball cannon",    "Bouncy balls that push, not hurt",  60 },
  { "Waystone",       "Place, light, then warp between",   100 },
  { "Map compass",    "Act: mark a place. Build: pick",    40 },
  { "Hat box",        "Wear a hat. More hats to win",      25 },
  { "Pet rock",       "A rock friend that follows you",    15 },
};

// Blast sizes, his where he gave one.
constexpr int SUPER_BLAST   = 10;
constexpr int ROD_BLAST     = 15;
constexpr int ROD_FOLLOW_N  = 3;     // "then 3 more blasts in front"
constexpr int TNT_BLAST     = 20;
constexpr int TNT_N         = 4;
constexpr int ULTRA_BLAST   = 75;
constexpr int DYN_BLAST     = 20;
constexpr int DYN_FOLLOW    = 30;    // "then 4 more ahead at 30"
constexpr int DYN_FOLLOW_N  = 4;
constexpr int DYN_COOL      = 2 * TICK_HZ;   // his 2 second cooldown
constexpr int METEOR_BLAST  = 8;
constexpr int METEOR_N      = 16;
constexpr int METEOR_SPREAD = 30;
constexpr int METEOR_EVERY  = 12;    // ticks between meteors
constexpr int HOLE_TICKS    = 4 * TICK_HZ;
constexpr int HOLE_EVERY    = 20;    // a bite every third of a second
constexpr int HOLE_GROW     = 3;     // radius added per bite
constexpr int TAP_COOL      = TICK_HZ / 2;  // the storm and the hole
// Mining speed of the four shop pickaxes: four times diamond's.
constexpr int SPECIAL_EFFORT = 256;

}  // namespace game
