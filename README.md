<h1 align="center">Dexter's World</h1>

<p align="center">Mine by day. Wall yourself in by night. Survive.</p>

<p align="center"><img src="docs/img/hero.png" width="80%"></p>

<p align="center"><b>Play it in a browser: <a href="https://bootdsc.github.io/dexters-world/">bootdsc.github.io/dexters-world</a></b></p>

A first-person block survival game with its own small engine: a raycaster that
draws a world of blocks you can dig and build anywhere, written in plain C++.
It runs in a browser, and on the M5Stack Cardputer ADV with a 3.5" 480x320
screen hung off the expansion header. Both come from the same sources. Dig,
build something to hide in, and count the nights you last.

A village to start from, with four villagers who talk and hand out quests;
food, a bed and a compass; milestones; a shop; and a mod console (T) that
changes the world while you play. Type `help` in it for the commands.

Dexter's World began as [Card Craft](https://github.com/therezor/card-craft)
by REZOR, a survival game for the Cardputer's own screen, and has been
rewritten since. Credit for the idea and the game it grew from is his.

<p align="center">
  <img src="docs/img/mobs.png" width="49%">
  <img src="docs/img/craft.png" width="49%">
</p>

## Play in a browser

[bootdsc.github.io/dexters-world](https://bootdsc.github.io/dexters-world/)
is one page with the whole game in it. A keyboard on a PC, buttons on the
glass on a phone or a tablet. Esc pauses, and the pause card lists the
controls.

The page keeps nothing between visits. To pick up where you left off, choose
Save game on the pause card: the run comes down as a `.dwsave` file. Load game,
on the title screen or the pause card, takes it back: the world, where you
stand, what you carry, your pictures and the settings. A save belongs to the
version of the game that wrote it; a later version may refuse an older one.

Settings can hang your own pictures in the village's frames and play your own
music in place of the day tune. The files are read inside the page and sent
nowhere.

## Use it as a base

The source is here to be used. The parts, all under `src/`:

- `world.*` the block world, its generator, and world sizes up to a globe
- `raycast.*`, `render/` the renderer: blocks, sky, sprites, particles, the hand
- `game.*` and the `game_*.inl` files, the simulation: player, mobs, villagers,
  quests, crafting, the shop
- `ui.*`, `hud.*`, `console.*` the screens, the HUD and the mod console
- `hal/` the board. `web/hal_web.cpp` is the same interface for a browser, and
  the place to start for another screen or another machine.

The simulation and the renderer do not touch hardware, so they build and run
on a PC for the tests.

## Hardware

An M5Stack Cardputer ADV and a black "3.5 TFT SPI 480x320 V1.0" board with
the ST7796 controller, on nine wires. The wiring and what the panel needed are
in [docs/HARDWARE.md](docs/HARDWARE.md).

## Build

For the board, [PlatformIO](https://platformio.org/install), then:

```sh
pio run -e dexter -t upload
```

`dexter-dev` adds a frame counter and frame-time telemetry over USB.

For the browser, [Emscripten](https://emscripten.org/docs/getting_started/downloads.html)
and Python, then:

```sh
python web/build.py
```

It writes `web/dist/index.html`, the whole game in one file. Open it, or put
it on any static host.

Where the tools are on your machine goes in `local.env`; copy
`local.env.example` and fill in what applies. Every line is optional.

## Controls

Right hand moves, left hand acts. These are the browser's keys; on the
Cardputer the arrows are its own arrow keys, look is R and D, and S jumps as
well as SPACE.

| | Key |
|---|---|
| Move, turn | arrows |
| Mine, attack | W, held |
| Build | A |
| Look up, down | S, D |
| Center the view | ENTER |
| Jump | SPACE |
| Run on and off | SHIFT |
| Ultra speed, four times the run | SHIFT twice, quickly |
| Fly on and off | F |
| Fly where you look | arrows, with the view raised or lowered |
| Fly straight up, down | SPACE, Z |
| Pick a slot | 1 to 9, 0 |
| Drop | Q |
| Craft | TAB |
| Confirm, back | ENTER, ESC |
| Pause | ESC |
| Mod console | T |
| World map | M |

On the world map the arrows move it, S and D turn it, plus and minus (or W
and A) zoom it, TAB steps the draw distance, ENTER brings it back to you, and
M or ESC goes back to play. Zoomed all the way in, T teleports you to the
cell under the crosshair. On a touch screen the MAP button opens it and JUMP
teleports.

The map marks the secret shop with a lilac Shop diamond: stand on that cell,
facing the glyph under the noodle stall, and dig two blocks to find the stair
down. A shop portal you have placed shows as a blue Portal diamond. Either
marker waits on the map's edge when it is off the screen.

Every new game starts on the same world. In the browser that world is the
Globe: 4480 cells round and one of each land. A lake with an island lies in
the middle, and three rivers wind out from it. You start in the town on the
meadow by its south shore. North is the snow land, east the desert, south
the forest, west the lava land. Nothing is repeated however far you look,
and if you walk far enough one way you come round to where you began. The board plays the Small world. The
console's `newworld` makes a random one, and `newworld <seed>` a chosen one.

## The lands, the chicken, the boat and the cloud kingdom

Each land of the big world is one solid piece: snow north, desert east,
forest south, lava land west. A ridge of mountains stands on every border,
with passes through it, small lakes lie in the lands, and an ocean runs all
round the edge. The town by the start has the city, a castle, villages and
watch towers.

Z is the ride key. On land it puts Dexter on his saddled chicken, which
whinnies like a horse; in or beside water it puts him in the boat; pressed
again he gets off. The chicken runs fast and jumps high. In the air its wings
beat twice a second: press SPACE as they come down ("FLAP!" lights up) and it
climbs, press off the beat and it only falls slower.

Fly the chicken up over the lake's island and you reach the cloud kingdom, a
gate course seen from the side. Going through gate 1 starts the round. SPACE
flaps; every gate is a point, paid out in the world when the round ends.

## Fight mode

The second row of the title, under Play. Dexter against one opponent after another, side
on: Brawler, Ember, Hamthrower the pig, Frost, Quaker, and a Champion every
sixth round. Beat one and some health comes back; go down and the run ends.

| Move | Keys |
|---|---|
| Walk, jump, crouch | arrows (SPACE jumps too) |
| Punch, kick | W, A |
| Sweep | crouch, then kick |
| Block | hold back (down and back for low blows) |
| Dash, hop back | forward twice, back twice |
| Fire blast | down, forward, punch |
| Ice blast (freezes) | down, back, punch |
| Uppercut | down, down, punch |
| Quake | down, down, kick |
| Comet | punch and kick together, power bar full |

ESC shows this list and stops the clock; ESC again leaves for the title.
Boxes that drop are power-ups: a heart, a fire charm, an ice charm, a star.

## Tests

```sh
pio test -e native          # simulation, world, raycaster
pio test -e native-render   # every screen, compared pixel for pixel
node web/test_web.mjs       # the browser build, played in headless Chrome
node web/test_save.mjs      # save and load, through the real download and file picker
node web/test_sound.mjs     # records what the page plays and checks no note clicks
node tools/press_map.mjs    # the world map: zoom, move, turn, teleport
node tools/press_fight.mjs  # fight mode: moves, a blast, rounds, the end
node tools/press_ride.mjs   # the chicken, the boat and the cloud kingdom
sh tools/run_all.sh         # everything, one after another
```

The render tests draw each screen on the PC through the same code the board
runs and check it against recorded hashes. Set `DW_DUMP` to a folder to get
the pictures. The browser tests need a Chrome or Chromium; set `DW_CHROME` if
it is not where they look.

Hang out with the people building strange little computers at
https://cyberdeck.cafe/

## License

Apache License 2.0; see [LICENSE](LICENSE) and [NOTICE](NOTICE).
Dexter's World began as Card Craft by REZOR, [rezor.me](https://rezor.me),
whose MIT notice is kept in [LICENSE-CardCraft](LICENSE-CardCraft).

Designed by Bootdsc, encabulated by Claude.
