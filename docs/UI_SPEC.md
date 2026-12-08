# Dexter's World UI spec

Every screen and overlay of the rebuilt game, at exact logical coordinates on the
480 x 320 canvas. The mockups in `dev/shots/design/` are rendered from these numbers
by `tools/ui-mockups.py` (`python -B tools/ui-mockups.py`); where this text and the
script disagree, fix both. The mockups use a stand-in font and stand-in icons; the
game uses `font5x14.h` and the art engineer's sprites.

| Mockup | Screen |
|---|---|
| 00-boot.png | boot splash |
| 01-loading.png | loading, world generating |
| 02-title.png | title |
| 03-controls-cardputer.png, 04-controls-touch.png | controls, per board |
| 05-credits.png | credits |
| 06-pause.png | pause; drawn before the Settings card, so its rows are the old ones (the native-render scene `pause` is current) |
| 07-death.png | death |
| 08-craft.png, 09-recipes.png, 10-shop.png | craft, recipes, shop |
| 11-hud.png | HUD with every element on (hurt, chat, toast, quest, compass, mining) |
| 12-hud-calm.png | HUD in its normal state: full health, nothing to say |
| 13-console.png | mod console |
| 14-diagnostics.png | diagnostics overlay |
| 15-hud-night.png | HUD at night, legibility check |
| 16-console-diagnostics.png | console and diagnostics together, fps warning |

## 1. Ground rules

- Logical canvas 480 x 320 on every build. The board stores every other column, so
  **every x and every width is even**. A vertical stroke is 2 px wide (one stored
  column); a horizontal stroke can be 1 row. The mockup script asserts this.
- `frameRect` sides are 2 px: the right side of a frame at (x, w) covers x+w-2..x+w-1.
- One font: `font5x14.h`, 10 x 14 cell, proportional, with lowercase. Scale 1 for
  everything except three places that use scale 2: the credits title, "You died" and
  the death score. Text positions below are the top-left of the 14 row cell.
  Measure with `render::textWidth`; never count characters.
