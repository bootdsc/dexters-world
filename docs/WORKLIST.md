# Dexter's World work list

Ordered 2026-11-27. Done items stay, marked done, so the order reads as a log.
The mod designer's requests came as a written list; section C restates
them, his numbers kept as he gave them.

## A. Speed on the Cardputer

The board is not here (the owner, 2026-11-27): this section is software only
until it is back. Measure drawing on the PC host and in the browser, check
output in the host render tests, and flash nothing.

Why it is slow: the 3.5" frame is 307,200 bytes, 61.4 ms on the wire at
40 MHz. Card Craft on the Cardputer's own screen sent 64,800 bytes at 80 MHz
(6.5 ms) while it drew the next frame. The 3.5" build has room for one
framebuffer only, so it draws, then waits out the whole 61.4 ms. 11 fps is
about 91 ms a frame, so drawing is about 30 ms of it (estimate, never
measured on the board). StarGunner's CrowPanel frame is 27,200 bytes, one bit
a pixel, about 11 times less to send, and it draws line art, not textured
walls.

1. Flash `dexter-dev` and read the telemetry: drawing per stage, wire, wait.
   Every later choice in this section comes from those numbers.
2. Alternate lines: each frame sends every other pair of panel rows, halving
   the wire to about 30.7 ms. Behind a switch, since fast turns show a fine
   comb. Jet's 60 fps ESP32-S3 demo uses the same idea.
   Done 2026-11-27 on the host: -D DW_ALT_LINES=1 or 'a' in the dev build.
   Walking goes from 61.4 to 30.7 ms on the wire; tested for pixel exactness
   at every tail layout. Not seen on the board.
3. 12-bit color (COLMOD 0x03): a quarter less on the wire. Unverified that
   this ST7796 takes it over SPI; it would band the fog. Behind a switch.
   Done 2026-11-27 on the host: -D DW_COLOR12=1 or 'o' in the dev build,
   dithered 2x2 to soften the banding. Walking 46.1 ms, both switches 23.0 ms.
   Whether the panel takes it stays unverified until the board is back.
4. Drawing cuts, from what step 1 shows is biggest.
   Measured 2026-11-27 on the PC host and in the browser (NOTES.md, the
   frame and the wire): the world pass is about 90% of drawing, and walking
   the grid is 69% of that. No cut made yet: which one waits for step 1's
   numbers from the board. Found on the way: the block tint hash overflowed
   a signed int (undefined behavior); fixed, same picture.

## B. The browser version

1. Done 2026-11-27: `python web/build.py` writes `web/dist/index.html`, one
   self-contained page from the same sources, with keyboard, touch buttons
   for iPad, hotbar taps and sound. `node web/test_web.mjs` drives it
   headless. Nothing is kept between visits (no browser storage).
2. Hosting: GitHub Pages or GitLab Pages, static files only. Needs the
   owner's yes, a repo, and the public-text checks first.
3. Later: a sharper picture in the browser than the board's 240x160.
   Done 2026-11-27: the browser draws 480x320, the same view at twice the
   pixels (raycast.h VIEW_SCALE, set to 2 by web/build.py). The HUD keeps
   its 240x160 layout and the primitives scale it, so the board build is
   unchanged (its goldens still match). A frame costs about 1.2 ms in the
   headless test page, against 0.6 ms before.

## C. The points mod (one code base, so both versions get it)

Shop prices in points, in his order:

| Item | Points | What it does, his words condensed |
|---|---|---|
| XL pickaxe | 5 | breaking a block also breaks 4 around it |
| Super pickaxe | 50 | each block broken explodes a 10 block radius around you |
| Fishing rod pickaxe | 150 | tap a block to hook it, tap again: 15 block radius blast, then 3 more blasts in front |
| XL TNT pickaxe | 400 | each block broken sends 4 TNT ahead, 20 block radius blasts |
| Ultra pickaxe | 600 | each block broken fires a beam, 75 block radius blast where it hits |
| Mega dynamite | 1200 | thrown, 20 block radius, then 4 more ahead at 30; infinite, 2 s cooldown |
| Our items | between | his "you can make all the other items" |
| Last item | top | destroys every block in the world |

Nothing he owns ever hurts or pushes the player. Every block destroyed by any
of them scores.

1. Points: one per block broken, shown on the HUD.
2. Shop spawner: in the inventory from the start; placing it opens a portal;
   walking in goes to a shop room with items on stands and price tags below.
3. The four pickaxes, then the fishing rod and the mega dynamite. The blast
   code is shared, so the first explosion item builds most of the rest.
4. The items between, then the last one: every block gone, invisible blocks
   hold the player up on a flat grid, a sign reads "You have destroyed the
   Minecraft world." with a green RESTART button that resets everything
   except the seed.
