# Version 4 design

From the owner's 2026-12-02 21:23 and 21:50 messages. Research behind the mod
and Juice picks: docs/research-v4-mods-juice.md. Built in jobs that can run
side by side; each job lists the files it owns.

## Where version 3 stands

- The world is one 96 x 96 grid generated whole at the start
  (world.cpp generate, world::W and H). The board is a StampS3 with no PSRAM and
  about 40 KB free after the framebuffers, so a bigger grid cannot be stored.
- One village, three villagers, each with a chain of 3 quests (QK_GATHER, MINE,
  PLACE, DEFEAT, SURVIVE). Which quests come up is random per seed.
- The secret shop is a screen behind a portal from the shop spawner item.

## 1. World sizes and the globe (job A: world.cpp, world.h, game.cpp moves)

Create new world gets a size card before the seed:

| Size | Cells across | Walk across at 3.1 cells/s |
|---|---|---|
| Small (today) | 96 | 31 s |
| Medium | 256 | 83 s |
| Large | 640 | 3.4 min |
| Globe | 2240, wraps both ways | 12.0 min around |

Small keeps today's stored grid, so the known-good world stays as it is.

Medium and up are generated on demand, never stored whole:
- Terrain, ore, trees and biomes are pure functions of (seed, x, y). The
  stored grid becomes a 96 x 96 window cache around the player.
- Floating origin: when the player is 8 cells from the window's center it
  shifts by 8 cells and regenerates one 8-cell strip. Positions inside the
  game stay window-relative, so the renderer and physics are unchanged.
- The globe wraps x and y modulo 2240. Wrapped generation means the noise is
  sampled on a torus (two angles), so there is no seam.
- Structures are placed per 64 x 64 region from a hash of (seed, region), so
  any region can be built again the same way when the window comes back to it.
- Edits (mined, placed, lava quenched) go into a sparse edit store keyed by
  cell: a fixed 2048-entry open hash table, 8 bytes an entry (16 KB). Full means
  the oldest edits far from the player are dropped, with a HUD line once.
  The browser gets 64K entries.
- Mobs and villagers outside the window are frozen and rebuilt from their
  region when it comes back.

Climates by place (the later list, designed for now, built later): a biome map
at region scale with named kingdoms (lava, ice, cloud). Version 4 adds only the
hook: biomeAt reads the region map.

## 2. Keep walking mod (job A)

Console line and Mod menu row: keepwalk. The player walks straight on at walk
speed, steps up and jumps single blocks, turns 90 degrees at a wall it cannot
climb and turns back when clear. Any movement key stops it. A lap timer on the
HUD shows time and cells since it started and on the globe says "lap" when the
start column comes round again. This is the owner's check of the 12-minute
globe.

## 3. Neo Tokyo and the company men (job B: world.cpp structures, sprites, game_life.inl)

- The village becomes Neo Tokyo: a block of towers (dark glass, neon trim lit
  as torches, block signs), a yard and a station. Neon colors also differ in
  lightness, as hue carries no meaning alone here.
- Villagers become company men: suit, tie, briefcase, ID badge. Same AI, same
  quest chain. The boss of the block is the CEO, who gives the big missions.
- Outside the city, villages keep the village look and villagers (owner
  21:50). On Small the one village is Neo Tokyo; on bigger sizes Neo Tokyo is
  at the start and plain villages are spread by region.

## 4. The mission list (job B: content/missions.h, game.cpp quests)

One written list replaces the random chain. Each mission: who gives it, the
text, the goal (existing quest kinds plus GO_TO a place and BRING an item to a
person), the reward. A world plays the list in order; the seed still shapes the
land. First draft, 18 missions in three acts:

1. Act 1, new hire: gather 8 wood; build a desk (place 4 planks); light the
   lobby (place 4 torches); mine 6 stone for the server room; survive one
   night; find the hidden glyph under the noodle shop.
2. Act 2, the quota: bring 3 iron to the CEO; fix the station bridge (place 10
   blocks at a marked spot); scare off 3 night creatures; deliver a briefcase
   to the village outside the city; plant and water 4 crops; ride the lift to
   the tower roof.
3. Act 3, the secret: dig to the secret shop room; buy the first juice; light
   a waystone; walk to the far tower; find the plywood sky's edge (globe:
   walk all the way round); the CEO's party (bring a cake).

A random mode stays behind a world option for later, off by default.

## 5. The secret shop room (job C: world.cpp, game.cpp, ui.cpp shop)

- A real room under the world: a 7 x 7 cell chamber at depth, walls of glow
  block, the shopkeeper as a sprite, the goods on stands. Walking up to a
  stand and pressing use buys it; the shop screen goes to _retired.
- Two ways in: the shop spawner's portal (as today, now landing in the room)
  and digging. Some shops in Neo Tokyo carry a secret glyph on their wall; the
  glyph's cell has a shaft under it two blocks down that opens onto the room's
  stair. On bigger sizes each region with a glyph shop has its own room.
- A way out: a portal pad in the room back to where you came in.

## 6. Juice and mod items (job D: game.h items, game_mod.inl, shop.h)

Picked from the research for the first pass, all non-violent:
- Juice bottles: Speed, Jump, Glow, Big, Tiny (Pehkui), Bouncy (on a block).
- Grappling Plunger (also covers Grappling Hook Mod).
- Bubble Wand and Rubber Ball Cannon: push and bounce, no damage.
- Watering Pail: crops grow faster.
- Waystones: light once, warp between lit ones.
- Nature's Compass: the compass points at a picked place.
- Minimap in Settings (Xaero's): 32 x 32 corner map, off by default.
- Hats to collect and wear; a Pet Rock that follows.
- Effortless Building: the creation gun gets line and wall modes.
Later: Carry On, furniture props, a hover craft, seasons, ParCool moves,
a camera, belts.

## 7. Later list (owner 21:50, not in version 4)

- Felling: mining a tree's base block drops the trunk and leaves as items on
  the ground, sometimes fruit.
- Climate kingdoms by place: lava, ice, cloud and more.
- Pictures on block faces and own music on the board.

## Order and checks

Jobs A, B, C and D touch separate files except game.cpp; each job keeps its
game.cpp changes in its own .inl where it can, and the merge goes through
git merge-file against a base copy as in version 3. Every job adds host tests,
re-records goldens only after a by-eye check, and keeps the board's frame
budget: the window cache regeneration is at most one 8-cell strip a frame.