- Text over the 3D view: `render::textShadow` (1 px dark shadow, black #000000),
  never a plate. Text on a card: `render::text`, no shadow.
- See-through: `render::dim(x, y, w, h, keep)` only (keep/256 of the light stays). No
  other blending. Images: only the art engineer's logo, item icons and sprites.
- Sentence case everywhere ("Quit to title", not "QUIT TO TITLE"). Numbers in digits.
  No dashes as punctuation in UI text; use a colon or a comma.
- Hue never carries meaning alone. Every state below names its second cue (lightness,
  shape or a word). No red and no blue in UI chrome. Scenery keeps full color.
- Main content gets the most space: in play, HUD elements keep to the corners of the
  top band (rows 0 to 67), the bottom band (rows 242 to 319) and the crosshair; only
  a milestone toast enters the upper middle (rows 62 to 105, 3 s). Everything but the
  points, the crosshair and the hotbar appears only when it has news.

## 2. Theme

### 2.1 Colors

House palette (shared with the author's other projects) plus the few game colors it lacks. RGB565
packing is the foundation's `pack()`.

| Token | Hex | Use |
|---|---|---|
| BG | #0a0a0a | screen ground (boot, loading, title backdrop base) |
| PANEL | #141414 | card fill |
| ROW | #1a1a1a | menu row, key chip, grid cell fill |
| ROW_ON | #1e331e | selected row fill |
| BORDER | #2a2a2a | dividers, progress track |
| LINE | #3a3a3a | card and row outlines, empty recipe cells, console rule |
| FAINT | #5a5a5a | disabled text, the board name on boot, console hint |
| GRAY | #8a8a8a | labels, secondary text, faded chat |
| GRAY_LT | #b0b0b0 | unselected rows, captions, footer action words |
| TEXT | #d0d0d0 | body text |
| TEXT_HI | #e0e0e0 | selected text, numbers in the HUD, selection frames, crosshair |
| GREEN_DK | #2d5a2d | logo extrude (stand-in) |
| GREEN | #5cb85c | selected row outline, progress fill |
| GREEN_GLOW | #7dcf7d | headings, villager names, the row marker, console prompt |
| YELLOW | #ffe066 | errors and warnings only, always with a word or a shape |
| SHADOW | #000000 | text shadow, durability track |
| HEART / HEART_HI / HEART_ED | #f0b4a4 / #fff0e8 / #1a1010 | full heart: fill, highlight, outline |
| HEART_MT / HEART_MT_ED | #3a2c2a / #6a5a58 | empty heart: fill, outline |
| COIN / COIN_HI / COIN_SH / COIN_ED | #ecba38 / #fff0aa / #b8821e / #3c280a | points coin |

TEXT_HI stays under YELLOW in lightness (relative luminance 0.746 against 0.756), so
an error is still the brightest thing on screen. Hearts are a light coral, not red:
full and empty differ by lightness (full 0.50, empty 0.03), so telling them apart
never rests on hue.

### 2.2 Corners

Corners are built from rows of `rect` or `dim`, because columns are 2 px:

- **R4** (cards, rows, HUD plates, selection frames): row 0 inset 4, row 1 inset 2,
  same at the bottom. A filled R4 shape is 5 calls:
  `rect(x+4,y,w-8,1) rect(x+2,y+1,w-4,1) rect(x,y+2,w,h-4) rect(x+2,y+h-2,w-4,1) rect(x+4,y+h-1,w-8,1)`.
- **R2** (key chips, grid cells, recipe rows, bars): row 0 inset 2, same at the bottom.
- The outline of an R4 shape: top and bottom edges from x+4 to x+w-5, 2 px pieces at
  x+2 and x+w-4 on rows 1 and h-2, sides 2 px wide from row 2 to h-3.
- A 2-row frame (selection) is the 1-row outline drawn twice: at (x, y, w, h) and at
  (x, y+1, w, h-2).

Helpers for `ui.cpp`: `roundRect(x,y,w,h,c,r)`, `roundDim(x,y,w,h,keep,r)`,
`roundFrame(x,y,w,h,c,r,rows)`.

### 2.3 Components

- **Card**: R4, PANEL fill, LINE outline. Title, if any, centered at card y+12 in
  GREEN_GLOW.
- **Menu row**: 28 tall, R4. Normal: ROW fill, LINE outline, label GRAY_LT at x+24,
  y+7. Selected: ROW_ON fill, GREEN outline, label TEXT_HI, and the **marker**, a
  right-pointing triangle 6 x 10 in GREEN_GLOW at (x+10, y+9) (columns of height 10,
  6, 2). A value ("On", "Off") is right-aligned at x+w-14 in the label's color.
  Disabled: label FAINT, no marker; the footer says why while it is selected.
  Selected is told by the marker shape, the lighter text and the lighter outline.
- **Key chip**: 20 tall, R2, ROW fill, LINE outline, label TEXT_HI centered at y+3,
  6 px padding, at least 28 wide. Arrow chips draw triangles, not glyphs: up/down
  chip 44 wide with a 12 wide triangle at x+8 and x+24, y+6; left/right chip 44 wide
  with 12 tall triangles at x+10 and x+26, y+4. Labels come from `hal::caps()`, so every board names its
  own keys.
- **Footer hints**: `[chip] action` pairs, 8 px from chip to word, 20 px between pairs,
  action word GRAY_LT at chip y+3, the group centered on the stated x. Shadowed when
  over a backdrop or the 3D view.
- **Selection frame** (hotbar, grid cell, shop cell): 2-row R4 frame in TEXT_HI, 2 px
  outside the cell on every side.
- **Grid cell**: R2, ROW fill, LINE outline.

## 3. Flow and timings

```
boot splash -> title -> Play -> loading -> play
                     -> Controls -> title          (Esc / any back key)
                     -> Credits  -> title          (any key)
play -> Esc -> pause -> Resume | Settings | Mod menu | Controls |
                        New world -> loading | Quit to title
pause -> Settings -> settings -> Esc / Back -> pause (on Settings)
pause -> Mod menu -> console -> Esc -> pause (on Mod menu)
play -> Tab -> craft -> Recipes -> craft
play -> T (keyboards) -> console -> Esc -> play
play -> enter the shop -> shop -> Esc -> play
play -> hp 0 -> death -> Try again -> loading (with a bed slept in: Wake at bed -> play)
```

All screen changes are cuts, except the boot fade. Menus remember nothing across
visits except the title cursor, which returns to Play.

## 4. Screens

### 4.1 Boot splash (00-boot.png)

- BG fill. Title logo art centered horizontally, top at y=116, at most 400 x 64.
  The board name (the `board` string the old title drew, for example
  "Cardputer ADV") centered at y=226 in FAINT, so a tester can see which build is on
  the glass. The title no longer shows it.
- Timing: fades in with `dim` keep 64, 128, 192, 256, 80 ms each, holds 700 ms, then
  the title. Any key skips to the title. Total 1.0 s. No white flash, ever.
- First-time player: sees the name of the game on a dark screen for a second.

### 4.2 Loading (01-loading.png)

- The title backdrop (4.3) and the logo at the title's place (top y=40), so title to
  loading changes only the lower half.
- Stage text centered at y=168, GRAY_LT, shadowed: the world generator's current
  stage name ("Raising hills", "Carving caves", "Planting trees", "Building the
  village", "Lighting"), from the progress callback.
- Bar: track R2 at (120, 192, 240, 8) in BORDER. Fill R2 from x=120, width
  240 * pct / 100 rounded down to even, in GREEN, with its top row
  (122, 192, fill-4, 1) in GREEN_GLOW. The fill is lighter than the track, so the
  bar reads without hue.
- Percent centered at y=208, GRAY, shadowed: "62%".
- Tip at y=290: "Tip" in GREEN_GLOW, 8 px, then one tip in GRAY_LT, the pair
  centered, shadowed. One tip per load, never changing during it. At most 400 px.
- Timing: redraw only when pct changes by 1 or more, at most every 100 ms, so the
  screen does not slow generation. At 100% hold 200 ms, then play.
- First-time player: sees the bar fill and one tip, and waits a few seconds.

### 4.3 Title (02-title.png)

- Backdrop: night sky gradient #0b1118 (y=0) to #1c2632 (y=229), a few stars (2 x 1,
  #6a7078), two layers of blocky hills in 16 px steps (#151e26 far, #0f161a near),
  a grass lip (0, 252, 480, 6) #2e4a26 over dirt (0, 258, 480, 62) #2a1e16 with block
  seams #221810 every 16 px and at y=274, 290, 306. Drawn once per visit, not per
  frame. Using grass and dirt textures from `textures.h` at 2x2 per texel for the
  ground band is allowed.
- Logo art centered, top at y=40, at most 400 x 64.
- Caption centered at y=112, GRAY_LT, shadowed, at most 440 px, one per visit (the
  splash list in `ui.cpp`, rewritten in sentence case now that the font has lowercase
  and punctuation).
- Menu rows (140, 148, 200, 28), (140, 184, 200, 28), (140, 220, 200, 28): Play,
  Controls, Credits. Play is selected on arrival. The browser (`hal::canPickFiles`)
  has a fourth row, Load game, after Play; `ui::titleItems` builds the list.
- "Best 12" at (16, 294), GRAY, shadowed. Hidden when the best is 0.
- Footer hints centered on x=330, y=292, shadowed: [up/down] move, [Enter] choose.
- Keys: up/down move, Enter chooses. Nothing else is needed to start.
- First-time player: sees the logo and "Play" already lit, reads "Enter choose",
  presses Enter. Nothing needs setting up first.

### 4.4 Controls (03-controls-cardputer.png, 04-controls-touch.png)

- Title backdrop dimmed (keep 96). Card (16, 10, 448, 300) titled "Controls"; the
  board name right-aligned at x=450, y=22, GRAY.
- Rows in two columns, the left filled first, ceil(n/2) per column. Column x:
  bx = 20 and 232; the right column moves right, to an even x, when a chip there
  would come within 12 px of the label beside it (the touch pad's wide names).
  Row y = 48 + pitch * r, pitch 34, or 182 / (per - 1) when a column holds more
  than six rows (the Cardputer's sixteen take 26). Chip right edge at bx+76; action
  at bx+88, y+3, TEXT. No label passes x=456.
- Divider (32, 258, 416, 1) BORDER. Footer hints centered on 240 at y=274:
  [back key] back.
- Keyboard rows, from `hal::caps()`: [up/down] Move, [left/right] Turn, [look keys]
  Look up/down, Run and Fly rows where the board has them, Jump, [T] Mod menu,
  [act] Mine, [build] Build, [1-0] Pick a slot, [- +] Cycle items, [drop] Drop,
  [craft] Craft, [Enter] OK, recenter, [Esc] Pause, back (on the Cardputer the `
  key, which carries Esc on the keycap).
- Touch rows, used when the page is a touch page (`document.body` has the class
  `touch`), names from `web/shell.html`: [up/down] Move, [left/right] Turn,
  [LOOK] Up, down, [JUMP] Jump, [CMD] Mod menu, [MINE] Mine, [BUILD] Build, [BAR] Tap
  a slot, [DROP] Drop, [CRAFT] Craft, [OK] OK, recenter, [PAUSE] Pause, back. The
  footer chip is [PAUSE].
- The arrow chips need either arrow glyphs 0x18 to 0x1B in `font5x14.h` or the drawn
  triangles of 2.3; the mockup draws triangles.
- First-time player: reads every binding of the board in hand at once, no scrolling.

### 4.5 Credits (05-credits.png)

- Title backdrop dimmed (keep 150). Exactly these lines, in this order, centered:
  1. "DEXTER'S WORLD", scale 2, GREEN_GLOW, y=84
  2. "Designed by Bootdsc, encabulated by Claude.", TEXT, y=146
  3. "Based on Card Craft by REZOR (MIT license)", GRAY_LT, y=170
  4. "Made for Dexter", TEXT, y=212
- No other text, no other names, no footer. Any key returns to the title.
- Line 2 has 43 glyphs and must fit on one row inside 456 px. At the font's own
  spacing it is 464 px; its five word gaps are drawn 6 px wide instead of 8, which
  makes it 454 px, centered (`ui::creditLineWidth`). The text itself is exactly the
  line above. Never wrap or shorten a credit line.
- Static: no scrolling, no timer.
- First-time player: reads four lines and presses any key to go back.

### 4.6 Pause (06-pause.png)

- The frozen 3D view under `dim(0, 0, 480, 320, 96)`; the HUD is not drawn. The
  world does not move while the card, Settings or the console opened from it shows.
- Rows, in order: Resume; Settings; Mod menu; Controls; New world; Quit to title.
  The browser (`hal::canPickFiles`) adds Save game and Load game after Resume,
  eight rows in all. Built by `ui::pauseItems`.
- Save game hands the run to the player as a file and stays on the card; Load game
  opens the browser's file picker. What came of either is one line of words in a
  note over the top of the page for 5 s (`shell.html` `#note`), never a color alone.
- Card x=96, w=288 (the footer, "[up/down] move [Enter] choose", is 262 px). With n
  rows, body = 28n + 4(n-1), card height h = body + 84, top = (320 - h) / 2 rounded
  to even. Seven rows: h=304, top=8. Six rows: h=272, top=24. Five rows: h=240,
  top=40.
- Title "Paused" at top+12. Row i at (108, top + 40 + 32i, 264, 28). Footer hints
  centered on 240 at top + 52 + body: [up/down] move, [Enter] choose.
- Enter: Resume plays on; Settings opens 4.6a; Mod menu opens the console (6) over
  the frozen world, and Esc there comes back to this card with Mod menu selected;
  Controls opens 4.4 over the world; New world goes to loading; Quit to title goes
  to the title. Esc resumes. Arrival selects Resume; back from Settings selects
  Settings.
- First-time player: sees Resume lit and presses Enter or Esc to get back.

### 4.6a Settings (no mockup; native-render scenes settings-sound to settings-own-music)

- The pause card's look, in its place: the same dim, card and row geometry (4.6),
  titled "Settings". The screen stays the pause screen, so Esc is one level up.
- Rows, built by `ui::settingsItems`, values right-aligned in each row:

| Row | Value | Shown |
|---|---|---|
| Sound | On, Off | always |
| Music | On, Off (the day tune, `sfx::musicSet`) | always |
| Draw distance | Auto, 12, 16, 20, 24, 28, 32, 40 | always |
| Turn speed | Slow, Normal, Fast (0.75, 1, 1.35 times the turn tune) | always |
| Diagnostics | On, Off | dev build, without the two file rows |
| Your pictures | None, or the count | browser (`hal::canPickFiles`) |
| Your music | Off, or the track count | browser (`hal::canPickFiles`) |
| Back | none | always |

  Board: 5 rows (6 in the dev build). Browser: 7 rows.
- Footer for the selected row: [up/down] move, then [left/right] change on a row with
  a value (Sound to Diagnostics), [Enter] choose on the others.
- Left and right step a value and stop at both ends; a toggle flips either way.
  Enter toggles, opens the page's file picker (Your pictures, Your music; with music
  of his own playing, Enter or a step turns it off), steps a value forward and round
  to the start after the last, or on Back returns. Esc and Back return to the pause
  card with Settings selected. A distance set from the console between two steps
  (18) steps to its neighbor.
- Each value applies at once and the board saves it as it changes, in Preferences
  (namespace of `NVS_NS`): `snd2` (bool), `music` (bool), `dist` (int, 0 for Auto),
  `turn` (int, 0 to 2), `diag` (bool, dev build). The browser keeps them in memory
  for the page's life only: no cookies, no storage.
- Arrival selects Sound.
- First-time player: sees Sound lit with "On" beside it, reads "[left/right]
  change", and steps through the rows; Esc goes back.

### 4.7 Death (07-death.png)

- The 3D view as it was, under `dim(0, 0, 480, 320, 72)`. Card (100, 52, 280, 216).
- "You died", scale 2, TEXT_HI, centered at y=66 (not red).
- "Fell on night 3", GRAY_LT, y=106.
- The score, scale 2, GREEN_GLOW, y=130; "score", GRAY, y=162.
- y=186: a new record shows a 14 x 13 star in COIN, 8 px, then "New best" in TEXT_HI,
  the pair centered; otherwise "Best 12" in GRAY, centered.
- One button, (160, 220, 160, 28), "Try again", selected. Enter starts a new run
  (loading screen). One action, one control. After sleeping in a bed the same
  button reads "Wake at bed" and Enter wakes the player there, same world.
- First-time player: reads the score and presses Enter to play again.

### 4.8 Craft (08-craft.png)

- The 3D view under `dim(0, 0, 480, 320, 128)`. Hearts and hotbar stay drawn (they
  sit below the card). Card (96, 12, 288, 236) titled "Craft".
- 2 x 2 grid: cells 40 x 40 at (124 + 46c, 50 + 46r); block icon 24 x 24 at +8, +8.
- Arrow: right triangle 8 x 16 at (226, 85) in GRAY_LT.
- Result cell (254, 69, 48, 48), icon 24 x 24 at (266, 81). Craftable: TEXT_HI 2-row
  outline, icon at full light, quantity "x4" at (306, 99) in TEXT. Not affordable:
  LINE outline, icon dimmed to 110/256, quantity in GRAY.
- Cursor: selection frame around the focused cell, (cx-2, cy-2, 44, 44), or around
  the result, (250, 65, 56, 56), or the Recipes row is selected.
- Line under the grid, centered at y=140: craftable "Stone pick" TEXT_HI; short of
  materials "Stone pick: need more" GRAY; right items, wrong layout
  "Stone pick: wrong shape" GRAY_LT; nothing "No recipe" GRAY. The words carry the
  state.
- Recipes row (140, 170, 200, 28). Footer hints centered on 240 at y=214:
  [Enter] make, [back key] back.
- First-time player: sees the four empty squares, the arrow and a lit square, places
  materials with Enter and reads the name of what they make.

### 4.9 Recipes (09-recipes.png)

- The 3D view under `dim(0, 0, 480, 320, 128)`, hotbar drawn. Card (40, 12, 400, 244).
  "Recipes" centered at y=20 in GREEN_GLOW; position "3/18" right-aligned at x=424,
  y=20, GRAY.
- Six rows, row k at (52, 44 + 30k, 372, 28), R2. Normal: ROW fill. Selected: ROW_ON
  fill and GREEN outline.
- In each row: the recipe's shape as a 2 x 2 of 12 x 12 cells at
  (60 + 14c, y + 2 + 12r), each the ingredient's 16 x 16 item art sampled down to
  12 x 12, an empty cell drawn as a LINE outline; a right triangle
  6 x 10 at (92, y+9); the output icon 24 x 24 at (106, y+2); then at x=140, y+7 the
  quantity "x4" (only above 1) and 8 px later the name.
- Not affordable: icons at 110/256, name GRAY, triangle FAINT. Affordable: name TEXT,
  TEXT_HI when selected.
- More rows above or below: an 8 wide triangle in GREEN_GLOW at (428, 46) pointing up,
  or at (428, 218) pointing down. The list window follows the cursor and stops at
  both ends.
- Footer hints centered on 240 at y=230: [Enter] fill the grid, [back key] back.
- First-time player: scrolls a list of pictures, sees which ones are lit, and copies
  a shape into the grid with Enter.

### 4.10 Shop (10-shop.png)

- Its own room: plank wall rows 12 tall, #62482c and #5a4228 alternating, seam row
  #3a2a18, vertical seams every 64 px; stone floor from y=196, #4a4a4c with seams
  #3a3a3c every 16 rows. Textures from `textures.h` may replace the flat fills.
- "Shop" at (24, 10), GREEN_GLOW, shadowed. Points right-aligned at x=456, y=10,
  TEXT_HI, shadowed, the coin 12 x 12 at (456 - w - 16, 11).
- Items, 5 per row, cell (24 + 88c, 34 + 84r, 80, 76), `roundDim` keep 96. Icon
  24 x 24 at (x+28, y+10); a tier badge digit at (x+52, y+24), TEXT_HI, shadowed (the
  pickaxes share a shape). Shelf (x+8, y+40, 64, 4) #96703c over (x+8, y+44, 64, 2)
  #463218. Price at y+54: coin at y+55 then 4 px then the number, centered on x+40;
  TEXT_HI when affordable, GRAY and icon at 110/256 when not. Owned items show
  "Owned" in GRAY_LT instead of a price. Up to 10 items; more needs a second page.
- Selected cell: selection frame (x-2, y-2, 84, 80).
- Detail card (24, 206, 432, 70): name y=214 TEXT_HI, description y=232 GRAY_LT,
  status y=250, centered: "Enter to buy" TEXT; "Need 40 more points" GRAY; "Owned:
  Enter to take" TEXT; "On your bar" GRAY.
- Footer band `dim(0, 284, 480, 36, 96)`, hints centered on 240 at y=292:
  [left/right] pick, [Enter] buy, [back key] leave.
- First-time player: sees prices next to coins, the lit cell and the words under it,
  and buys with Enter.

## 5. In-play HUD (11-hud.png, 12-hud-calm.png, 15-hud-night.png)

Drawn after the 3D view, the hand and the particles, in this order. Everything is
shadowed text or `dim` plates; nothing opaque except icons. CY below is
`raycast::crosshairRow()` (150 in the mockups).

| Element | Place | When |
|---|---|---|
| Chat | x=8, y=6 + 16k, at most 3 lines, 296 px wide | while a line is live |
| Points | number right-aligned at x=472, y=6; coin at (472-w-16, 7) | always |
| Quest | "n/N" right-aligned at 472, y=24 TEXT_HI; tracker text right-aligned 8 px left of it, GRAY_LT | while a quest is active |
| Compass | dial `roundDim(448, 44, 24, 24, 96)`; distance "38 m" right-aligned at 442, y=49 GRAY_LT | while a compass is owned |
| Toast | plate `roundDim(x, 62, w, 44, 72)`, centered | 3 s per milestone |
| Crosshair | center (241, CY) | always in play |
| Mining bar | (224, CY+14, 34, 4) | while the aimed block takes damage |
| Item name | centered, y=242, TEXT_HI, at most 260 px | 1.5 s after the selected slot changes |
| Hearts | (80 + 20i, 262), 18 x 16 each, 10 | while hp < maxHp, and 2 s after healing to full |
| Hotbar | slots (80 + 36i, 282, 32, 32), 9 | always |

- **Chat**: "Name:" in GREEN_GLOW, 6 px, the line in TEXT. A line is live 6 s, then
  1 s with both parts in GRAY, then gone. Newest at the bottom. Longer than 296 px:
  wrap once at a space, the second row indented 8 px; it counts as a line. The name
  is a word, so the green is decoration only.
- **Points**: the 12 x 12 coin (6 x 6 pattern, 2 rows per pattern row) and the number
  in TEXT_HI.
- **Quest**: tracker text from the game ("Logs for Mira") and its count. A finished
  quest shows "4/4" until it is handed in.
- **Compass**: the arrow points to home relative to the facing, in 8 steps of 45
  degrees: 8 small arrow sprites 16 x 16 (art engineer) or lines of 4 x 3 rects, in
  TEXT_HI, centered in the dial. Distance in whole blocks with " m".
- **Toast**: w = 44 + the wider of the two texts + 14, rounded up to even;
  x = 240 - w/2, even. Icon 24 x 24 at (x+10, 72); "Milestone" GREEN_GLOW at
  (x+44, 69); the milestone text TEXT_HI at (x+44, 85). One at a time, queued, 300 ms
  between. Appears and leaves as a cut.
- **Crosshair**: horizontal arms (230, CY, 6, 1) and (246, CY, 6, 1); vertical arms
  (240, CY-9, 2, 6) and (240, CY+4, 2, 6); TEXT_HI over a SHADOW copy of each arm at
  +2, +1. The center stays open so the aimed block shows.
- **Mining bar**: `roundDim(224, CY+14, 34, 4, 64, R2)`, then fill
  `rect(224, CY+14, 34 * aimDamage / 255 rounded down to even, 4, TEXT_HI)`. Length
  carries the meaning.
- **Hearts**: full = HEART fill, HEART_HI highlight, HEART_ED outline; empty =
  HEART_MT fill, HEART_MT_ED outline (pattern in `ui-mockups.py`, `HEART_ROWS`,
  9 x 8 cells of 2 x 2). With maxHp above 10, show 10 and the rest as "+n" at
  (282, 263) TEXT_HI shadowed.
- **Hotbar slot**: `roundDim` keep 110 when it holds something, 150 when empty. Icon
  24 x 24 at (sx+4, 286). Count right-aligned at sx+30, y=300, TEXT_HI, shadowed,
  only above 1, measured with tw(): digits up to 999, thousands as "1k" to "9k", so
  no count reaches the slot on its left. Tools: durability bar (sx+4, 309, 24, 2), SHADOW track, fill GRAY_LT
  proportional to what is left, YELLOW below 25% (shorter and brighter). Special
  items keep their badge letter at (sx+22, 296). Selected slot: selection frame
  (sx-2, 280, 36, 36). The touch build's tap (`dw_tap(x, y)` from `shell.html`)
  hit-tests these same slot rects, widened by the 4 px gaps so every tap on the bar
  picks a slot: slot i covers x 78 + 36i to 113 + 36i, rows 280 to 319.
- **Calm state** (12-hud-calm.png): full health, no chat, no quest, no compass: the
  view shows only the points, the crosshair and the hotbar. That is the default look.
- Console open: chat, points, quest, compass and toasts are not drawn (the console
  covers them); hotbar, hearts and crosshair stay.
- First-time player: sees the world, a cross in the middle, a row of slots at the
  bottom with the selected one framed, and the coin; text appears only when someone
  speaks or something happens.

## 6. Mod console (13-console.png)

- Opens with T in play on keyboards (Cardputer and PC), and from the Mod menu row of
  the pause card in every build; on touch pages `shell.html` focuses a hidden text
  input so the iPad keyboard comes up. Available in every build. The world is drawn
  behind it (it is see-through) and stands still while it is open: no tick, no
  movement, no Buttons read.
- Esc closes it. Opened from the pause card, Esc returns to the pause card with Mod
  menu selected; opened with T, to play. A command that starts a new world goes to
  loading either way.
- Area: rows 0 to 143 (45% of 320). `dim(0, 0, 480, 144, 48)`, then the input strip
  `dim(0, 118, 480, 25, 160)`, then the rule `rect(0, 143, 480, 1, LINE)`.
- Log: 7 lines at (8, 6 + 16k), newest at the bottom, 64 lines kept, older ones
  scroll off. Echoed commands "> give apple 5" in GRAY; results in TEXT; errors begin
  with "error:" and are YELLOW. The first open shows "Type help for the commands." in
  GRAY.
- Input: ">" in GREEN_GLOW at (8, 124); typed text TEXT_HI at (22, 124); caret
  `rect(22 + w + 2, 124, 2, 14, TEXT_HI)`, 500 ms on, 500 ms off, solid while typing.
  While the input is empty, "Tab completes" in FAINT right-aligned at x=472, y=124.
  Text longer than 440 px scrolls left so the caret stays visible.
- Keys: every key types; Enter runs; Del deletes; Tab completes a command or item
  name; Esc (the ` key) closes; Fn+; and Fn+. walk the history (32 entries) on the
  Cardputer, up and down arrows on the PC. The HAL has to hand over typed characters
  while the console is open (Cardputer: `Keyboard.keysState().word`, `.del`,
  `.enter`; web: `keydown` key values).
- Commands come from the game engineer (give, time, tp, spawn, kill, heal, god,
  points, new run, help). Each prints one result line or one error line.
- First-time player (the owner): presses T, reads "Type help for the commands.",
  types help.

## 7. Diagnostics (14-diagnostics.png)

- Dev build only. Toggled by the Diagnostics row of Settings (4.6a) or the
  console's diag; the setting survives a reboot.
- Plate `roundDim(4, 146, 140, 116, 64)`, at the left edge above the hearts row. It
  stays clear of the chat, the toasts, the console (rows 0 to 143) and the hearts
  and item name (from y=262). Nothing else moves when it is shown.
- Eight rows at y = 150 + 14k. Label GRAY at x=12; value TEXT_HI right-aligned at
  x=136, which keeps the widest pair, "touch" and "ready", 10 px apart.

| k | Label | Value | Meaning |
|---|---|---|---|
| 0 | fps | "24.6" | frames per second |
| 1 | draw | "31 ms" | 3D plus HUD into the buffer, per frame |
| 2 | wait | "9 ms" | how long present() blocked, waiting for the previous field's transfer; the transfer itself runs beside the next frame's drawing |
| 3 | field | "1" | the field last sent, 0 or 1 |
| 4 | tail | "12" | tail rows in use |
| 5 | heap | "41 k" | free heap, KB |
| 6 | dist | "24" | draw distance, blocks |
| 7 | touch | "ready", "none" | `hal::touchReady()`: the board's touch panel answered |

- Values are averages over 500 ms and refresh every 500 ms, so they can be read. A
  gap over 1 s between frames (a still screen left on the glass) is not counted.
- fps under 24: the value in YELLOW followed by "!" in YELLOW (brightness and a
  shape), right-aligned at x=136 as one string (16-console-diagnostics.png).
- Reviewer: sees the frame rate and where the time goes, in a spot that the 3D view
  can spare, with the console open or closed.

## 8. Board notes

- Still screens (title, controls, credits, pause and Settings, death, the world
  ender's sign) are drawn until both interlaced fields carry the picture, then left
  on the glass: no drawing and no present() until a key goes down or something they
  show changes (cursor, value, the browser's files, the touch page). `app::stillKey`
  is that list. The browser keeps its framebuffer, so its loop needs no change.
- The HUD costs per frame: 9 slot dims of 16 x 32 stored pixels, about 40 glyphs in
  the calm state, under 200 with every element on. The console's dim, 240 x 144
  stored pixels, is the costliest item and runs only while the console is open.
- Each interlaced field rewrites its own rows, so 1-row strokes (crosshair arms,
  outline edges, shadows) are refreshed every other field. That is expected, not a
  defect.
- Nothing in this spec needs a new render primitive. The rounded shapes, triangles,
  hearts and coin are built from `rect` and `dim` in `ui.cpp`.

## 9. Checklist

Implementer ticks while building, reviewer ticks against the glass and the mockups.

- [ ] Every x and width passed to a primitive is even (the mockup script's assert is
      the model; add the same assert in the dev build).
- [ ] All text is `font5x14.h`, sentence case, measured with `textWidth`; scale 2 only
      for the credits title, "You died" and the death score.
- [ ] Text over the 3D view is `textShadow`; no opaque plate behind HUD text.
- [ ] Colors match the table in 2.1; no red or blue in UI chrome; YELLOW only for
      errors and warnings, with a word or a shape.
- [ ] Every state has a second cue: selected row (marker, lighter text and outline),
      hearts (lightness), affordable (dimmed icon and words), errors ("error:"), low
      durability (length), fps warning ("!").
- [ ] Boot splash: logo, board name, 1.0 s with fade, any key skips, no white flash.
- [ ] Loading: stage text, bar, percent and one tip; redraw at most every 100 ms;
      driven by the world generator's progress callback.
- [ ] Title: logo, caption, Play / Controls / Credits at the stated rows, Play
      selected on arrival, best score hidden at 0, footer hints.
- [ ] Controls: shows the board in use (Cardputer keys on the board, touch buttons on
      the iPad), every binding visible at once, nothing overflows the card.
- [ ] Credits: exactly the four lines in order, no other names or text, line 2 on one
      row, any key returns.
- [ ] Pause: the six rows in order in every build, Esc resumes, Mod menu returns to
      the card on Esc, Settings returns to the card on Esc or Back.
- [ ] Settings: Diagnostics only in the dev build, the file rows only in the browser,
      left and right stop at the ends, values saved on the board only.
- [ ] Death: no red, score, new best or best, one control: "Try again", or "Wake at bed" after sleeping in a bed.
- [ ] Craft: grid, arrow, result, the four line states, Recipes row, hearts and hotbar
      visible under the card.
- [ ] Recipes: six rows with the shape, output and name; unaffordable rows dimmed;
      scroll triangles only when there is more.
- [ ] Shop: prices with coins, owned items, tier badges, detail card statuses, footer.
- [ ] HUD calm state shows only points, crosshair and hotbar.
- [ ] Chat timing 6 s plus 1 s faded, 3 lines, names in GREEN_GLOW with a colon.
- [ ] Hearts appear only while hurt (and 2 s after healing), at the stated place.
- [ ] Hotbar counts only above 1, 1000 and up as "1k".."9k", none into the next slot; durability bars on tools; selection frame; a tap on
      the bar in the browser picks the slot under the finger.
- [ ] Item name shows 1.5 s after a slot change.
- [ ] Toast 3 s, queued, never over the chat or the crosshair.
- [ ] Quest tracker and n/N right-aligned under the points; compass only when owned,
      8 directions, distance in m.
- [ ] Crosshair centered on `crosshairRow()`, open center, shadowed; mining bar under
      it.
- [ ] Console: T opens (Pause row on touch), top 45%, see-through, log colors, caret
      blink, history, Tab completion, Esc closes, HUD text hidden while open.
- [ ] Diagnostics: dev build only, toggled from pause, seven rows in the plate at
      (4, 146), values every 500 ms, fps under 24 flagged with "!", clear of chat,
      toasts, console, hearts and item name.
- [ ] Static screens do not redraw at frame rate; HUD stays inside its budget (fps at
      24 or above with every HUD element on, measured on the glass).
- [ ] Screenshots of every screen at 1256 x 844 and 1920 x 1080 (browser) and on the
      glass compared with the mockups in `dev/shots/design/`.
