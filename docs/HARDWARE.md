# Hardware

M5Stack Cardputer ADV (StampS3, ESP32-S3FN8, 8 MB flash, no PSRAM) and a
black "3.5 TFT SPI 480x320 V1.0 Capacitive Touch" board. lcdwiki lists that
board as ST7796 with FT6336U touch. The touch is not used.

The Cardputer's own 1.14" screen is switched on by the M5 library along with
the keyboard and speaker, then put out. Nothing draws to it.

## Wiring

| Cardputer ADV EXT | 3.5" board |
|---|---|
| 5VOUT | VCC |
| GND | GND |
| G5 | LCD_CS |
| G3 | LCD_RST |
| G4 | LCD_RS |
| G14 | SDI(MOSI) |
| G40 | SCK |
| G13 | LED |
| G39 | SDO(MISO) |

G13 is the header pin directly opposite MISO. M5Stack's Cardputer ADV page
calls it UART_TX and their Mesh Kit page calls it UART_RX, so go by position.

CTP_SCL, CTP_RST, CTP_SDA, CTP_INT and SD_CS stay unwired, and the screen's own
SD slot stays empty. A card there would sit on the same SCK, MOSI and MISO with
nothing holding its chip select high.

G40, G14 and G39 are also the Cardputer's microSD bus. The game never opens
the card, so the screen has that bus to itself. G8 and G9 are on the header
too and are taken: keyboard, IMU and audio codec share them.

## What the panel needed

Found on the first unit, 2026-11-14.

| Symptom | Fix |
|---|---|
| ID registers do not answer (04h reads FFFFFFFF, D3h 00BEFF00) | ST7796 is named in the firmware, not probed |
| Colours a photo negative | Inversion on: the glass is IPS |
| Upside down at rotation 5 | Rotation 7 |
| Mirrored top to bottom with LovyanGFX's ST7796 init | B6h second byte 0x02, not 0x22 (SS clear) |

The init list is in src/hal/panel_st7796.hpp.

## The bus

SPI2 at 40 MHz, 16-bit colour. A full frame is 307,200 bytes, 61.4 ms on the
wire. That is most of a frame, so src/render/frame.cpp works to keep it busy
while the next frame is drawn, and to skip what has not changed. The frame
tail it uses is sized from free memory at boot; the dev build shows how many
rows it got on the title screen (TAIL n/160).

40 MHz is the most the ESP32-S3 drives this bus at, and LovyanGFX's default
for the controller. `-D DW_SPI_HZ=...` in platformio.ini can lower it for long
wires.

The header has no TE (tearing effect) line, so writes cannot follow the
panel's scan, and fast turns can show a tear.
