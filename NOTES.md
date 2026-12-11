# Dexter's World notes

Working notes for whoever picks this up next. Started 2026-11-14 as a copy of
the card-craft-tft tree (Card Craft 1.0.0 by REZOR, MIT, on the 3.5" panel),
which stays frozen as the known-good build.

Own repo since 2026-12-02 21:5x: https://github.com/bootdsc/dexters-world,
branch main, identity set per repo (noreply), core.autocrlf false so files
keep their line endings. One repo for everything (the owner, 2026-12-08): the
source on main, the browser build on the gh-pages branch, served at
https://bootdsc.github.io/dexters-world/. License Apache 2.0 since 2026-12-08
(LICENSE, NOTICE); Card Craft's MIT notice is kept in LICENSE-CardCraft.

No tool names a path on one machine (2026-12-08). Where the browser,
Emscripten, the PlatformIO core, the host compiler, node and the temp folder
are is in local.env at the project root (gitignored; local.env.example lists
the keys; a variable in the environment wins). tools/localenv.py reads it for
the Python tools, tools/local.mjs for the Node scripts, and tools\pio.cmd,
play-pc.cmd, play-live.cmd and tools/verify-all.sh read it themselves. With
no local.env the tools fall back to the PATH, an installed Chrome and the
system temp folder, so on this machine the file has to be there.

## State

| Item | State |
|---|---|
| Host tests, console/game/life/raycast/soak/world | 306 of 306 pass (env native, at the board's scale) |
| Host render tests | 36 scenes match golden.h (re-recorded 2026-12-02 for version 2, every scene checked by eye first), composed from both fields; model, governor policy, even-column UI, credit width, HUD geometry, field output at every tail layout, wire and 12-bit tests pass (env native-render) |
| Firmware | dexter and dexter-dev build, no warnings from src |
| Browser | version 2 built 2026-12-02 20:54; the headless test passes (web/test_web.mjs). play-pc.cmd opens web/dist/index.html in an app window (the Chromium local.env names, profile in dev/play-profile); opened 2026-12-02 19:5x, so the open window shows version 2 after a reload |
| On the board | Version 2, 2026-12-02 21:0x: dexter-dev flashed on COM31, hash verified. In play (11 telemetry lines over 90 s): 21 to 25 fps, mean 22.1 (period 39.7 to 45.5 ms, draw 23.9 to 29.7 ms); the governor held distance 17 and rose to 18.5, still climbing when the read ended. Version 1, 2026-12-02 19:4x: dexter-dev flashed on COM31, hash verified, boots and plays. Title 31 fps (draw 3.7 ms, present 28.1 ms). Village by day, no mobs: the governor took the distance from 17 to its floor of 10 within seconds and holds 23 to 25 fps there (period 37.7 to 41.6 ms, draw 21.9 to 25.8 ms, present 15.8 ms) |

First board numbers (2026-12-02): at the floor distance the world pass
alone is 22 to 26 ms, so 24 fps holds only at distance 10. Both serial reads
that day began on the title screen. tools/read-telemetry.py sets DTR and RTS
low before opening and leaves the board running. An RTS pulse resets the ADV,
and so does opening COM31 with pyserial's default lines (both asserted): on
2026-12-02 22:xx a boot check did both, and the owner saw his running game
drop to a flickering blank screen. Its reopen loop retried every 50 ms with
the lines raised while the port came back, which reset the chip over and over:
the screen boot looped until a power cycle. platformio.ini now holds DTR and
RTS low for pio device monitor; after a flash the only listener used is
tools/read-telemetry.py, and the boot is read from the first play telemetry.

Version 3 merged and committed (5876cd4, 2026-12-02 22:xx; local, not
pushed). Checks at the commit: native 321 of 321, native-render 37 of 37 (45
golden scenes re-recorded after each was checked by eye), dexter and
dexter-dev build, web build, test_web, test_live, tools/press_pause_settings.mjs
47 checks. dexter-dev flashed on COM31, hashes verified; after an RTS reset it
printed its [mem] and [board] lines and title telemetry at 31 fps. The
silence right after a flash is the title: a still screen sends no frames, so
no telemetry until play starts. The R, U and T job reports were lost to a
context compaction; what they did is in the code comments (governor.h,
touch_ft6336.h, touch_layout.h, docs/UI_SPEC.md) and below.
- Pause card: Resume, Mod menu (opens the console; replaces the CMD button,
  the owner's version 3 answer), Settings (its own card), Back. In the
  browser Your pictures and Your music sit above Back.
- Board touch: FT6336U on Grove, polled, read only; probes for 1.5 s after
  boot, then stops. Wiring: G2 SDA, G1 SCL, EXT G6 RST, GND; INT unwired.
  Orientation is one block in touch_layout.h, set from the first taps once
  wired ([tap] telemetry lines give raw and canvas points).
- Governor v3: 12-frame mean, holds 48.5 to 51.5 ms, 3 frames over 60 ms
  drop 2 cells; FLOOR 10, CEIL 40. Its curve on the board is not read yet.
- Renderer: world pass cost cut, a sprite is no longer cut by its own floor
  cell, the strike lifts hand and tool onto the hotbar's top, wood has its
  top texture, 12x12 recipe art.
- Not done: the browser touch pad still shows outside play and covers the
  Controls card (it also drives menus on phones, so hiding it needs a menu
  path first); build_unflags = -Os for the board env (proposed, unmeasured).

Version 3 work log (2026-12-02 21:2x, WORKLIST G items 8 to 14): four jobs
in per-job copies of this folder under the workspace's .dw3 (R renderer, U pause and
Settings, W browser pictures and music, T board touch; base is the starting
point for three-way merges). Shared hooks written first in this folder:
hal.h touchReady and the player's own files (pickers, ownMusicOn), stubs on
the board, browser and host tests, src/touchpad.* (draws nothing yet), and
the day music off while hal::ownMusicOn(). Merge back file by file with git
merge-file against .dw3/base.

Walk-through glitch (owner report 2026-12-02 21:23), fixed in this folder, not
yet on the board: airborne bodies now test head-height blocks (game.cpp
headClear and roomFor), the flight and jump head bonk tests the whole radius,
and a wedged body eases out (ring search up to UNWEDGE_REACH 3, else lifted to
the column top); mobs and villagers get the same unwedge. Two new tests in
test_game (141 of 141). A stuck key on the board came from the library's
keyboard reader taking one event per frame from a 10-deep FIFO and losing
releases on overflow: hal_cardputer.cpp DrainingTca8418Reader drains the
FIFO each frame and clears on overflow; hal::update polls it by hand since
M5Cardputer.begin(cfg, false). dexter-dev builds clean with it (21:5x); the
flash waits for the version 3 merge. The "horror skeleton" is the Birchling:
its eye hollows and teal glow became brown eyes with a white sparkle in
tools/make-sprites.py (sprites.h regenerated, only those two colors moved).
Research for version 4: docs/research-v4-mods-juice.md.

Own pictures (browser, version 3): Settings "Your pictures" opens a hidden file
input (image/*, multiple). The page center-crops each image to a square, scales
it to 64x64 RGB (shell.html squarePicture) and passes it through
dw_pictures_picked (main_web.cpp) into render's slots; a new pick replaces the
set and puts the frame on the bar, and the frame comes back at each run start
while pictures are held. DW_PICTURE_SLOTS is 64 (768 KB of the 32 MB heap).
Frames are lit like their block, so a shaded face shows a picture darker.
Memory only; a reload forgets them.
Own music (browser): Settings "Your music" opens a hidden input (audio/*,
multiple); tracks play shuffled from object URLs through one audio element and
loop. While it plays hal::ownMusicOn() is true and the day music is off; sound
effects still play. musicOff stops, forgets the list and revokes the URLs.
User activation: Chromium opens a file chooser only inside a key press or a
finger lift, within 5 s; a pick that arrives while a finger is down waits for
the lift, and one not opened within 5 s is dropped.
Console on touch: the CMD button is gone (markup in
_retired/2026-12-02-cmd-button). The page polls dw_console_open each frame;
when the console opens after a finger input it focuses the hidden con-in field
to raise the on-screen keyboard (again on the next lift), blurs it on close,
and PAUSE closes it. T still opens it from a keyboard.
Test hooks (test build only): dw_test_arm(1, 2 or 3) makes the next ENTER open
the picture picker, the music picker or the console; dw_test_music_off;
dw_test_wall builds a stone wall three cells ahead. Unverified on iOS Safari:
the keyboard rising after a lift, the chooser from the frame loop, music
starting from the input's change event.

Touch on the board (2026-12-02): built in version 3. The owner says the CTP
lines are wired to the EXT header. tools/touchfind (its own firmware, listen.py
reads it) scanned every SDA/SCL pair of the free header lines G6, G8, G9, G15
plus Grove G2/G1, with G6 and G15 pulled up and then pulsed as a reset: only
0x18, 0x34, 0x69 answer on G8/G9, no 0x38 anywhere. G6 and G15 read floating
(nothing drives them). Header map (M5Stack Cardputer-Adv PinMap): G3 G4 G6
G40 G14 G39 G5 left, 5VIN GND 5VOUT G8 G9 G13 G15 right; the panel uses G3 G4
G5 G13 G14 G39 G40. Next: where the CTP_SDA and CTP_SCL wires land. The ADV
runs touchfind until the game is flashed back.

## Finish line (the owner, 2026-12-03 02:36)

Two versions only: the ADV build and the browser build, the browser one
deployed to a GitHub Pages site (he said "git io page") and played live.
The world stays blocks; objects, people and mobs keep the upgraded art.
Pushing and going public each need his yes; open before that: keep the
mod designer's wording that names another game on a public page, and confirm
GitHub Pages over GitLab. Settled 2026-12-08: GitHub Pages, one public repo,
and the game text as it stands (it does not use that wording).

## Round world and sky (2026-12-03, version 3)

The 96x96 map wraps on both axes with no border wall (world.h wrapX/Y,
stepX/Y, deltaX/Y); terrain is seamless across the wrap; tp takes 0 to 95.
sky.cpp maps sky features by true slope, so they show when looking up:
720 stars at night (a third low, the rest up to full look-up), 22 block
clouds by day (half low, half high). Shift run is a toggle (402d72b).
Goldens re-recorded 2026-12-03 after a DW_DUMP look; native 322 of 322,
native-render 37 of 37. No ADV flashing for now (the owner, 2026-12-03):
dev work continues on the PC and in the browser build only; flash only on
his word. WORKLIST item 25 holds his
ADV key map complaint (E up, S down, space beside the right arrow).

## Version 4 progress (2026-12-03, job 3)

Merged: jobs A (16, 17), B (18, 19, 23), D (21). Mine: 22 trees fall
(game_fell.inl), 25 ADV keys (R up, D down, S jump), HUD text black ring
(88f71dd), 24 climate kingdoms (c696083: world_window.inl bigKingdom, zones
of about 128 cells, KD_* in world.h, chat toast on entry, scenes
kingdom-*). Job C (20, shop room) merged: world_shoproom.inl cuts a 7x7
glow walled room under the ground, reached by the portal or by digging two
blocks in front of the glyph; game_shop.inl sells at the stands; the old shop
screen is in _retired/2026-12-03-shop-screen. At the merge the glyph moved to
the noodle stall's south-east post (world_city.inl), since Neo Tokyo replaced
the village houses it used to hang on; the ring's glow stops one block under
the room top so no lilac shows on the surface; the room takes about 200
markers, so test_city's free marker floor is 800 (seeds 1 to 12: 843 to
1575). golden_apply.py now takes any scene count
and writes LF. All in code only, nothing flashed.

## Work order

docs/WORKLIST.md: speed on the board, the browser version, the points
mod, polish. It also holds why the 3.5" build is slow.

## The browser version

    python web/build.py                       one page: web/dist/index.html
    node web/test_web.mjs                     headless, verdict last
    node web/test_save.mjs                    save and load, headless, verdict last

node here is the one local.env names (DW_NODE); it is not on the PATH on this
machine, so the command is typed with its full path.

The same game sources, compiled with Emscripten (the emsdk local.env names,
installed 2026-11-27) and web/hal_web.cpp as the board. The page draws the
framebuffer itself, so the panel streamer is not used there. Keys
match the Cardputer's, plus the arrow keys; touch screens get buttons, and a
tap on the hotbar picks a slot. Settings and the best night live in memory
only: the browser keeps nothing between visits. web/stubs stands in for
Arduino.h and Preferences.h.

### The browser's sound (2026-12-08)

The owner heard the day tune crackle on the live page. Measured, not guessed:
web/test_sound.mjs records the page at its own master volume in headless
Chromium and counts steps between samples. Before: 19 clicks in 16 s of the
tune, each a step as tall as the tune itself (0.15 of full level), because
shell.html started every tone at full level on the wave's lowest point and
stopped it dead. Now a tone rises over 4 ms and falls over 12 ms after its
time, and a sound that loses its channel is faded, not stopped: 0 clicks. The
board's speaker code is untouched. The test hears what the page asks for, not
one machine's sound card; the ear is still the owner's.

A second, rarer click was left, about one note in a hundred, and the first
recorder hid it: it ran on the page's thread and lost blocks, so a stray click
looked like the recorder's. The recorder is now an AudioWorklet that accounts
for every frame (its frame stamps stutter in Chromium, so they are added up,
not compared), and the page is served over http for the test because a page
opened as a file cannot load a worklet. The click was a note timed from the
clock as it reads: the sound thread runs ahead in bursts, a burst between
reading the clock and writing the note put the note's start in the past, and
its 4 ms rise was over before it began. The test now sets the page's clock
12 ms slow to make that every note (6 clicks of 7 notes before). The fix:
every sound is written `lead` ahead (two bursts, 20 ms at least), and a tone's
volume is held at nothing from now until then, because a sound and its volume
are each rounded to a sample and one sample at full level is a click too
(that one was a step of 0.55, found the moment the lead went in). 8 runs of 8
at 0 clicks.

Also 2026-12-08, from his play on the live page: flight follows the view
(game.cpp, the slope of the view from its resting place; the view at rest
flies level), two presses of the run key within RUN_DOUBLE_MS are ultra speed
(app.cpp; Input::ultra, ULTRA_MUL; a long move is tested in MOVE_STEP parts so
it stops at a wall), and the browser's look keys are S and D (the board keeps
R and D, and S to jump).

### Far sight, the guns, the world map, speeds (2026-12-08)

Draw distance: MAX_DIST_CAP is 512 off the board (raycast.h), DistQ8 is 32
bits so a 512-cell stop fits, and the browser's Settings row steps on past 40
to 48, 64, 96, 128 (ui.cpp kDistSteps). Past a big world's 96-cell window the
walker reads world::farGround: the generator's bare ground, no buildings,
trees or edits, cached 1024 cells square (world::farField; not the board, not
Small). tools/far_view.mjs looks at it in the page.

FLY_TOP 136 and GUN_REACH 160, four times the old. raycast::pick stops at the
window's edge (world::windowReach), and on Small at one lap, so the long beam
never lands on a cell the torus seam joined. 160 along the beam reaches the
ground from the ceiling looking straight down (test_game
test_flight_ceiling_and_gun_reach).

The world map (src/worldmap.inl, SCR_MAP, app.cpp openMap and screenMap): M
in the browser (hal::Buttons::mapEdge; K_MAP 29, KeyM, the pad's MAP button);
the board has no key for it. One sample per 2 x 2 pixels from the window's
cells, else farGround, else blank. The world is drawn once with a dotted edge
and nothing past it; panning stops at the edges, though the world wraps for
the player. Seven zooms, 1/8 to 8 pixels a cell, the farthest the first that
shows the world in 160 pixels or more; there it opens on the world's middle,
else on the player. A still screen, redrawn while a move or turn key is
held. T (touch: JUMP) at the closest zoom calls game::teleportWorld on the
middle cell; elsewhere it says to zoom in. test_render test_world_map, and
tools/press_map.mjs in the page.

Every new game is DEFAULT_SEED 292 (app_internal.h; startRun): picked from
400 Small worlds scored by the kinds of top block and how evenly they mix,
then by eye for the castle whole inside the map. The console's newworld is
still random with no seed.

Walk 6.2 cells a second (tuning.h MOVE_SPEED, was 3.1), RUN_MUL 2.1, ULTRA_MUL
still 4. FLY_SPEED halved to 0.75 so plain flight is the old 4.65. JUMP_FWD
stays 4.5, so a running jump now carries less than the run. The keep-walk
test walks 15 s, short of half a Medium world; the walk golden moved.

The map marks the shop (ui::mapShop: shopRoom cell (0,0), the dig spot in
front of the glyph, through worldPX/PY) as a lilac diamond labelled Shop, and
a placed portal (ui::mapPortal, State::portalOn) as a blue one. Both are held
on the screen's edge like the arrow and drawn under it. Only Small builds the
room: on Medium, Large and Globe shopRoom().on is false, so there is no marker
and the spawner's portal leads nowhere (shopStep returns at once). That gap
predates the map. Seed 292 has the room and its glyph (test_world_map checks
both): dig spot 73, 33, eight cells south of the start at 71, 25. The page's
test hook 29/30 reads the dig spot; press_map checks it and shoots map-shop.

### One of each land (2026-12-11, later)

Owner: "theres only 1 section of each". The zoned climate kingdoms are gone.
world_window.inl "the realms": spotAt(wx, wy) says what stands at a world
cell (land, water, island, distance to the shore, nearness to the far edge)
and bigGround shapes it. Lake in the middle (radius 0.035 S), island in it,
three rivers (north, east-south-east, south-south-west) wound by two sines,
a meadow ring (KD_NONE) to lake + max(90, 0.05 S), then a quarter each by
angle: desert east, forest south, lava west, snow north. The land is asked
of a warped place (noise at four sizes, all periodic in the world), so no
border is a line, the far edge included. Ground falls flat within 40 cells
of the far edge so east meets west level. Spawn (world::spawnCell) is on
the meadow south of the lake, 45 per cent of the way across the ring; the
window opens there and the town is built there. Cloud banks: the meadow's
north-east. Kingdom enum gained KD_DESERT, KD_LAKE; chat lines to match.

Blocks: B_WATER, B_BASALT, B_MAGMA, B_ICE after B_GLOW. They are natural
surfaces, so g_cell holds five bits of material and three of light now
(LIVE_MAGIC DLW2; a DLW1 save is repacked on load). They are not items:
B_ITEMS (20) is how long the inventory is, so State is the size it was and
old saves fit; world::dropOf says what a mined one gives. Water lies a
block below its banks and is waded at 0.55 of the pace (game.cpp). Ice
where a river crosses the snow. Textures: tools/make-textures.py.

Globe is 4480 a side (was 2240): a Globe save from the hours before this
loads onto different ground. tools/realm_shots.mjs visits every land and
two borders and takes the pictures; test_keepwalk test_climate_kingdoms
checks each land is where it should be for six seeds. Title order: Play,
Fight mode, (Load game), Controls, Credits. Not done: a dark sky over the
lava land, lava land creatures, swimming (water is one block deep).

### Fight mode, the globe default, the shop tune (2026-12-11)

Fight mode: fight.h and fight.cpp are the rules (no drawing, no board; ticks
at TICK_HZ, pixels on the 480 x 320 canvas, its own seeded generator),
fight_view.inl (in ui.cpp) the picture, app.cpp screenFight the screen,
SCR_FIGHT 13, title row TR_FIGHT last. Keys are the world's: arrows, jump,
act is punch, build is kick. Combos read the last direction presses
(State::seq) on the button's edge. The opponent thinks every 7 to 22 ticks
and answers shots and blows between thoughts, by a skill of 25 + 5 a round
per cent. Rounds cycle Brawler, Ember, Pig, Frost, Quaker, with a Champion
every sixth. Best kept in NVS as fbest. test_fight (21 tests, a plain bot
wins round one 20 of 20), test_render test_fight_screen, tools/press_fight.mjs.
The colors are a game's, not the launcher palette (owner, 2026-12-11).

The globe: where the edit store is roomy (EDIT_CAP 65536: the browser and the
host; world::canHoldTown) a big world gets Neo Tokyo and the shop room.
world_window.inl bigTown builds them once on the first window with the Small
builders and files every block as an edit (at most 3385 seen), so they come
back with their cells. s_home keeps the yard and room in world coordinates;
townSync sets s_vilX, s_vilY and s_room to their local cells while the window
holds them whole, and off otherwise (after each strip, recenter and load).
The game asks again in townStep (villagers go and return). The save gained
s_home as a last, optional part: older saves still load. app::begin sets the
next size to Globe where canHoldTown; the board stays Small. The shop portal
far from the room moves the window to it and the pad brings him back
(game_shop.inl s_farBack, not saved). ui::mapShop reads world::shopHome, so
the marker shows wherever the window is. Not done: castles, quarries, caves
and arches in big worlds; the far field past the window is bare ground, so
buildings come into view at about 40 cells.

The shop tune: sfx.cpp kShopTuba, kShopStab, kShopLead, eight bars at 120 a
minute on the music's channels; sfx::shopMusicSet from app.cpp sound() while
State::inShop, the day tune off meanwhile. Not played over the player's own
music. Its notes are original. Checked by state in web/test_web.mjs; nobody
has listened to it yet.

### The save file (2026-12-08)

The browser build only (hal::canPickFiles): the pause card has Save game and
Load game, the title has Load game. The board and the host tests keep their
six and three rows, so no golden moved. Save hands the run over as a download
named dexters-world-YYYY-MM-DD-HHMMSS.dwsave; Load takes a file back through
the browser's picker and lands on the pause card with the world frozen.

The file is text, one item a line (web/main_web.cpp, by SaveIn): DWSAVE1,
game=, version=, seed=, size=, best=, set= (sound, music, minimap, distance,
turn step, run), tune= lines (the console tunables, as float bits), state=
and world= (bytes : crc32 : base64 of game::State and of the world's live
arrays), pics= and one pic= line per picture, and last end=<crc32 of every
character before that line, carriage returns left out>. About 597 KB for
every world size, since the live window is a fixed size.

A save is taken whole or not at all: dw_save_import checks everything into a
SaveIn first, and only then starts a run on the save's seed and size; the
state is laid over it when loading ends (applySave). Answers: taken, not a
save, different version, damaged, busy, no memory; the page says each in one
line (shell.html SAVE_SAYS) and the game in play is untouched unless it was
taken. The settings and tunables in the file are restored; the best night
only goes up; the player's music is not in the file, his pictures are.

The state and the world are this build's memory as it stands, so a build that
changes the size of game::State or the world's arrays refuses an older file
as "different version". When sizes stay and meaning changes, raise
SAVE_VERSION (main_web.cpp) by hand. A file edited by hand and summed again
is trusted: it is the player's own game.

web/test_save.mjs plays it through the real rows, download and picker: a
round trip on each world size compared by state and by picture, 23 bad files
turned away, 5 rough-trip files (CRLF, a byte order mark, blank lines, an
unknown line, no settings line) that still load, the public page, and touch.
One thing it allows: a running game and the same game just loaded can differ
by one 16-bit color step on a few texels, because shade.cpp rebuilds block
colors only when daylight crosses one of 512 steps. That is the renderer's
cache, not the save; the test prints the count and fails on anything further.

The browser and the board draw the same logical 480x320 canvas (next
section); the browser stores all of it (web/build.py passes -D DW_XSHIFT=0
-D DW_FIELDS=0). Screens, cards and the HUD lay out in those logical pixels
(draw2d's unit is 1, hud.h HUD_UNIT is 1), with every x and width even so
the board's stored columns split nothing. A tap is in canvas pixels and
hit-tests hud.h BAR_* directly.

The hotbar cells (hud.h BAR_*) and the sound
wavetables (hal/wavetables.h) are shared, not copied, so the two builds
cannot drift apart there.

### Live play (2026-12-02, job 4)

    play-live.cmd                             server plus play window
    python tools/live/send.py "give torch 64" "time 12"    console lines, live
    node tools/live/test_live.mjs             headless, verdict last
    stop-live.cmd                             stops the server

tools/live/serve.py serves web/dist/index.html on 127.0.0.1:8791 with
live.js added. live.js polls every 500 ms: a new build on disk (mtime held
1.5 s) posts the run to the server and reloads; the new page asks for it
back. Console lines from send.py run through console::exec, and the log lines
they write come back (console::setCapture); a reply starting FAIL is a line
that did not run. The run crosses the reload as text (main_web.cpp
dw_snapshot / dw_restore): seed, the whole game::State, and the world's
arrays (world.cpp liveParts, magic DLW1). Nothing is written to disk or kept
in the browser; stopping the server ends the carried run.

Limits: console tunables go back to their defaults on a reload (startRunSeed
clears loadKeepTunes); a block half mined starts over; when a rebuild
changes the size of game::State or the world's arrays, that half is dropped
and comes back as a new run on the same seed makes it. The page's ready flag
(shell.html `ready`) is the gate: Module.calledRun is not on Module in the
-O3 build. The test runs its own server on 8891 with its own page copy and
port file in dev/live-test, so a window being played is not reloaded by it.

## The framebuffer model (2026-12-01)

One logical canvas, 480x320, the panel's own pixels, on every build:
raycast VIEW_W x VIEW_H at DW_VIEW_SCALE 2. What is stored is set by two
switches in render.h:

| Switch | Board | Browser | Effect when 1 |
|---|---|---|---|
| DW_XSHIFT | 1 | 0 | every other logical column stored: FB_W = 240, stored column c is logical x = 2c |
| DW_FIELDS | 1 | 0 | interlaced: a frame draws only the rows of one parity, the field, into FB_ROWS = 160 stored rows (row r is logical 2r + field) |

The board's field buffer is 240 x 160 x 2 = 76.8 KB, the RAM of the old
framebuffer. beginFrame() flips the field each frame (main.cpp calls it
before app::frame). The world pass casts one ray per stored column at its
logical x and paints only the field's rows, two logical rows per stored row
(texture steps doubled, no per-pixel parity test). Everything else draws in
logical coordinates through colOf(x) (x >> XSHIFT) and rowPtr(y) (nullptr off
the field); the occlusion tables are per stored column, uint16_t, logical
rows. frame.cpp sends stored row r as panel row 2r + field, one 480 px row
with each stored pixel doubled across, a window per row: 153,600 bytes a
field, half the old frame, for twice the old vertical resolution once both
fields are on the glass. The tail and DW_INLINE_OUTPUT work as before;
12-bit dithers over the doubled pixel pair and the field's row parity. The
old dirty-row skipping and alternate-lines switch are gone: consecutive
fields hold different rows, so neither could be exactly right.

Per frame the board draws what it drew before (240 columns, 160 rows) and
sends half. Static RAM grew about 11.5 KB (the occlusion tables went to
uint16_t, the inverse row table, the sky gradient and the camera table
doubled), which comes out of the tail. A still picture on the board is whole
after two frames; a fast turn combs at the field rate. The portal turns once
a picture (field 0), so its two fields agree.

render::setMaxDist / maxDist move the walker's far stop (clamped 2..64);
the fog follows it (next section). render::frameStats() holds the last
frame's period, drawing, present, tail and field on the board; the dev
telemetry prints them (f_period_us ...).

## The picture: shading, distance, governor (2026-12-01)

Light and fog are one ramp in rungs of 16 steps (render/internal.h): rungs
0..6 are brighter than the hour's ambient (torch light and the player's glow
pull a block down the ramp, as if it were closer), and from rung 6 the fog
closes, squared, over 8 rungs that span the fog distance less one cell. Each
span is shaded at its own position on the ramp: 128 steps from clear to shut,
no bands and no dither anywhere in the world pass.

The shading is a per-span palette (world_pass.cpp spanShade). A span has one
distance, so its light, fog and far detail come down to three weights, and
each of the material's eight colours is one multiply-add per channel on
packed Q8 channels (r and b in one word), straight to RGB565. A textured wall
or a tall floor span shades all eight once and paints from them; a short
floor span or a sliver shades only the one colour it shows. The old
[material][face][rung][grain] tables (s_shade 16 KB, s_edge and s_bevel 2 KB
each, s_shadeSel 1 KB, s_picShade 0.5 KB) are gone; what is left is the
hour's tinted colours, 1 KB. The highlight under the crosshair is the same
weights lifted (c * 0.7 + 76.5), the rules (lit top edge, contact shadow)
come from colour 0 and fade with the fog, and pictures in frames take the
same light and fog.

Far detail: from 4 cells (a texel 5 logical px tall) to 20 cells (1 px) the
texels give way linearly to the face's mean colour (textures.h kTexAvg,
kTopAvg for grass tops), folded into the same weights, so it costs nothing
per pixel and cannot pop.

The sky gradient is exact per row and dithered to 565 by a 2x2 Bayer over
(row parity, stored column parity): s_bg holds two colours a row. Stars are
2 x 2 logical px (a single row was in one field only and twinkled at the
field rate); the sun and moon climb a third of the panel.

Draw distance: the walker stops at render::maxDist(), its step cap scaled to
match (72 at 17 cells, raycast::STEPS_PER_CELL). The fog shuts one cell
before render::fogDist(). The ceiling is raycast::MAX_DIST_CEIL, 40 cells
since 2026-12-02 (was 28); render::setMaxDist clamps to MAX_DIST_CAP, 64
(512 in the browser and on the host since 2026-12-08, below).
The occlusion buckets stretch to 40/12 cells to reach it with no RAM added.

The governor (render/governor.h, board only; build with -D DW_GOVERNOR=1 to
force it on elsewhere, =0 to force it off): the stop starts at 17. Since
2026-12-02 it aims at the owner's 20 fps average with 15 as the floor (it
held 24 before). Mean period over 8 frames above 50 ms (20 fps): the stop
drops 1 cell (floor 10) and the window starts again. 3 frames in a row over
62.5 ms (16 fps): it drops 2 at once. 16 frames in a row under 45 ms
(22 fps): it rises half a cell (ceiling 40). The fog distance moves toward the stop by at most a quarter
cell a frame. beginFrame runs it from frameStats().periodUs, but it learns
only from play frames (scene::draw live marks them, Governor::frame): loading,
menus, cards, the console and the first play frame after any of them leave
the stop alone and the fog settles. A new world keeps the stop the last play
frames set (the board's learned stop), not START. On the host and in the
browser the stop is fixed at 40 and the fog is the stop.
test_render test_governor_policy drives it with a fake clock;
test_governor_ignores_frames_without_the_world and
test_governor_release_is_clamped cover the gating and dist auto.

Cost on the host, the scripted minute of test_measure_draw_stages (600
frames, DW_MEASURE=1, render::drawCounts), per frame:

| Stop | Cells walked | Spans | Stored px painted | Colours shaded |
|---|---|---|---|---|
| 17 | 2439 | 1022 | 32343 | 6926 |
| 22 | 2901 | 1038 | 32462 | 7027 |
| 28 | 3441 | 1058 | 32666 | 7169 |

From 17 to 28 the walk grows 41%, spans 3.5%, pixels 1%. The 6926 shaded
colours replace a compare and a select on every dithered pixel. Nothing of
this is measured on the board yet: the governor is what holds 24 fps there.

Board RAM (xtensa-esp32s3-elf-size -A, env dexter): .dram0.bss 167,136
bytes (163.2 KB) after this change, against 187.4 KB at the 00:52 build;
.dram0.data 16,060. The heap now starts at 0x3FCC13A0, 19.9 KB lower than
0x3FCC6158, which is that much more frame tail.

## Screens, HUD and the mod console (2026-12-01)

docs/UI_SPEC.md is the layout, with a checklist at its end; the mockups are
in dev/shots/design. ui.cpp draws the screens and cards (boot, loading,
title, controls, credits, pause, death, craft, recipes, shop, the world
ender's sign) from a small theme and three building blocks. hud.cpp draws
play: hotbar, hearts while hurt, coin points, chat (newest at the bottom,
long lines wrapped once), milestone toasts, the quest tracker, the compass
bearing home and the diagnostics plate. app.cpp calls ui::hudReset() and
render::clearParticles() on every new world.

The mod console: T opens it over play (the game stands still while it is
open), ` or Esc closes it. console.cpp is the line editor, log, history and
command registry; console_cmds.cpp the 17 commands (help lists them, Tab
completes); console_view.cpp draws it. On the board, hal_cardputer.cpp reads
the key matrix for typed text (Shift, Fn arrows, repeat) and the game keys by
their unshifted keycaps, so a held Shift no longer kills them. Both are
written from the M5Cardputer library source and unverified on the hardware.
In the browser the page's hidden input feeds dw_type.

The draw distance command (dist N) sets render::setDistOverride, and the
governor then leaves the stop where it was put; dist auto hands it back at
once, clamped to 10..40 (Governor::release), or at 40 without the governor.

## Run, flight and the two guns (2026-12-02, version 2)

Shift runs at 1.6 times walking speed (game.h RUN_MUL; 2.1 since
2026-12-08). F toggles flight:
Space climbs, Z sinks, no gravity, up to FLY_TOP 34 (136 since 2026-12-08); flight stays on after
landing and lava does not burn while flying. Board keys in
hal_cardputer.cpp, browser keys in web/hal_web.cpp, both listed by the
controls card from hal::Caps kRun, kFly, kDown.

The bar has ten slots (SLOT_N 10, keys 1 to 9 and 0). A fresh run puts the
creation gun on 8, the eraser gun on 9 and the shop on 0. Minus and plus
step the creation gun's block when it is in hand, else the selected slot
(game::stepHeld). The guns reach 40 cells (GUN_REACH; 160 since 2026-12-08) at about 6 shots a
second (GUN_TICKS): the creator lays its block against the aimed face, the
eraser takes the aimed block; the build key with the creator in hand picks
the aimed material. Gun building is free and earns no points, quests or
milestones. The beam (render/hand.cpp drawBeam) is solid for the creator
and dashed for the eraser, so the two differ by pattern as well as colour;
the gun kicks back on each shot.

## Block items and the hand (2026-12-02, version 2)

The grid stays blocks, since building needs it; the look moved to the faces
and the items. Block textures carry relief lit from the top left
(tools/make-textures.py), and raycast.cpp runs u left to right on every face
so that light reads the same on all four sides. Each block has a 16x16 item
drawn like the goods (tools/make-sprites.py, sprites::blockItem*): drops,
the bar, the cards and the hand all use it.

render/hand.cpp places a held item by its grip texel (sprites::blockItemGrip,
mostly bottom center; torch 7,10, leaves 2,15, bedrock 9,15) at BLOCK_X,
BLOCK_Y, and the guns at GUN_X, GUN_Y. The hand's rows below FIST_ROWS (26)
are drawn again over the item, so the fingers close round it. The old cube
drawn in the hand is in _retired/2026-12-02-held-cube/. Render scenes
held-pick to held-xlpick show every kind; the sword's peak-strike frame
still drops the hand behind the bar for one frame.

Left for later: wood has no top texture, the recipe book's swatches
(ui.cpp, stretchTex) still show flat textures, and a drop can show through a
wall whose top edge is no higher than the drop's floor (sprites.cpp
groundCut).

## Flash and look

    tools\pio.cmd run -e dexter-dev -t upload --upload-port COM31

COM31 was the Cardputer on 2026-11-14 (the only Espressif port then). COM28
is the Spectra 6 bench: never flash it. If the auto reset does not take, put
the Cardputer in download mode first.

In the dev build, pause then Diagnostics turns on the plate: fps, draw and
wire time, field, tail (how many stored rows of a field the frame tail got),
free heap and draw distance.

Over USB (115200, any terminal): a [mem] and [board] line at boot, then a
telemetry line every 30 frames with fps, present_us, wait_us, tx_rows, tail
and the frame stats. 'b' starts the fixed-seed benchmark. The screenshot
responder sends the stored field (240x160, f0 or f1). The other keys are in
src/devtools.cpp. Opening the port on Windows with DTR and RTS low read
nothing on 2026-11-14; untested with them high.

## Layout

| Path | What |
|---|---|
| src/main.cpp | setup and the frame loop, nothing else |
| src/app.cpp, app_internal.h | screen flow, timestep, sound events, settings |
| src/ui.cpp, hud.cpp | the screens and cards; the in-play HUD |
| src/console.cpp, console_cmds.cpp, console_view.cpp | the mod console: editor, commands, overlay |
| src/devtools.cpp | dev build only: telemetry, benchmark, serial commands |
| src/scene.cpp | the world drawn for a frame (shared with the host tests) |
| src/content/ | the numbers: blocks, player and mob tuning, tools, recipes. Start customising here |
| src/game.cpp, world.cpp, raycast.cpp | simulation and walker, as upstream |
| src/render/ | the renderer, split by stage; internal.h is what the parts share |
| src/render/frame.cpp | framebuffer and the panel streamer |
| src/hal/ | Cardputer ADV keyboard and speaker, ST7796 panel |
| web/ | the browser board, page, build script and headless test |
| test/test_render | golden-image harness; test/stubs fakes the ESP-IDF headers |

src/unity.cpp compiles the frame's path as one translation unit on the board.
The host compiles the same files separately, so a part leaning on another's
file-local state fails to link there.

## The frame and the wire

A whole picture on the panel is 307,200 bytes: 61.4 ms at 40 MHz. Card Craft
sent it with the CPU waiting. Now a frame is one field (above), 30.7 ms of
wire, and most of it overlaps the drawing of the next field.

render/frame.cpp keeps a copy of some stored rows of the field (the frame
tail, sized from free heap at boot, 16 KB left to the libraries). Rows not in
the tail go out first while the drawing task waits; then the drawing task
gets the buffer back and the tail goes out of the copy during the next frame.
A full tail (160 rows, 76.8 KB) would overlap the whole transfer.

The streamer is a task on core 0 at priority 3, above the column worker. It
sleeps on an esp_timer for each strip rather than spinning, so the worker
keeps the core between strips. A strip is one panel row (960 bytes).

12-bit color: off by default; build with -D DW_COLOR12=1 or toggle with 'o'
in the dev build (the telemetry line shows c12=). COLMOD 0x33, two pixels in
three bytes, dithered 2x2 (Bayer 0 2 / 3 1) over the doubled pixel pair and
the field's row parity, so the mean keeps the 565 value to within an eighth
of a 4-bit level: 23.0 ms a field. The streamer sets the depth, since it
owns the bus. Unverified that this ST7796 takes 12 bits over SPI: if the
glass shows garbage with 'o', that is the answer.

Timing was never measured on the board: each field row costs a window
command there, which the host does not see.

Drawing, by stage (work list A4, test_measure_draw_stages; run with
DW_MEASURE=1 and PLATFORMIO_BUILD_FLAGS=-O3 -DDEV_SERIAL). On this PC a play
frame draws in about 0.17 ms, of which the world pass is about 90%; the
mobs, sky, particles, hand and HUD share the rest. Inside the world pass,
walking the grid is 69% and painting the columns 31%. In the browser
(test build, headless) app::frame is about 0.6 ms. Only the shares carry
over to the board, and roughly: the board splits the world pass over two
cores from internal RAM. No cut was made: the board's own telemetry (A1)
decides which, and the grid walk was already tuned in Card Craft.

The host goldens hold for the default host build only. At -O1 and above,
a few dozen floor texels per scene land one texel over (float rounding in
the floor spans, seen in a diff image), so the golden test fails there by
design; UBSan and a pattern-filled locals build are clean.

Free heap at boot was never read on this board. Card Craft's own comments put
about 38 KB free after its two 64.8 KB framebuffers on the stock build.

## Open

- The SPI clock stays at 40 MHz: that is the ESP32-S3 ceiling here (the
  owner, 2026-11-15). The wire is 61.4 ms a frame, and only sending less shortens it.
- 12-bit color is in behind a switch (above); whether the ST7796S takes it
  on SPI is still unverified.
- Tearing: no TE line on the header.
- If the streamer misbehaves on the board, build with -D DW_INLINE_OUTPUT:
  no task, present() sends everything itself (the host path).

## 2026-12-11: solid lands, the mounts, the cloud kingdom

- world_window.inl spotAt: the four borders are spokes bent by two sines of
  the distance out, so a land cannot have a piece of another inside it. Do
  not put per-cell noise back into which land a cell is (the owner rejected
  the patchy borders twice). Spot::ridge is the mountain on a border,
  Spot::coast the distance inland from the ocean (worlds of 600 cells and
  up have one). Small lakes: the 0x90D5 noise.
- bigTown adds a castle, villages and towers after the city (townParts()).
- The mounts (game_ride.inl) are not in State, so saves keep their size: a
  loaded run starts on foot. The key is the down key (Z). Sounds go through
  Ride::snd, which the app plays and clears. kNeigh, kFlap and kSplash are
  step tables with no rendered waveform.
- The cloud kingdom is cloud.h, cloud.cpp, cloud_view.inl, SCR_CLOUD. The way
  in is Ride::cloud: on the chicken, feet 22 up, over the lake.
- Test: tools/press_ride.mjs (hooks 46 to 56 in web/main_web.cpp).
