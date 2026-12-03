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

static const uint64_t kGolden[] = {
  0xA7BAB6DF0D53B08Full,  // spawn
  0xBF0B452403D91D27ull,  // walk
  0x164664945DDB82A7ull,  // mine
  0x32DE4ECCC0294EB3ull,  // sky
  0xE6D5F8D31B0C4187ull,  // night
  0xD0C5C9E5A977889Full,  // dusk
  0xEA4230F2DD1250ABull,  // bridge
  0x2E331402CE9C432Full,  // sword
  0xCBC2AC4290A594F7ull,  // hurt
  0xDA2D2B67E6319F93ull,  // drops
  0xB34873FC5EBDF0CBull,  // title
  0x8C22C91A82631BE7ull,  // craft
  0x018B5D24A0B97107ull,  // recipes
  0x7BEF713CFEB9D4FBull,  // pause
  0x5F62E15D931C22C3ull,  // controls
  0x9B96366D4754DDCFull,  // dead
  0x3F6E44743F182D37ull,  // goods
  0x3D45E7FFA24DA7D3ull,  // hud-hurt
  0x1DE376D32EFA1DF7ull,  // hud-chat
  0x75A01874AE77C963ull,  // hud-toast
  0x14AD1C61F14E24F7ull,  // hud-diag
  0x6BF63AF05DD1317Bull,  // hud-quest
  0xB1496A1CF81C7BC7ull,  // hud-compass
  0xF0D819FF9FC0765Bull,  // hud-console
  0xB2546E5BF70DF297ull,  // console
  0xDE3D7B95138B5B7Full,  // console-new
  0x4F3FDFA0D738F4AFull,  // boot
  0xDBF3256CEEBE835Bull,  // loading
  0x45EE9585C00C1ABFull,  // credits
  0xB0B53ACBFF4287C3ull,  // held-pick
  0xBA06608E20A9C7AFull,  // held-block
  0xAFD97889ABCBE33Bull,  // held-torch
  0xAA5A727FEE83710Bull,  // held-creator
  0xC7857B29E5140433ull,  // held-eraser
  0x6F6780803E626173ull,  // held-bread
  0xE69575BC55D7389Full,  // held-xlpick
};
constexpr int GOLDEN_N = (int)(sizeof(kGolden) / sizeof(kGolden[0]));
