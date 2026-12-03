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

// Re-recorded 2026-12-03 for Neo Tokyo (v4 job B): the town is a block of
// dark glass towers with neon bands and signs round a paved yard, and the
// villagers are company men. Every scene with the world in it changed; each
// was checked by eye first (DW_DUMP).

static const uint64_t kGolden[] = {
  0xC39C9C6105FD109Full,  // spawn
  0xAF717D63AE79D2A7ull,  // walk
  0xF213D7AED44D032Full,  // mine
  0x29E9755A2655A637ull,  // sky
  0x5ACCF013B86E0B5Bull,  // night
  0xB2A60086A1E15F73ull,  // dusk
  0x8E7143927B77F3F3ull,  // bridge
  0x54982C64E1B1C583ull,  // sword
  0x7F15FFA515C44353ull,  // hurt
  0xA4C1EE76DD615E0Bull,  // drops
  0xB34873FC5EBDF0CBull,  // title
  0x6CAF1C7B896F700Bull,  // craft
  0x5C0E4AC0D2B9D3AFull,  // recipes
  0x669A111FC33C625Full,  // pause
  0x45B8E1D0DC21B163ull,  // controls
  0x0ABF88FD01C2C8EBull,  // dead
  0x1350B64C1E6BA4EFull,  // goods
  0xACA415E3D94E7CE3ull,  // hud-hurt
  0x3EEC8495C0BF1F53ull,  // hud-chat
  0x007BAE329E73760Bull,  // hud-toast
  0xEB8F1F8AFEFD7253ull,  // hud-diag
  0x56D40C68BF914D6Bull,  // hud-quest
  0xE1408D7898D4A1C3ull,  // hud-compass
  0xF47C1BF26C7CA69Full,  // hud-console
  0x92506695EC393DB7ull,  // console
  0x4F2CD04F8B8AFD9Full,  // console-new
  0x4F3FDFA0D738F4AFull,  // boot
  0xDBF3256CEEBE835Bull,  // loading
  0xC86D47B5E82DD8BFull,  // credits
  0xFA41FD4FCDAB6D5Full,  // held-pick
  0xD5FC1C772B26C9EFull,  // held-block
  0x5BA5A8C7BB719383ull,  // held-torch
  0x2790D3358700C8EFull,  // held-creator
  0x424F89C64D21017Bull,  // held-eraser
  0x2A4753A15D285C9Bull,  // held-bread
  0x85EE52E6657FA71Bull,  // held-xlpick
  0xE7346BD3DD05177Full,  // settings-sound
  0x7FAC6463B45178B7ull,  // settings-music
  0x06C983657D7CD2ABull,  // settings-dist
  0x7F5D8AF2E20475C7ull,  // settings-turn
  0x1787D3C72164CF17ull,  // settings-diag
  0xEF2C774B89D471CBull,  // settings-back
  0x62FDDF3AD9463D63ull,  // settings-pictures
  0x5B0131D9A3C2272Bull,  // settings-own-music
  0xD5A1E6D449FD96D3ull,  // controls-touch
};
constexpr int GOLDEN_N = (int)(sizeof(kGolden) / sizeof(kGolden[0]));
