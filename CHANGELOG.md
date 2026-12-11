# Changelog

## Dexter's World 0.1.0 (unreleased)

Card Craft 1.0.0 by REZOR, moved to a 3.5" 480x320 ST7796 screen on the
Cardputer ADV and renamed.

- Drawn at 240x160 and doubled exactly to the 480x320 panel.
- The panel transfer runs while the next frame is drawn, as far as free
  memory allows, and rows that did not change are not sent.
- The best night carries over from Card Craft on the same board.
- One build target. The Cardputer's own screen and the 2.4" ILI9341 builds
  stay in the card-craft-tft tree.
- Host tests draw every screen and compare it pixel for pixel.
- A browser version from the same sources: `python web/build.py` writes one
  page, `web/dist/index.html`, with keyboard and touch controls.
- Save game and Load game in the browser version. A run comes down as a
  `.dwsave` file and loads back with its world, player, pictures and settings.
  A file that is damaged, cut short or not a save is refused and the game in
  play is left as it was.
- Licensed under Apache 2.0. Card Craft's MIT notice is kept in
  LICENSE-CardCraft.
- No tool names a path on one machine: they read `local.env` (see
  `local.env.example`).
- The browser's sound no longer crackles: every note started and stopped at
  full level, a click each time. Tones now rise and fall over a few
  milliseconds. `web/test_sound.mjs` records the page and counts the clicks.
  A rarer click, a note asked for a moment late, is gone too: sounds are
  written 20 ms ahead of the clock.
- The big world's lands are each one solid piece, with mountain ridges on
  their borders, small lakes, and an ocean round the edge. The town gains a
  castle, villages and watch towers.
- Trees and buildings are drawn out to the draw distance, which defaults to
  360 in the browser.
- A saddled chicken to ride (Z): fast, a high jump, and flight by flapping
  on the wing beat. A boat for the water (Z in or beside it).
- The cloud kingdom over the lake's island: a gate course flown on the
  chicken, a point a gate.
- The Hamthrower spits its piglets from its mouth.
- Flight goes where the view points: forward with the view raised climbs.
- Two quick presses of SHIFT are ultra speed, four times the run.
- The browser's look keys are S and D.
- Draw distance: the browser's Settings row goes to 128 cells and the mod
  console's `dist` to 512. Past the loaded part of a big world the far land
  is drawn as bare ground. The board keeps 40 and 64.
- The creator and eraser guns reach 160 cells, four times as far.
- Flight goes four times as high, to 136.
- A world map on M: zoom, move and turn it, see how far the view reaches, set
  the draw distance on it, and teleport by zooming all the way in and
  pressing T. The world is shown once, with its edge marked.
- Fight mode, from the title: a side view, one against one, survival.
  Opponents come one after another, each stronger: Brawler, Ember (fire),
  Hamthrower (a pig that spits piglets), Frost (ice), Quaker (floor waves),
  and a Champion every sixth round. Punch, kick, sweep, jump kick, block,
  dash; fire blast (down, forward, punch), ice blast (down, back, punch),
  uppercut (down, down, punch), quake (down, down, kick) and a comet on a
  full power bar. Power-ups drop: heart, fire charm, ice charm, power star.
  The score is opponents beaten; the best is kept.
- A new game in the browser is the whole Globe world, 2240 cells round, with
  the town, its villagers and the shop beside the start. Nothing is seen
  twice at a long draw distance, and a block changed is changed in one place.
  The shop portal works from anywhere on the globe and brings you back.
  Medium and Large worlds get the town and shop too. The board keeps Small.
- The shop room has its own tune, an oom-pah, while you stand in it.
- The big world is one world with one of each land. A lake lies in its
  middle with a small island in it; three rivers leave the lake and wind out
  across the map. Round the lake is meadow, where you start. Past it, a
  quarter of the world each: the snow land north (frozen rivers, ice
  spikes, pines), the desert east (dunes, cacti, red mesas), the forest
  south, and the lava land west (dark basalt in terraces and spires, veins
  and pools of lava, glowing magma). No land comes twice, and their borders
  wander and break up into patches instead of running in lines.
- The Globe is four times the ground it was: 4480 cells a side.
- New blocks: water (waded through, slowly), basalt, magma and ice.
- Fight mode is the second row of the title, under Play.
- The world map marks the secret shop (a lilac Shop diamond, on the spot in
  front of its glyph where you dig in) and a placed shop portal (a blue
  Portal diamond). Off the screen, each waits on the edge on its side.
- Every new game starts on the same world (seed 292). The console's
  `newworld` still makes a random one.
- Walking is twice as fast, and running is 2.1 times the walk (was 1.6).
  Flying is as fast as before.

---

# Card Craft

## 1.0.0 — first public release

A first-person survival game for the M5Stack Cardputer. Mine a world made of
blocks, build something to hide in, and see how many nights you last.

- Mine and build anywhere. Every block can come out and go back somewhere else,
  so tunnels, shelves, roofs and holes are never refused.
- Craft from shapes. A pickaxe is a wide head over a handle, a sword is a blade
  over a handle. Start with nothing and work up through stone, iron and diamond.
- Survive the night. Zombies wind up before they swing, skeletons shoot from
  range, creepers take out whatever you just built. Torches keep ground clear.
- Sixteen cells of draw distance, day and night, music under the daylight, and
  a score counted in nights survived.

Runs on both the Cardputer and the Cardputer ADV from one build.

---

## Development

Everything below is the build history from before the first release. These
numbers were never published and are kept only for the record.

### 1.9.0

- Fewer mobs at night, and they spawn much further away, so they walk in out of
  the dark instead of appearing at the edge of what you can see.

### 1.8.1

- Music under the daylight. Night stays quiet, because the mobs are the sound.
- Fog is clearer up close and fully closed at the far end.
- Planks cost two logs and pay four.

### 1.8.0

- New key layout: the left hand acts, the right hand moves.
- Jump, which goes up and forward from one press.
- Recipes are shapes you lay out in the grid, not just piles of material.
- A recipe book you can browse and load a recipe straight from.
- Blocks are drawn as their real art on the hotbar and in the crafting card.

### 1.7.0

- You can see what you are holding: the pickaxe, the sword and your empty hand
  are drawn in first person and swing when you use them.
- Each tier has its own metal colour.
- A dropped tool looks like that tool instead of a grey box.

### 1.6.0

- Mine and build anywhere. Any block can come out or go back, so tunnels,
  shelves and holes are never refused.
- The view stays where you point it.

### 1.5.0

- Block textures.
- Mining takes the block you are aiming at, and building puts one against the
  face you are aiming at — so you can dig into a wall and build outward.
- Digging down finds dirt, then stone, then ore.
- You can walk on and under what you build.

### 1.4.1

- Zombies wind up before they hit, so a blow can be read and stepped out of.

### 1.4.0

- Real sounds for mining, building, fighting and every mob, with a SOUND
  setting on the pause card.

### 1.3.0

- Night is dark but readable, and torches light the ground around them.
- Look up and down.
- The block under the crosshair is outlined and cracks as you mine it.
- Hand-drawn mob sprites, and particles when something breaks or bleeds.

### 1.2.2

- Fixes.

### 1.2.1

- Mob behaviour pass.

### 1.2.0

- Overhangs: roofs, bridges, arches and cave mouths.
- Crafting, an inventory, torches, lava and biomes.
- The renderer uses both cores.

### 1.1.0

- Mobs, with pathing that follows you through the world.
- Control pass.

### 1.0.0

- First release: a 96x96 block world, mining and building, day and night, and
  a score counted in nights survived.