5. Start in a village; villagers say lines in an on-screen chat.

Done 2026-11-27, items 1 to 5, in both versions, tested on the PC host, in
the host render tests and headless in the browser; not seen on the board
(it is away). Between his items and the last one are ours: a meteor and a
black hole. The village: a run opens on a village pad with four villagers,
one a few steps ahead who says "WELCOME TO THE VILLAGE!" a second in; walk
up to any of them for a line. Lines show under the points, newest at the
bottom, three at most, each for 6 s. A talking villager has a speech bubble
over his hat, or beside his head when he stands so close his hat is up in
the text. They wander near home, step aside rather than push, and take no
damage. The world ender takes them with everything else; RESTART brings them
back. The points line now sits on a dark backing so a bubble or bright sky
behind it never hides the number.

## E. The owner's extras (asked 2026-11-27, not started, waiting on a yes and a place in the order)

1. Picture frames: a frame item placed on a block face; the renderer draws a
   picked JPEG or PNG on that face instead of the texture. Objects on faces,
   not a block type (B_COUNT is full at 16). At 240x160 a framed picture a few
   steps away is about 20 to 40 pixels wide.
2. Own music: pick several MP3s (iPad Safari picks files, not folders),
   shuffle through them, game sounds stay, the game's own day music goes off.
3. Browser first. The page keeps nothing between visits, so picks are lost
   on reload unless built into the page. On the board: the 3.5" board's
   microSD slot has SD_CS unwired, the ADV has no PSRAM, and MP3 decoding
   takes CPU from the renderer's two cores. Board side waits for the board.

## D. Polish

After A's numbers are in: whatever the play test shows is worst.

## F. The rebuild (2026-12-01)

The owner's order, 2026-12-01 00:11: rewrite the game for the Cardputer ADV to a far higher standard,
in 3 hours: better resolution, farther draw distance, more detail, at least 24 fps on the board, a new
UI, loading screen and credits, original characters and items, a mod console, more depth, and a full
bug hunt. Done in one session with parallel engineers. The board was away, so nothing here has run on
it.

1. Picture model: one logical canvas of 480x320 on every build. The board stores every other column
   and draws interlaced fields of 160 rows: twice the old vertical resolution, half the wire per frame
   (153,600 bytes, 30.7 ms at 40 MHz), in the same 76.8 KB of RAM. A fast turn combs at the field
   rate.
2. Picture quality: smooth light and fog shaded per span from one ramp, with no dither; far texels
   fade to each face's mean color between 4 and 20 cells; the fog follows the draw distance; a
   dithered sky gradient; 2x2 stars. The shade tables went from 21.5 KB to about 1 KB, so .bss fell
   from 187.4 KB to about 167 KB before the UI merge.
3. Draw distance: 28 cells on the host and in the browser (was 16). The board starts at 17 and a
   frame-time governor holds the frame at 41.7 ms or less: an 8-frame mean over 40.5 ms drops a
   cell (floor 10), 16 frames under 35 ms add half a cell (ceiling 28), and the fog moves at most a
   quarter cell a frame. The console's dist command holds it; dist auto hands it back.
4. Art: original characters (Mirewalker, Puffcap, Birchling, the farmer villager) at 32x48 texels,
   shaded from above-left with no black outline; a new hand and tools; rebuilt textures; icons for
   apple, bread, bed and compass, on the ground, on the bar and in the hand; a title logo; a 5x14
   font with lowercase.
5. Game: named villagers (Bram, Ola, Pip, Wren) with an ordered intro and topics, 12 villager
   quests, food, a bed, a compass, milestones, 12 runtime tunables, a soak test (16 seeds, 144,000
   ticks) and a sanitizer run; a jump that fell through the world is fixed.
6. UI: boot, loading (bar and one tip, redrawn at most every 100 ms), title, controls, credits,
   pause with Diagnostics, death, craft, recipes and shop cards, all in sentence case from
   docs/UI_SPEC.md. HUD: hotbar, hearts while hurt, coin points, chat with wrapped lines, toasts for
   milestones, a quest tracker, a compass bearing home, and the diagnostics plate (fps, draw, wire,
   field, tail, heap, dist).
7. Mod console: T opens it over play and freezes the game. 17 commands (help lists them), Tab
   completion, history, a caret that moves. On the board it reads the keyboard matrix itself, so
   Shift and Fn work; that path is written from the library source and unverified.
