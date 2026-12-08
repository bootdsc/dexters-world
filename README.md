# Dexter's World

Mine by day. Wall yourself in by night. Survive.

Play: https://bootdsc.github.io/dexters-world/

This branch holds the browser build of Dexter's World and nothing else: one
page, `index.html`, with the whole game in it. The source is on the `main`
branch of this repository, and `python web/build.py` there makes this page.

A first-person block survival game made for the M5Stack Cardputer ADV and a
3.5" screen. Same code as the board, compiled to WebAssembly, drawn at twice
the board's resolution. Keyboard on a PC, an on-screen pad on a phone. Esc
pauses, and the pause card lists the controls.

A village with four villagers who talk and hand out quests. Food, a bed, a
compass, milestones. A mod menu that changes the world while you play: type
help in it.

The page keeps nothing between visits. Save game on the pause card hands you
the run as a file, and Load game on the title screen or the pause card takes
it back, so you can pick up where you left off.

Settings can put your own pictures in the village's frames and play your own
music in place of the day tune. The files are read inside the page and sent
nowhere.

Dexter's World began as Card Craft by REZOR,
https://github.com/therezor/card-craft

Hang out with the people building strange little computers at
https://cyberdeck.cafe/

Apache License 2.0; see LICENSE and NOTICE. Card Craft's MIT notice is kept in
LICENSE-CardCraft.

Designed by Bootdsc, encabulated by Claude.
