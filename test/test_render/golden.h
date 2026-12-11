// Panel-image hashes for test_render.cpp, one per scene, in scene order.
// Regenerate with DW_RECORD=1 only after looking at the pictures (DW_DUMP).
//
// Recorded 2026-11-14 from the Card Craft 3.5" tree as copied, before any
// refactor: every change since has had to reproduce these pixel for pixel.
// The one deliberate change is the title, for the rename.
//
// Re-recorded 2026-11-27 for the village start (mod item C5): a run now
// opens in the village with a villager ahead, the welcome in the chat and his
// bubble up, and the points line sits on a backing. Every scene with the world
// in it changed; each was checked by eye first.
//
// Re-recorded later on 2026-11-27 for the HUD redo: no plates, a see-through
// hotbar, hearts only when hurt, the points with a coin at top right, no night
// counter. Every scene with the HUD changed; each was checked by eye first.
//
// Re-recorded 2026-12-01 for the framebuffer model (render.h): the canvas is
// 480x320 logical, stored as 240 columns and drawn as two interlaced fields.
// The hash is now of the panel image composed from both fields (480x320, each
// stored pixel doubled across), no longer of a 240x160 framebuffer. Same
// content, twice the vertical detail in the 3D view; each scene was checked by
// eye first, with zoomed crops of the mobs, the HUD text and the mining grain.
//
// Re-recorded later on 2026-12-01 for the picture rebuild (render/): smooth
// light and fog shaded per span with no dither, far detail fading to each
// face's mean colour, the fog following the draw distance (28 cells on the
// host), the dithered sky gradient, 2x2 stars, the new 24x58 hand drawn at
// half a tool's texel and lit like the world, goods drops as their icons, and
// the art, chat and villager changes merged before it. A seventeenth scene,
// goods, shows the four goods on the ground. Every scene was checked by eye
// first (DW_DUMP).
//
// Re-recorded later on 2026-12-01 for the UI merge: the screens (boot,
// loading, title, controls, credits, cards in sentence case with the 5x14
// font), the HUD (toasts, quest tracker, compass, diagnostics plate, chat with
// wrapped lines) and the mod console, plus a held good drawn as its icon and
// no HUD under the pause card. Twelve scenes added after goods. Every scene was
// checked by eye first (DW_DUMP). Then drops grew to full size near the
// camera (the size cap scales with the canvas); drops and goods re-checked.
//
// Re-recorded 2026-12-02 for version 2: the ten-slot bar with the two guns
// and the shop, draw distance 40, block items modeled like the goods (drops,
// bar, cards, the hand), relief on the block textures with u running left to
// right on every face, the fist drawn over a held item, the guns and their
// beams, and the Controls card with run and flying (sixteen rows; the test's
// keys now match the board's). Seven held scenes added after credits. Every
// scene was checked by eye first (DW_DUMP).
#pragma once

#include <stdint.h>
//
// Re-recorded 2026-12-02 for version 3: the pause card's new rows, the
// Settings card (9 new scenes), 12x12 recipe art, the wider diagnostics plate,
// credit word gaps, and the skeleton that stood inside a block in the night
// scene no longer spawns there. Each changed scene was checked by eye.
// Then the renderer fixes: a sprite is no longer cut by its own floor cell
// (feet show), and the strike lifts the hand and tool onto the hotbar's top.

// Re-recorded 2026-12-03 for the round world: the map wraps on both axes with
// no border wall, the terrain is seamless across the wrap, the night sky has
// 720 stars and the day sky 22 block clouds. Every scene with the world in
// it changed; each was checked by eye first (DW_DUMP).

// Walk re-recorded 2026-12-08: the walk speed doubled (6.2 cells a second), so
// its 150 ticks end further down the village street. Only that scene changed;
// it was checked by eye first (DW_DUMP).

// Re-recorded 2026-12-11 for the lands: the four kingdom scenes are now the
// lava land, the snow land, the cloud banks and the forest of a Large world
// laid out one of each round its lake. Checked by eye (DW_DUMP).
//
// Title re-recorded 2026-12-11: a fourth row, Fight mode, second under Play, the
// rows pitched at 32. Checked by eye (DW_DUMP).

static const uint64_t kGolden[] = {
  0xB232BB125EF30C27ull,  // spawn
  0xB227409B34A88ACBull,  // walk
  0x4B1FB7E85653EBA3ull,  // mine
  0x440BBD7D063D8D23ull,  // sky
  0x538DD69F6BF0BD1Bull,  // night
  0x5743678B59C8E677ull,  // dusk
  0xD3459E5FF4657A6Bull,  // bridge
  0xAA478B6EED80016Bull,  // sword
  0xC1DBFF465F46CCEFull,  // hurt
  0x08A617E780288E7Full,  // drops
  0xF7AF418EBB0FC20Bull,  // title
  0xE8A9CE1B3E04B2B7ull,  // craft
  0x8EF2A23F91832F2Bull,  // recipes
  0x669A111FC33C625Full,  // pause
  0x45B8E1D0DC21B163ull,  // controls
  0x0ABF88FD01C2C8EBull,  // dead
  0x54DA0BF0D99AB52Full,  // goods
  0x5CD317435BDAA643ull,  // hud-hurt
  0x031AA41A5949EA1Full,  // hud-chat
  0xCE6A06E586E50CB3ull,  // hud-toast
  0x1CB34611008476EBull,  // hud-diag
  0xA462622862569DF3ull,  // hud-quest
  0xE93AE197EB8E53A7ull,  // hud-compass
  0x23B8ED485C49C793ull,  // hud-console
  0xF39AAA48BE0CC5CFull,  // console
  0x4F2CD04F8B8AFD9Full,  // console-new
  0x4F3FDFA0D738F4AFull,  // boot
  0xDBF3256CEEBE835Bull,  // loading
  0xC86D47B5E82DD8BFull,  // credits
  0x74872CB6EF696327ull,  // held-pick
  0x0057693A809ACCFBull,  // held-block
  0xDC1E7EA4649AFF27ull,  // held-torch
  0x3283EA27C2B584D7ull,  // held-creator
  0x7E15BB5F0D7BBFA3ull,  // held-eraser
  0x2A33FAA21CEB0DEBull,  // held-bread
  0x41D059C07195B52Bull,  // held-xlpick
  0x33D807DAEB043507ull,  // settings-sound
  0x482DE1E5DE84959Full,  // settings-music
  0xB1832AC475B9A3A3ull,  // settings-dist
  0x908EEA8DAE2202FFull,  // settings-turn
  0xC2677215B0CDA71Full,  // settings-diag
  0x69B82B3FB3213D03ull,  // settings-back
  0x1A45381715510747ull,  // settings-pictures
  0xD431D14F4B10F89Full,  // settings-own-music
  0xD5A1E6D449FD96D3ull,  // controls-touch
  0x6B8A94E8BDCC3F4Bull,  // kingdom-lava
  0x92207A58A8F28643ull,  // kingdom-ice
  0x6C5F9929012AFBB3ull,  // kingdom-cloud
  0x4821945ABA65F4DBull,  // kingdom-woods
};
constexpr int GOLDEN_N = (int)(sizeof(kGolden) / sizeof(kGolden[0]));