8. Bug hunt: two rounds of finders by dimension, each finding checked by a skeptic before a fix,
   each fix with a test that failed first where a host test could show it. Round 1: 23 confirmed,
   all fixed (13 in the game and world, 10 in the renderer, dev tools and board layer). Round 2,
   on the merged game: 36 confirmed, 27 fixed (among them a frozen world that kept shaking behind
   the cards, the console's newworld skipping the loading screen, the governor learning from
   loading and menu frames, the bed's respawn never used, console tunables leaking into later runs,
   browser typing and touch fixes, sun and moon over far hills). Left open, in order of what shows on the glass:
   - A mob in the cell just behind a one-block wall can draw over the wall (occlusion buckets are
     2.33 cells wide since the distance went to 28). Denser near buckets were tried and hid drops
     behind their own floor cell, so they were taken out; the walk has to record each bucket
     before the cell that crosses its edge.
   - Torch-lit cells are never fully fogged, so they pop at the far stop.
   - The controls card on touch screens lists keyboard keys. The pause card's Console row on touch
     is settled: the Mod menu row replaces the CMD button (the owner, 2026-12-02 21:10, G8).
   - The credit line is 464 px against the spec's 456 (8 px margins; the text is fixed).
   - Static screens redraw at frame rate; the world stops while the console is open (the spec
     says it runs); the diagnostics wire row shows how long present() blocked.
   - The world-ender sign and one shop name differ from the mod designer's words (section C): his
     wording names another game, which is the owner's call for a public page.

Not possible on this board, said once:
- 24 fps with every full 16-bit frame on the wire: 307,200 bytes is 61.4 ms at the 40 MHz ceiling.
  Fields halve it.
- Half-size blocks: the world grid already takes about 90 KB of the 320 KB; four times that does not
  fit without PSRAM. Detail came from resolution, shading, textures and art instead.

Waiting for the board: fps and the governor's settled draw distance, the keyboard's typed text for
the console, holding Shift over a game key, 12-bit color, the per-row panel windows, the backlight
coming on over black, and how the field comb looks on the glass.

## G. Running list (started 2026-12-02)

The owner's items to add and adjust, collected while he plays on the ADV and on the PC
(`play-pc.cmd` opens the browser build). Newest last; done items stay, marked done.
Items are worked in grouped jobs, one version per job, not one at a time (the owner,
2026-12-02).

1. Touch controls on the board (2026-12-02). On the ADV, touch does nothing and no ghost
   outline of the buttons shows on the HUD. Cause: board touch was never built. The touch pad
   exists only in the browser build (web/shell.html), and the panel's touch lines (CTP_SDA,
   CTP_SCL, CTP_RST, CTP_INT) are unwired (docs/HARDWARE.md). Needs:
   - Wiring: CTP_SDA and CTP_SCL to an I2C bus, CTP_RST to a free pin; CTP_INT is optional (the
     firmware can poll once a frame). Candidate bus: the Grove port (G2 SDA, G1 SCL, 10k pull-ups
     to 3.3 V on the ADV, schematic page 1), which keeps the keyboard's bus (G8, G9) clear. The pin
     for CTP_RST and whether the touch module has its own pull-ups are not checked yet.
   - Firmware: find the controller at boot (FT6336U per lcdwiki, I2C 0x38, unverified on this
     unit); draw the ghost outline buttons only when it answers; feed taps into the same buttons
     as the browser pad; show touch on the diagnostics plate and in telemetry; check the tap
     orientation on the glass (rotation 7, SS clear).

Job 1, version 2 (asked 2026-12-02 20:0x; done 2026-12-02 20:5x, host and browser verified,
flashed to the ADV 21:0x and measured, 21 to 25 fps):

2. Done. Draw distance longer. The governor aims for an average of 20 fps with 15 fps as the
   floor, trading frames for distance (it held 24 fps at distance 10). Now distance 10 to 40,
   starting at 17: down 1 when 8 frames average over 50 ms, down 2 after 3 frames over 62.5 ms,
   up 0.5 after 16 frames under 45 ms.
3. Done. World and items look 3D instead of plain cubes, the way the villagers were improved.
   The world stays a block grid; block faces carry relief lit from the top left, and held and
   dropped blocks are modeled 16x16 items like the goods.
4. Done. The arm and the item it holds line up: each item is placed by its grip texel, and the
   fist is drawn over the handle.
5. Done. Flying mode (F on and off, Space up, Z down, feet up to 34) and long range building:
   the creation gun (slot 8) places the picked block and the eraser gun (slot 9) removes one, 40
   cells away, six shots a second while held, with a beam. Gun building is free and earns no
   points.
6. Done. Quick cycling of asset types: 1 to 0 pick a slot (0 is the shop); minus and plus (the
   = key) step the bar, or the creation gun's block while it is held.
7. Done. Shift run (asked 2026-12-02 20:0x): hold Shift to run, 1.6 times the walk, on the
   ground and in flight.

