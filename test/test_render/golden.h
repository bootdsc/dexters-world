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

static const uint64_t kGolden[] = {
  0x5A9591FCD392EC7Bull,  // spawn
  0xBF0B452403D91D27ull,  // walk
  0x7D5259F439BF1083ull,  // mine
  0x32DE4ECCC0294EB3ull,  // sky
  0xD0708C1EA23D3023ull,  // night
  0x1EB3BF6369F3039Full,  // dusk
  0xF49B974AA86DC5E3ull,  // bridge
  0x21B4A21788DBF3B7ull,  // sword
  0xBD09F04A0EB1046Bull,  // hurt
  0x72BC1579573140CFull,  // drops
  0xB34873FC5EBDF0CBull,  // title
  0x8C22C91A82631BE7ull,  // craft
  0xBC08FB09FA6A782Full,  // recipes
  0x585ECADBCD4F6A2Full,  // pause
  0xF2D0B97BC228A603ull,  // controls
  0x9B96366D4754DDCFull,  // dead
  0xDB464B1EEBA0EFA3ull,  // goods
  0x8D3447A07DBF411Full,  // hud-hurt
  0x76F01F2D57830483ull,  // hud-chat
  0x92A7A1FD4197F9F7ull,  // hud-toast
  0xE0C35167F6EE591Full,  // hud-diag
  0x0CDDD0BCA437A257ull,  // hud-quest
  0xB1496A1CF81C7BC7ull,  // hud-compass
  0x2B4DF8BADE17FD7Bull,  // hud-console
  0x142ECC90B00D4E1Full,  // console
  0x6F33D5033E30F817ull,  // console-new
  0x4F3FDFA0D738F4AFull,  // boot
  0xDBF3256CEEBE835Bull,  // loading
  0xC86D47B5E82DD8BFull,  // credits
  0xD77EA5EA9D8DCCDFull,  // held-pick
  0xE23F6AEDCC0F55FBull,  // held-block
  0xB8390D2B7D5926A7ull,  // held-torch
  0x0489162111C96407ull,  // held-creator
  0xB1F99728EB46EC57ull,  // held-eraser
  0x40CE076211E209AFull,  // held-bread
  0xCE03054DB1C9AE2Bull,  // held-xlpick
  0xD4CCCEC3EA5C677Full,  // settings-sound
  0x9A9BD2DC9541C717ull,  // settings-music
  0x3D898AC53F06CF9Bull,  // settings-dist
  0x5BA1D17EC7B27107ull,  // settings-turn
  0x86A949C44DC76537ull,  // settings-diag
  0xE845FE48DF9491FBull,  // settings-back
  0x1C30668691F65DAFull,  // settings-pictures
  0xA4BE65336CA248B7ull,  // settings-own-music
  0xD5A1E6D449FD96D3ull,  // controls-touch
};
constexpr int GOLDEN_N = (int)(sizeof(kGolden) / sizeof(kGolden[0]));
