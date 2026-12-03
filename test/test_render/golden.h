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

static const uint64_t kGolden[] = {
  0xDD3F0FE22DE1FC03ull,  // spawn
  0x9AFEF3F5CD059697ull,  // walk
  0x7C7F2BDDBC02615Full,  // mine
  0xA831AC69A3260C33ull,  // sky
  0x2F55C5FA00E05573ull,  // night
  0x1B244FC5940DDDBBull,  // dusk
  0x05C461C3790FAF0Bull,  // bridge
  0x7022E37929A45FEFull,  // sword
  0xD0BFE786977A8607ull,  // hurt
  0x00ABACA4E5C37257ull,  // drops
  0xB34873FC5EBDF0CBull,  // title
  0xC84B29203FCABBEFull,  // craft
  0x2557F307CC892C9Full,  // recipes
  0x3FB152A72FA864EBull,  // pause
  0x45B8E1D0DC21B163ull,  // controls
  0x9EF03F61BB5C2F73ull,  // dead
  0x40CFC3DB7C4D174Bull,  // goods
  0x5693E4B8535C3137ull,  // hud-hurt
  0x7992220FCA1614E7ull,  // hud-chat
  0x4C539C95ECD68897ull,  // hud-toast
  0x1CAE3926D8F52053ull,  // hud-diag
  0xF23D3BDBF494FE13ull,  // hud-quest
  0x33186ABFC3AB116Full,  // hud-compass
  0xA138494C24832B93ull,  // hud-console
  0xC236017AABB1ED4Full,  // console
  0x15E92E38A8D289CFull,  // console-new
  0x4F3FDFA0D738F4AFull,  // boot
  0xDBF3256CEEBE835Bull,  // loading
  0xC86D47B5E82DD8BFull,  // credits
  0x5A7B7711785734CBull,  // held-pick
  0x08E6A3F19F5510FFull,  // held-block
  0x3FA0C06C8F5EA577ull,  // held-torch
  0x7E8DEC496CD2AA0Bull,  // held-creator
  0x03171ABF8867B697ull,  // held-eraser
  0xF592BC6A53D2DE53ull,  // held-bread
  0x9928DAD1FA141B57ull,  // held-xlpick
  0xED6601532B73B45Bull,  // settings-sound
  0x74C30764F968D7C3ull,  // settings-music
  0x47F307D618AEFBB7ull,  // settings-dist
  0xBC1D6935ADF47B43ull,  // settings-turn
  0x1EFA05B846810883ull,  // settings-diag
  0xE613608333DDC907ull,  // settings-back
  0x8D7A4CEAE714A2D3ull,  // settings-pictures
  0x31F6F923F745AF3Bull,  // settings-own-music
  0xD5A1E6D449FD96D3ull,  // controls-touch
};
constexpr int GOLDEN_N = (int)(sizeof(kGolden) / sizeof(kGolden[0]));