Job 2, version 3 (asked 2026-12-02 21:10, "pause and mod menu and access to settings menu. go
for everything else on the lists"):

8. Pause card: Resume, Settings, Mod menu (opens the console), Controls, New world, Quit. The
   touch pad's CMD button goes; the Mod menu row replaces it.
9. Settings card: Sound, Music, Draw distance (Auto or fixed), Turn speed, Diagnostics (dev),
   and in the browser Your pictures and Your music. The board keeps the values in Preferences.
10. More draw distance on the board: a cheaper world pass, the governor settling near a 20 fps
    mean with 15 fps as the floor.
11. The open bugs from F8 and the version 2 leftovers: a mob over a one-block wall, torch-lit
    cells popping at the fog edge, a drop through a low wall, static screens redrawing, the
    credit line width, the diagnostics wire row label, the controls card on touch, wood's top
    face, recipe swatches, the hand behind the bar on the sword's strongest swing.
12. The owner's extras: his own pictures in the picture frames and his own music, browser only.
13. Board touch firmware ahead of the wiring (item 1): found at boot, ghost outlines only when
    it answers, taps into the same buttons as the browser pad.
14. Hosting the browser version: prepared, published only on the owner's yes (which host, and
    the mod designer's wording that names another game). Done 2026-12-08: GitHub Pages from
    this repo's gh-pages branch, with Save game and Load game so a run can be picked up again.
15. Done in the tree, not yet on the board. The walk-through glitch: the player walked forward
    through blocks, then stuck in a wall. Airborne bodies passed head-height blocks, the head
    bonk tested only the center cell, a wedged body never escaped, and a board key could stick
    after a lost release. The "skeleton inside a block" was a Birchling's dark eyes and sparkle
    reading as a skull; recolored.

Job 3, version 4 (asked 2026-12-02 21:23; design in docs/DESIGN-v4.md):

16. Size options after Create new world: Small (today's 96), larger presets, and a globe that
    takes about 12 minutes to walk around (2240 cells at the walk speed), wrapping east to west.
17. A keep-walking mod, to let the player walk the globe hands free and time the lap.
18. Randomize villages or the whole world, built from one curated list of missions and places
    rather than left to chance.
19. Company men in place of villagers, and a cyberpunk Neo Tokyo in place of the village.
20. The secret shop becomes a room, reached only through a portal or by digging in the right
    spot: under certain shops, whose secret glyphs show where to dig.
    Done 2026-12-03 (job C, merged): the glyph is on the noodle stall's post; not flashed.
21. 15 or more popular Minecraft mods adapted (docs/research-v4-mods-juice.md lists 20), and
    Juice World's wacky elements, kid safe with violence at a minimum.

Job 4, live changes on the PC (asked 2026-12-02 21:38): the owner names a mod or change and it
goes into the running browser build live, or as close as possible. Each item gets under 20
minutes; anything longer goes on the not-done list. play-live.cmd opens the live page.

Later (asked 2026-12-02 21:50, not in a version yet):

22. Trees fall: mining the base of a tree breaks it apart, and the pieces lie on the ground to
    collect for wood and possibly fruit.
    Done in code 2026-12-03, not flashed: cutting any trunk block of a capped tree brings
    down every log above it and the crown; wood lands in up to 3 piles away from the
    player, leaves in one, apples by the usual roll (src/game_fell.inl). Capless stacks
    mine one block at a time as before.
23. Outside a city, villages keep the village look; Neo Tokyo is the city.
24. Climate kingdoms by location on the world: a lava kingdom, an ice kingdom, a cloud kingdom
    and others.
    Done in code 2026-12-03, not flashed: Medium, Large and Globe worlds are cut into zones of
    about 128 cells, and a zone may hold one round kingdom with a wobbly edge, never near the
    spawn. Lava: bare stone, lava pools on the flats, snags and spires, nothing green. Ice: snow
    to the peaks, low drifts, sparse pines. Cloud: snow banks floating at 11 to 15 above
    ground. Giant Woods: flat floor, dense trees 3 taller. Crossing in says which kingdom in
    the chat. Small has none. Four render scenes (kingdom-*) pin the look.
25. ADV controls (asked 2026-12-03): E looks up and S looks down, which reads wrong, and the
    space key sits next to the right arrow on the ADV, so the layout is hard to use. Rework the
    ADV key map for the keyboard as it lies under the hands.
    Done in code 2026-12-03, not flashed: R raises the view and D lowers it (R above D under
    the index finger), S jumps under the left middle finger, SPACE still jumps for the right
    thumb, E is free. W, A, Q, F, Z and Shift are unchanged.
