<h1 align="center">Dexter's World</h1>

<p align="center">Mine by day. Wall yourself in by night. Survive.</p>

<p align="center"><img src="docs/img/hero.png" width="80%"></p>

A first-person block survival game for the M5Stack Cardputer ADV, drawn on a
3.5" 480x320 screen hung off the ADV's expansion header. Dig, build something
to hide in, and count the nights you last. The score is saved on the device.

A village to start from, with four villagers who talk and hand out quests;
food, a bed and a compass; milestones; and a mod console (T) that changes the
world while you play. Type `help` in it for the commands.

Built on [Card Craft](https://github.com/therezor/card-craft) by REZOR.

<p align="center">
  <img src="docs/img/mobs.png" width="49%">
  <img src="docs/img/craft.png" width="49%">
</p>

## Hardware

An M5Stack Cardputer ADV and a black "3.5 TFT SPI 480x320 V1.0" board with
the ST7796 controller, on nine wires. The wiring and what the panel needed are
in [docs/HARDWARE.md](docs/HARDWARE.md).

## Build

[PlatformIO](https://platformio.org/install), then:

```sh
pio run -e dexter -t upload
```

`dexter-dev` adds a frame counter and frame-time telemetry over USB.

## Controls

Right hand moves, left hand acts.

| | Key |
|---|---|
| Move, turn | arrows |
| Mine, attack | W, held |
| Build | A |
| Look up, down | E, S |
| Center the view | ENTER |
| Jump | SPACE |
| Pick a slot | 1 to 9 |
| Drop | Q |
| Craft | TAB |
| Confirm, back | ENTER, ESC |
| Pause | ESC |
| Mod console | T |

## Tests

```sh
pio test -e native          # simulation, world, raycaster
pio test -e native-render   # every screen, compared pixel for pixel
```

The render tests draw each screen on the PC through the same code the board
runs and check it against recorded hashes. Set `DW_DUMP` to a folder to get
the pictures.

Hang out with the people building strange little computers at
https://cyberdeck.cafe/

MIT. Card Craft by REZOR, [rezor.me](https://rezor.me).
Designed by Bootdsc, encabulated by Claude.
