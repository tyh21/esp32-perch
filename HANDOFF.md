# HANDOFF — Lyrebird for Waveshare ESP32-S3 boards

Current state only. This edition supports five ESP32-S3 boards through
PlatformIO envs (`waveshare-amoled-2-16`, `waveshare-lcd-1-85c`, `waveshare-lcd-3-5b`,
`waveshare-rlcd-4-2`, `handheld-14h`)
and still drops Fire/CoreS3, M5Unified and their media/flasher variants.

## Multi-board layout

Board differences live in a single compile-time branch of `include/board_config.h`
(`BOARD_LCD35B`, `BOARD_LCD185C`, `BOARD_RLCD42`, `BOARD_LCD14H`, default AMOLED).
Everything else keys off the globals it exports: `board::LCD_*`, `board::TP_*`,
`board::SD_*`, `LYREBIRD_HAS_SDMMC` and `LYREBIRD_PA_CTRL_PIN`.

| env | panel | touch | storage | notes |
| --- | --- | --- | --- | --- |
| `waveshare-amoled-2-16` | CO5300 480×480, SPI3 | CST9220 | TF on SPI2, `SdFat` + USB font push | baseline |
| `waveshare-lcd-1-85c` | ST77916 360×360, SPI2 | CST816 on `0x15` | SDMMC 1-bit | TCA9554 EXIO1/EXIO2 resets |
| `waveshare-lcd-3-5b` | AXS15231B 480×320, SPI2, LEDC backlight | AXS15231B on `0x3B`, two contacts | SDMMC 1-bit | gesture-only input |
| `waveshare-rlcd-4-2` | ST7305 400×300 mono, SPI, no backlight | none | none | KEY/BOOT keys only |
| `handheld-14h` | ST7789 320×240, SPI3 40 MHz, GPIO42 backlight (on/off) | FT5x06 on `0x38`, two contacts | SDMMC 1-bit | CS + PA_EN on PCA9557 `0x19` |

### LCD-3.5B specifics

- Panel is natively 320×480 and the controller is kept at **rotation 0**. Hardware
  rotation 1 (`MADCTL = MX|MV`) renders black on this panel, and the vendor ESP-IDF
  reference project (`esp32-s3-webradio-podcast`) also avoids MADCTL rotation.
- **The UI is composed in a full-screen PSRAM canvas and pushed as ONE bitmap per
  frame.** `boardDisplayBegin()` allocates a 320×480 `PsramCanvas` (307200 bytes, octal
  PSRAM) at rotation 0 — the panel's own geometry, so `Arduino_Canvas::flush()` becomes a
  plain full-frame `draw16bitRGBBitmap(0, 0, fb, 320, 480)` with no transposition anywhere.
  `displayGfx()` returns that canvas, `displayFlush()` calls its `flush()`, and
  `galaxyInit()` composites its band INTO it via `displaySurface()`.
- **Why: sub-rectangle blits do not address the panel correctly.** Drawing the UI straight
  to the panel as separate regions (320×78 header, 306×236 band, 320×148 card bar) put every
  region at the TOP of the screen instead of at its own Y offset — the characterising
  symptom of a partial-address-window write going wrong. Hardware confirmed it twice: the
  earlier landscape build, which pushed one full-frame bitmap, filled the whole screen
  correctly; and this portrait full-frame canvas fixed it immediately. Both init tables
  (`LYREBIRD_35B_VANILLA` 0 and 1) produced the identical wrong picture, which is how the
  init table was ruled out. **Do not go back to per-region blits on this board** — if a
  region needs updating, redraw into the canvas and flush the frame.
- The cost is one 307200-byte PSRAM buffer plus ~19 ms per full-frame transfer at 32 MHz
  (307200 bytes). Measured frame rate stays usable with the two glyph caches below in
  place; before that fix the same full-frame path crawled at 2 fps, which is what made the
  portrait-direct path look attractive in the first place.
- **Canvas argument order is a trap** (kept here because the same mistake is easy to make
  again if a rotated surface is ever reintroduced). `Arduino_Canvas(w, h, output, x, y, r)`
  takes the *raw panel* dimensions and then applies rotation, and `setRotation(1)` swaps
  `_width`/`_height`. A 480×320 logical landscape surface on this 320×480 panel is built as
  `PsramCanvas(320, 480, &s_gfx, 0, 0, 1)`; passing `(480, 320, r1)` yields a 320-wide
  stride with 480-wide drawing and writes past the framebuffer. `PsramCanvas` now has a
  single 6-argument constructor: an implicit "draw to the panel" overload made
  `new PsramCanvas(W, H, 0, 0, 0)` ambiguous and silently picked the wrong one.
- `galaxyInit()` builds the band canvas with `&displaySurface()` as its output, so the band
  is drawn into its own PSRAM buffer at the band's coordinates and composited into the
  full frame that `displayFlush()` pushes. On the other two boards `displaySurface()` is
  the panel itself, so their behaviour is unchanged.
- **Two glyph caches, not one (the 2026-12-01 low-fps fix).** `cachedGlyph()` used to
  serve only `size == 2`; every other size rendered on the fly through
  `FT_Load_Char(FT_LOAD_RENDER)`, which costs ~31 ms per glyph on this board. The
  portrait readout line is size 1 (`readSize = 1`, 12 px) and changes at up to ~25 Hz,
  so the UI spent up to ~640 ms per second in `uiFrame()` and dropped to 1–2 fps
  whenever any voice was active (measured: `loop: n=2 ... ui=637 ms glyphs=20`).
  `chinese_text.cpp` now keeps a separate `s_glyphCache1[64]` filled at
  `fontPixels(1)`, with its own `s_cache1Height`/`s_cache1Baseline`; `renderText()` and
  `chineseTextWidth()` both route through `cachedGlyph()`, so widths and bitmaps stay
  consistent. After the fix: 23–25 fps with voices active, `glyphs=0` in the diag log,
  `ui` down from 637 ms to 6–15 ms. `ensureGlyphCache()` builds both caches from the
  same character set, so nothing renders on the fly unless a glyph is genuinely missing.
- Diagnostic counters (enabled with `-DLYREBIRD_GALAXY_DIAG=1`): `loop:` lines carry
  `n` (loops/s), `touch`/`chorus`/`chrome`/`frame`/`ui` (average ms per loop) and
  `glyphs` (on-the-fly FT renders per second, from `g_fontGlyphRenders` in
  `chinese_text.cpp`). `uiInit()` prints an `ui layout:` line with every region's
  coordinates so band/header overlap can be read straight off the log.
- Portrait layout, from `src/ui.cpp` (BOARD_LCD35B branch): header 0–78 (centred size-3
  name with a volume percentage at the top right; second line slot/state left,
  voices/DSP right), volume bar 78–84, band 86–364 (308×278), three-zone card bar
  372–480 (108 px tall). `s_headPixels` is sized from `board::LCD_WIDTH`, not a
  hard-coded 480. The band was deliberately given the 40 px the card bar gave up: the
  galaxy's `pixelScale` is `min(w/310, h/147)` and this width binds first (306/310), so
  extra height lengthens the star field instead of shrinking it. `TOUCH_HIT_Y` in
  `board_config.h` tracks the card bar (now 426, the middle of 372–480).
- The volume bar is drawn **outside** the header buffer on purpose: `flushHeader()`
  re-blits the whole header on every readout change and would otherwise erase the bar.
- Header budget is checked against the renderer's line boxes (size1 ≈ 17 px, size2 ≈ 30,
  size3 ≈ 49) because `chineseTextDrawBuffer()` drops any glyph run where
  `y + lineHeight > bufferHeight`. 4+49 = 53 and 56+17 = 73 both fit inside 78.
- The panel bus runs at **32 MHz** (`s_gfx.begin()` with no argument —
  `Arduino_AXS15231B::begin()` defaults to 32 MHz and its source calls that the maximum
  supported speed). Forcing 40 MHz corrupted init/pixel writes and produced a black panel.
- Backlight is switched on immediately after a successful `begin()`, before any drawing,
  matching the vendor `08_gfx_helloworld` sketch. Leaving it at 0 until the end of
  `boardDisplayBegin()` made the self-test image look black.
- Power-up order is AXP2101 (ALDO1 = 3.3 V) → TCA9554 reset pulse → panel init. Reversing
  it gives a lit backlight with no image.
- `include/axs15231b_35b_init.h` is the vendor init table with `0x29` (DISPON) plus a
  20 ms delay appended, because `tftInit()` never sends DISPON.
- Backlight is LEDC timer 0, 5 kHz, 10-bit; `displaySetBrightness()` maps 0..255 onto
  0..1023.
- Reset goes through TCA9554 EXIO1 only. `tcaSetPin1Output()` does a read-modify-write
  on the config and output registers, because the chip replaces the whole port on every
  write. This mirrors the factory ESP-IDF sequence (`set_dir(PIN_1, OUTPUT)` → 0 →
  100 ms → 1 → 200 ms). EXIO0 is deliberately never driven: the vendor firmware does not
  touch it either, and the Arduino demo's extra high pulse before the low one is not
  reproduced.
- Touch reports native RAM coordinates (portrait), which now match the UI's logical
  frame one-to-one, so `TP_SWAP_XY = false`, `TP_MIRROR_X = false`, `TP_MIRROR_Y = false`
  (pass-through). These are theory until the four corners are tapped on hardware; the
  flags are constants in `board_config.h` so one can be flipped without touching code.
  Hot zones: `TOUCH_HIT_Y = 400`, `TOUCH_SPLIT_X = 106`.
- Readout text uses size 1 with `NAME_MAX_W 240`; the 78 px header cannot fit a size-3
  name plus a size-2 sub-line, and a right-aligned size-2 string would start at a
  negative x and be dropped by `chineseTextDrawBuffer()`.
- `src/galaxy.cpp` has a temporary `LYREBIRD_GALAXY_DIAG` switch (default 0) that latches
  per-second peaks and prints one `galaxy diag:` line a second:

  ```
  galaxy diag: 23fps voices=3 loud=2 species=2 live=2 in=87 out=0 lit=14406/72216 band=306x236 scale=1.60 pitch=41 yaw=205
  ```

  The first field is **fps** (frames in the last second). `in`/`out` are live points that
  project inside / outside the band: `live>0` but `in=0` means the threads exist and the
  camera is simply not looking at them, a different bug from `live=0`. `pitch`/`yaw` are
  degrees, so the drift can be seen moving. One silent frame after boot always reads
  `lit=0`, so a single sample is not evidence of a blank band. `msf` is the average whole
  frame time including the band flush; it was a steady ~24 ms whether the loop ran at
  24 fps or 2 fps, which is what ruled the band renderer out of the low-fps hunt.
- **Camera drift advances by elapsed time, not frame count.** It used to add a fixed
  `0.04 s` worth of rotation per frame on the assumption the loop kept 25 Hz. On this
  board it did not, so pitch crept forward a few thousandths of a radian per second and
  the corpus stayed at its boot pose with most anchors off the top of the band. `dt` is
  now measured from `millis()` and clamped at 0.25 s, so a stall cannot snap the camera
  through a quarter turn in one frame.
- No PA enable pin; ES8311 drives the speaker directly, so `LYREBIRD_PA_CTRL_PIN` is -1
  and the audio driver compiles the PA calls out.
- SDMMC boards read the font from the card and do not compile `font_receiver.cpp`
  (`LYREBIRD_HAS_SDMMC`), because the USB receiver needs `SdFat`.

### Gesture engine (LCD-3.5B)

`src/gesture.cpp` is a port of Huetune `firmware/main/core.hpp` (author
heimumumu, PolyForm Noncommercial 1.0.0 — see `NOTICE`). Timestamps were changed from
microseconds to milliseconds; the engine lives in `namespace gesture` and is driven by
`buttonsUpdate()`. Mapping in `main.cpp`:

- two-finger horizontal swipe → volume, anchored to the volume at gesture start and
  scaled by `x / LCD_WIDTH * GESTURE_VOL_SPAN` (1.0);
- two-finger vertical swipe ≥ 60 px → previous/next bird slot;
- two-finger double tap → pause/resume;
- any contact wakes a darkened screen and resets the engine so the wake tap is not
  replayed as a tap or long press.

The legacy three-zone API still exists on this board but always returns "not pressed".

### RLCD-4.2 specifics

The 4.2" board is the odd one out: its panel is a **full-reflective monochrome LCD**
(Sitronix ST7305, 300×400 native, driven 400×300 landscape). It has **no backlight**
(the image is formed from ambient light), only **1 bpp** black/white, and no touch.
Its GRAM is not a normal RGB565 panel: columns are addressed in 12-pixel units and rows
in 2-row units, and the byte layout packs **2 columns × 4 rows into one byte**.

- **Protocol source of truth**: the vendor firmware
  (`ESP32-S3-RLCD-4.2-Demo/10_FactoryProgram/components/port_bsp/display_bsp.cpp`,
  plus the matching BSP project). `src/st7305_panel.cpp` copies that init table, the
  reset timing (50 ms high → 20 ms low → 50 ms high) and the full-frame write
  (CASET `0x12/0x2A`, RASET `0x00/0xC7`, then `0x2C` + 15000 bytes).
  The init table used is the **BSP** variant (`C1=0x69`, `C4=0x4B`, `D8=0x80 0xE9`,
  `B2=0x02`), which is the one the vendor ships in the weather-clock firmware; the
  older `10_FactoryProgram` demo has slightly different values.
  `solar_os/src/drivers/rlcd_st7305.c` independently agrees with that table and
  confirms the addressing (12-pixel column units, `address_start = 0x12`).
- **Pixel packing** (landscape 400×300), copied from the vendor's
  `DisplayPort::InitLandscapeLUT`: byte index = `(x >> 1) * 75 + ((H-1-y) >> 2)`,
  bit = `7 - ((((H-1-y) & 3) << 1) | (x & 1))`. The same layout falls out of
  `solar_os`'s GRAM packing, so the two implementations agree bit for bit.
- **Rendering path**: the UI is composed in a full-screen 400×300 RGB565 PSRAM canvas
  (`PsramCanvas`), and `displayFlush()` pushes it as one `draw16bitRGBBitmap()`.
  The panel class converts that frame to 1 bpp with an **8×8 Bayer ordered dither**
  on luminance, packs it and sends it in one SPI burst at 5 MHz (~24 ms/frame).
  Ordered dithering (not Floyd–Steinberg) keeps solid UI text crisp instead of
  smearing grey halos along the strokes.
- **Polarity**: bit 1 = white, bit 0 = black, matching the vendor's
  `RLCD_ColorClear(ColorWhite)` (`memset(0xFF)`). `LYREBIRD_RLCD42_INVERT=1` flips it
  if a panel ever shows the inverse.
- **No backlight**: `displaySetBrightness()` is a no-op on this board.
- **CRITICAL: drive CS yourself, do not trust `SPI.begin(sck, miso, mosi, cs)`.**
  In Arduino-ESP32 3.x `SPIClass::begin()` only *stores* the `ss` argument; the
  GPIO is attached to the peripheral's hardware SS signal **only** if you call
  `SPI.setHwCs(true)` explicitly. Skip that and CS stays high forever, so the
  panel receives nothing at all — the symptom is a completely inert screen
  (no image, no reaction to any command) while the firmware happily reports
  frames being pushed. This cost one full round-trip of blind debugging on
  hardware; `src/st7305_panel.cpp` now drives CS as a plain GPIO
  (`digitalWrite(LCD_CS, LOW/HIGH)`) around every transaction.
- **The 8-bit luminance must actually span 0..255.** The first version of
  `luma565()` scaled the 5/6/5 channels by the 8-bit weights but still shifted
  right by 7, so the brightest pixel scored 49 instead of 255. Every pixel then
  fell below the Bayer threshold except a fraction of the matrix, and the whole
  picture came out as a sparse dot matrix — it read like a broken panel, not a
  bug in the dither. The weights are now `r*79 + g*76 + b*30 >> 5`
  (white = 255, checked).
- **Do not invert the mono frame.** `LYREBIRD_RLCD42_INVERT=1` flips the image
  (light background, dark text), but it also flips the *dim* pixels: the
  galaxy's faint stars become light-on-light and the whole starfield vanishes.
  Default is 0 — dark background, bright text and bright stars, which is what
  the galaxy visualisation is designed for.
- **1 bpp palette**: the UI must not use mid-tones. On this panel the colours
  are quantised to black/white by an 8x8 Bayer dither, so the old header grey
  (`0x18E3`) turned into a sparse dot pattern that read as a broken screen.
  `ui.cpp` now uses a dedicated pure black/white palette for `BOARD_RLCD42`
  (background and text are always opposite, so the result is readable no
  matter which polarity the panel uses).
- **Boot self-test**: `-DLYREBIRD_RLCD42_SELFTEST=1` pushes 全白 / 全黑 /
  棋盘 / 竖条纹 for the first 12 s. That is the fastest way to tell "the panel
  is not driven at all" from "the picture is wrong". Off by default.
- **SD card**: the on-board microSD is wired to SDMMC (CLK 38 / CMD 21 / D0 39,
  taken from the vendor firmware's `mount_sd_card()`). It mounts only when a
  FAT32 card is actually seated — with no card the mount fails with
  `sdmmc_card_init failed (0x107)` and the firmware retries every 3 s.
- **Chinese font**: it is *not* in the firmware. `NotoSansSC.ttf` is 17.7 MB and
  the app partition is 3 MB, so it cannot be flashed as-is. Two ways forward:
  copy `assets/fonts/NotoSansSC.ttf` to the microSD card root (the firmware
  looks for `/sdcard/NotoSansSC.ttf` at boot — this is what the 3.5B and 1.85C
  already do), or pre-render a subset of the ~150 glyphs the UI uses into a
  flash-resident bitmap cache (3 sizes x ~150 glyphs ≈ 50-80 KB), which would
  need a new offline generator next to `tools/generate_assets.py`.
  Until then the UI falls back to its ASCII labels (`font=0` in the heartbeat).
- **Input**: no touch controller. The board's KEY (GPIO18) and BOOT (GPIO0) keys are
  mapped to the legacy zones — KEY → BTN_A (short: previous bird, hold: volume down),
  BOOT → BTN_C (short: next bird, hold: volume up). BTN_B (mode / pause) has no
  physical key on this board and is currently unreachable except over serial.
- **Layout**: header 0–76, volume bar 76–82, galaxy band 86–224 (388×138),
  three-card bar 232–300.

### handheld-14h specifics

The fifth board is the `14-handheld` ESP32-S3 handheld (vendor project at
`/Users/tianyaohui/14-handheld`, pin map from its `main/esp32_s3_szp.h`). It is a
different family from the four Waveshare boards: 16 MB flash in **DIO** mode, octal
PSRAM at 80 MHz, ST7789 at 240×320, FT5x06 touch, ES8311 audio, SDMMC 1-bit, and
**no PMIC**.

- **ST7789 must be constructed with the native 240×320 and then rotated.**
  `Arduino_ST7789(&s_bus, GFX_NOT_DEFINED, 1, true, 240, 320)` gives a 320×240
  landscape viewport. Passing 320×240 first and asking for rotation 1 produces a
  reversed 240×320 instead. Rotation 1 maps to `MADCTL = MX|MV`, which is exactly
  what the vendor firmware does with `swap_xy(true) + mirror(true, false)`;
  `ips=true` turns INVON on.
- **`Arduino_HWSPI` takes `dc` as its FIRST constructor argument**, not last:
  `Arduino_HWSPI s_bus(GFX_NOT_DEFINED, board::LCD_DC, board::LCD_SCLK, board::LCD_MOSI)`.
- **CS and the audio PA enable sit on a PCA9557 (`0x19`), and it only has ONE output
  register.** Every write clobbers the other bits, so both the CS toggle and
  `boardPaEnable()` do read-modify-write on register `0x01`. Boot order is: `Wire`
  at 400 kHz → write config `0x03 = 0xF8`, output `0x01 = 0x05` (CS released, PA off)
  → backlight off → assert CS → `s_gfx.begin(40000000)` → release CS → backlight on.
- **Refresh path is HWSPI incremental, like 1.85C/AMOLED — not a full-screen canvas.**
  Only changed regions are redrawn, so 320×240 does not pay the full-frame bandwidth
  the 3.5B does. Do not port the 3.5B canvas approach here.
- **Backlight is a plain GPIO42 switch, no PWM.** `displaySetBrightness()` on this
  board only thresholds (0 = off, anything else = on). There is no dimming ramp.
- **`displayBus()` is used nowhere in the tree**, so for 14H the header declares
  `boardPaEnable(bool)` in its place; `audio_es8311.cpp` calls it around amp enable
  and shutdown.
- **FT5x06 reads 13 bytes from register `0x02`** and maps them into the same buffer
  layout AXS15231B produces (`data[1]` = contact count, `data[2..13]` = point
  records). `mapPoint()` and the whole gesture engine are therefore reused unchanged.
  `TP_RAW_W/TP_RAW_H` are 240/320 (native), and the current
  `TP_SWAP_XY=true / TP_MIRROR_X=false / TP_MIRROR_Y=true` is **derived from the
  rotation-1 MADCTL, not yet verified corner-by-corner on hardware**.
- **The on-screen settings page is NOT enabled on 14H.** `settings_page.cpp` is
  entirely wrapped in `#if defined(BOARD_LCD35B)` and laid out for 320×480, which
  does not fit 320×240. The serial `settings` and `tap` commands remain 3.5B-only.
  `Action::Long` still routes to `settingsOpen()`, which is a no-op here.
- **`chineseTextDrawBuffer()` silently refuses lines taller than its buffer**
  (size 2 ≈ 30 px, size 1 ≈ 17 px, size 3 ≈ 49 px). The 14H header is 52 px, so the
  bird name is capped at size 2 via `NAME_MAX_SIZE = 2`, with
  `NAME_Y_FOR(size) = (2 - size) * 4` keeping smaller names vertically centred.
- **Layout**: name 0–34 (max width 220 px), subtitle 34–52 with the volume percent in
  the top-right corner, volume bar 52–55 (3 px), galaxy band 57–180 (308×123),
  three-card bar 184–240 (56 px). The band is small, so the galaxy scale
  (`min(w/310, h/147)`) lands around 0.82 and the stars read smaller than on the
  bigger boards — accepted trade-off.
- **`s_headPixels` is sized `LCD_WIDTH * HEAD_H`**, not the old hardcoded
  "at least 70 rows" formula, so the 52-px header does not over-allocate on this board.
- **The parked/schedule-standby page has its own 320×240 layout.**
  `drawStandbyPage()` was written for the 3.5B/AMOLED 320×480 geometry; on a 240-px
  panel its 现在 / 下次 / 轻触 lines (y = 262 / 296 / 386) fell straight off the
  bottom edge, so the parked screen looked half-empty. It now picks its
  coordinates per board (title y=6 size 2, windows from y=38 step 30, now y=104,
  next y=138, net state y=172 size 1, hint y=204), verified to end at y=234
  inside the 240-px frame. The 480-px boards keep the original numbers.

### Cross-board fix landed during the 14H port

- **`settime` never worked on ANY board, and this was an upstream bug, not a port
  regression.** `handleCommand()` had a stray empty `else if (!strcmp(verb,
  "settime")) {}` branch at the top of the dispatch chain (introduced with the
  12/4 `7f7d163 增加定时` commit), which swallowed the verb before the real
  implementation further down could ever run — so `settime YYYY-MM-DD HH:MM:SS`
  silently did nothing and `time` still reported `未知`. The empty branch is
  removed; the documented command now sets both the system clock and the RTC.
  Verified on the 14H: `settime 2026-12-07 12:34:56` → `settime: 已写入系统时钟与 RTC`,
  `time` reports `2026-12-07 12:34:56`, and the schedule tick immediately parked
  the device because 12:34 is outside the 07:00–08:00 window.

## Frozen sources

- Lyrebird: `9e213a6a8a26f7b67444b732f2d28b52a0f24a46`.
- Waveshare examples and ES8311 driver: `e8e5d132978b768cce18901602b89fdb318ad41a`.
- pioarduino `55.03.311`: Arduino-ESP32 3.3.11, IDF 5.5.5.
- Arduino_GFX 1.6.9, SensorLib 0.3.3, XPowersLib 0.2.6.

The synth, chorus and generated headers are unchanged. The vendored ES8311 files carry the
Waveshare commit and Apache-2.0 notice in their headers.

## Confirmed build results

These commands have run successfully on the deliverable:

```bash
.venv/bin/pio run -e waveshare-amoled-2-16
./scripts/build-firmware.sh
python3 tools/verify_syrinx.py
python3 tools/verify_ui_readouts.py
python3 tools/verify_chinese_text.py
python3 tools/verify_font_cache.py
cd web && npm install && npm run check && npm run build
```

Results:

- Final galaxy-enabled firmware total image size: **1902288 bytes** (below the 3 MB factory
  application partition).
- PlatformIO summary RAM: **243376 bytes, 74.3%** of the board definition's 327680 bytes.
- Merged Web Serial image: **0x1e0760 bytes**, starting at offset 0.
- Firmware image: `web/static/firmware/lyrebird-waveshare-amoled-2-16.bin`.
- Manifest contains exactly one board and `new_install_prompt_erase` is false.
- Svelte check: zero errors and zero warnings. Static site emitted to `web/build/`.
- Full synth validation, UI readout checks, Chinese text buffer checks and the repeated-draw
  font-cache check all pass.
- The local flasher was opened in Kimi Code Desktop's browser: the single-board page,
  BOOT instructions, manual command and galaxy rendered correctly, and Install was
  disabled before device identification.
- Independent code review and a follow-up review closed the non-S3 fail-open install
  path, display-orientation override, header overlap, download validation, canvas
  clipping and audio fault-handling issues. Follow-up verdict: ready to merge.
- Final `git diff --check` passed and root preview temporaries were removed. Generated bird,
  calibration and galaxy data are unchanged; `src/syrinx.cpp` was subsequently changed
  intentionally to fix all four upstream accuracy failures.

The Homebrew PlatformIO on this machine uses Python 3.15.2, which pioarduino 55.03.311
rejects. `.venv` therefore contains PlatformIO 6.2.0 on Python 3.14 plus the dependencies
listed in `tool-esptoolpy/esptool.egg-info/requires.txt`. `.venv/` is ignored. The packaging
script prefers it automatically.

### Multi-board build results

All three original envs compile clean on the Windows build host (PlatformIO in
`C:\Users\tyh21\.platformio\penv`, logs `build_35b.log`, `build_185c.log`,
`build_amoled.log`). No warnings or errors remain after moving the `<SdFat.h>` include in
`font_receiver.cpp` into its non-SDMMC branch.

The fourth env, `waveshare-rlcd-4-2`, was added and compiles clean on **both** hosts:
`pio run -e waveshare-rlcd-4-2` succeeds on macOS (PlatformIO 6.1.19, pioarduino
55.03.311, log `build_rlcd42.log`) and on the Windows build host (log
`build_rlcd42_win.log`). The final numbers are RAM 221600 / 327680 (67.6%) and flash
2574003 / 16777216 (15.3%). The merged image is also kept as `perch-rlcd42.bin`.

The fifth env, `handheld-14h`, was ported onto this 12/4 baseline (it had only ever
existed on the older 12/1 tree) and compiles clean on macOS (PlatformIO 6.1.19,
pioarduino 55.03.311). **All five envs were rebuilt together and are green:**

```
handheld-14h          SUCCESS   00:00:56        RAM 193892 / 327680 (59.2%)   flash 2555399 (15.2%)
waveshare-amoled-2-16 SUCCESS   00:01:30        RAM 268824 / 327680 (82.0%)   flash 2568007 (15.3%)
waveshare-lcd-3-5b    SUCCESS   00:01:08        RAM 210984 / 327680 (64.4%)   flash 2622034 (15.6%)
waveshare-lcd-1-85c   SUCCESS   00:01:00        RAM 160696 / 327680 (49.0%)   flash 2577827 (15.4%)
waveshare-rlcd-4-2    SUCCESS   00:01:01        RAM 221600 / 327680 (67.6%)   flash 2573551 (15.3%)
```

(The four Waveshare numbers moved up from the older table below because the 12/4
baseline added `net_time`, `rtc_clock`, `schedule` and `settings_page`; the RLCD-4.2
flash figure is the same env built after those modules landed. Only the SdFat
`__has_include(FS.h)` `#warning` remains, and it is upstream, not ours.)

Flashing on Windows is more reliable through esptool directly than through the
PlatformIO upload target (which hung once on the COM port):

```bat
cd /d D:\esp32-perch\.pio\build\waveshare-rlcd-4-2
set PYTHONIOENCODING=utf-8
C:\Users\tyh21\.platformio\penv\Scripts\esptool.exe --port COM12 --baud 921600 ^
  write_flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```

`PYTHONIOENCODING=utf-8` is required: the default GBK code page makes esptool's
progress bar die with `UnicodeEncodeError` half way through the write.

| env | RAM | flash |
| --- | --- | --- |
| `handheld-14h` | 193892 / 327680 (59.2%) | 2555399 / 16777216 (15.2%) |
| `waveshare-lcd-3-5b` | 187180 / 327680 (57.1%) | 2006459 / 16777216 (12.0%) |
| `waveshare-lcd-1-85c` | 136920 / 327680 (41.8%) | 1966312 / 16777216 (11.7%) |
| `waveshare-amoled-2-16` | 244912 / 327680 (74.7%) | 1943852 / 16777216 (11.6%) |
| `waveshare-rlcd-4-2` | 221592 / 327680 (67.6%) | 2574003 / 16777216 (15.3%) |

The LCD-3.5B env **has** been flashed and visually confirmed. Confirmed on hardware:

- Full 320×480 portrait fills the panel, every region at its own Y offset, card bar complete.
  This is what the full-frame canvas fixed; see the 3.5B notes above.
- 23–25 fps with voices active after the second glyph cache landed — **that number was
  measured on the old per-region blit path and no longer applies.** The full-frame push
  costs one 307200-byte transfer per frame, and the measured steady state on hardware is
  now **17–18 fps** (`loop: n=17..18 ... frame=53..57 ms ui=53..57 ms glyphs=0`). The
  glyph caches are doing their job (`glyphs=0` after warm-up); the time is in the
  transfer. This is the accepted trade for a correct picture: 40 MHz was tried and
  black-screens the panel, and per-region blits are what caused the geometry fault.
- SD_MMC mount, `/NotoSansSC.ttf` load, 103 + 64 glyph caches built.
- AXP2101 alive at 0x4A with ALDO1 at 3300 mV; AXS15231B touch responds at 0x3B.

Still owed on hardware: touch corner mapping (`TP_SWAP_XY`/`TP_MIRROR_X`/`TP_MIRROR_Y` are
all false by inference from the rotation-0 panel, not yet measured at all four corners),
backlight PWM range, two-contact reporting and the gesture thresholds (volume span, 60 px
track swipe, double-tap mute). The card-bar touch fallback line was moved to 426 when the
bar shrank (372–480), and has not been re-tested against the gesture layer.

## Hardware implementation

### Display and touch

`display.cpp` owns the CO5300 QSPI bus and display. Pins are centralized in
`include/board_config.h`: LCD data 4/5/6/7, clock 38, CS 12, reset 39; shared I2C SDA 15 and
SCL 14. Initialization follows the Waveshare Arduino example, including MADCTL `0xA0`.

`PsramCanvas` allocates its RGB565 framebuffer from external RAM. The 454 × 232 band costs
210656 bytes. QSPI still sends through Arduino_GFX's internal DMA-sized chunks. Allocation
failure logs dimensions and free memories and disables only the band.

The old LovyanGFX-only `drawSpot` and `drawWedgeLine` calls are implemented locally. Wedge
segments use two triangles plus circular end caps rather than unbounded framebuffer writes.
Galaxy zoom, bead/spot radii and dash spacing scale by `min(w/310,h/147)`.

CST9220 uses the Waveshare coordinate transforms: max 480 × 480, swap XY, mirror X. Polling
ensures release is observed. Three 160 px zones start at y=396 and use a 30 ms debounce;
the main button timing semantics are unchanged.

### Audio

`audio_es8311.cpp` initializes standard I2S at 22050 Hz, 16-bit stereo, MCLK 42, BCLK 9,
LRCK 45, DOUT 8. MCLK is 256 times the sample rate. The ES8311 is at 0x18 with microphone
input disabled, codec volume 85 and amplifier control on GPIO46.

Each 256-frame mono synth block is clipped, scaled by software volume and duplicated into
both stereo channels. A priority-3 task on core 1 uses blocking I2S writes as DMA backpressure.
The UI's DSP percentage measures render time against one block's 11.6 ms wall time.

Pause sets `s_running=false`, waits for the current task block, panics active voices, writes
silence, mutes the codec and pulls PA low. Resume primes silence, unmutes and enables PA
before restarting rendering. No M5 Speaker or DAC code remains.

### Power

AXP2101 uses the same shared Wire bus and is not reconfigured. After 60 seconds paused, the
firmware silences audio, sleeps the AMOLED and calls `shutdown()`.

- If the rail is cut, the next cold boot may start all birds; RAM pause state is not preserved.
- If `shutdown()` returns, the firmware stays dark and paused. The first touch only wakes the
  panel. There is deliberately no deep-sleep/reboot path.

## Slot dwell (auto-advance)

`src/main.cpp` holds every slot for at least `SLOT_DWELL_MS` (60 s), then moves to
`chorusSetSlot(slot + 1)`, wrapping from the last species back to the all-birds
slot. The minute is a lower bound, not a hard cut: once it expires the firmware
calls `chorusWrapUp(true)`, which makes `chorusTick()` stop starting new songs
(both the Poisson chorus and the solo chain) while `pumpPlayers()` keeps advancing
the syllables already in flight. When `chorusIdle()` reports no active player and
no active voice, the slot switches — so the switch lands on silence instead of
chopping a note. A 10 s cap on the wait only exists as a safety net.

The clock is measured from the last observed slot change, not from boot, so a
touch-zone tap or a two-finger swipe gets its full minute; while paused the timer
is pinned to `millis()` and therefore restarts on resume. The switch reuses the
existing dirty flag path (`fullDirty` → `uiFullRedraw()`), so the star map restarts
with the new bird. The check sits after the per-board input block so a manual
switch made in the same iteration wins, and `restart()` inside the chorus clears
any pending wrap-up.

### Play counter (NVS)

The slot is the play counter the UI shows as `N/2424`, and it is persisted with
Arduino `Preferences` in NVS under namespace `lyrebird`, key `slot` (uint16,
`0xFFFF` = never saved). `saveSlot()` is called once per loop right after the
dwell logic and dedupes on the last value, so a write happens only when the slot
actually changes — once a minute on auto-advance, plus one per manual tap. That
is well inside NVS wear limits, and the write lands on a switch, i.e. while the
chorus is silent, so the flash stall cannot click inside a note.

`setup()` restores it after `chorusInit()` via `chorusSetSlot(saved)`, so a cold
boot (including the pause-timeout shutdown path) resumes the tour. A fresh or
wiped NVS stores nothing, so the device still boots into the all-birds slot. The
stored index is taken modulo `chorusSlotCount()`, so a shorter corpus in a later
build cannot point past the end. The flash write touches only the `nvs` data
partition, so a normal `pio run -t upload` (app at 0x10000) keeps the position.

## Timed playback, RTC and SNTP

Three modules, all board-agnostic except the RTC:

- `rtc_clock.cpp` — PCF85063ATL at I2C 0x51 (the 3.5B's only RTC; the other two
  boards compile stubs). Registers 0x04..0x0A, BCD, local time, no century bit,
  so the year is pinned to 2000..2099. Bit 7 of the seconds register is the OS
  flag and doubles as "this clock has never been set". The factory driver
  (`D:\waveshare35b\01_fac\components\esp_bsp\bsp_pcf85063.c`) is the reference
  for the register order; its `bsp_pcf85063_init()` also writes 2025-01-01 when
  the year looks wrong, which is why the chip arrived already running.
- `net_time.cpp` — Wi-Fi STA + `configTzTime("CST-8", ntp.aliyun.com,
  cn.pool.ntp.org, ntp.tencent.com)`. The radio is only on long enough to write
  the RTC: 15 s to associate, 20 s for SNTP, then `WiFi.mode(WIFI_OFF)`. That
  keeps the audio path clean and the draw low. Credentials live in NVS
  (`netcfg/ssid`, `netcfg/pass`) and are typed once over the serial console.
- `schedule.cpp` — **two** daily windows (start HH:MM + duration each) in NVS
  (`lyrebird/scOn|scStart|scDur` for window 1, `scS2|scD2` for window 2), with
  wrap past midnight handled as one range per window. `durMin == 0` means that
  window is off; that is how a one-window setup is expressed without a `count`
  field that could disagree with the array. Window 1 kept the original keys, so a
  device flashed over the single-window firmware keeps its 07:00 setting.

Behaviour in `main.cpp`:

- Boot: `netTimeBegin()` (installs the timezone) → `rtcBegin()` → `rtcEpoch()`
  → `settimeofday()`, so `localtime()` is correct with no network at all.
  Order matters: the epoch is built with CST-8 rules and the chip stores local
  time, so the TZ must be installed first.
- `scheduleTick()` every 5 s: inside either window → `schedPlay()`; outside both
  → `schedStandby()`. With a schedule armed the pause timeout parks the device in
  standby instead of calling AXP2101 shutdown — a powered-off device cannot wake
  for its own window. Without a valid clock, the pause path still shuts down.
- `schedStandby()` turns the backlight off but deliberately does **not** send the
  panel display-off command: the AXS15231B touch controller starts reporting a
  phantom contact a few seconds after display-off, which woke the device straight
  back up (observed at 20:55:16, 4 s after a standby). A black frame at
  brightness 0 is indistinguishable in the room and avoids the whole class of
  problem.
- `drawStandbyPage()` is split out of `schedStandby()` so a schedule edit made
  while the device is *already* parked can repaint the frame without re-running
  the 2.6 s hold or touching the backlight. `sched` over the console calls it.
- A touch during standby is a manual override: play now, hold until the next
  window boundary.

## On-screen schedule editor (3.5B)

`settings_page.cpp` — a modal 320x480 page, because a bedside device cannot be
configured from a laptop.

- Opened by `gesture::Action::Long` (single finger, 500 ms). `onGesture()` returns
  immediately while `settingsActive()`, so two-finger swipes and double taps do
  not fight the buttons.
- Layout: five 72 px cards 78 px apart starting at y=56 (toggle, then start/duration
  per window), with 62x48 `-`/`+` keys at x=182 and x=250. All coordinates are in
  the page file; nothing else needs to know them.
- Each painted change writes NVS through `scheduleSetWindow()` /
  `scheduleSetEnabled()` — no save button. Hold a key 450 ms to repeat every 150 ms.
- Steps are 5 min for a start time (wraps at midnight) and 15 min for a duration
  (0..180, and 0 switches the window off).
- **The page swallows the contact that opened it.** `s_swallow` waits for a frame
  with zero contacts, otherwise the long press would open the page and immediately
  "tap" whatever sits under the finger.
- `main.cpp` short-circuits before the dwell timer and the pause timeout while the
  page is open, and resets `slotSinceMs` + `chorusWrapUp(false)` when it closes, so
  the bird on screen gets a fresh minute instead of switching immediately.
- Label buffers are 24 bytes, not 16: "时段一 开始" is five 3-byte code points plus
  the terminator, and a 16-byte `snprintf` cut the last glyph into a box. The frame
  dump below is what caught it.

Two serial commands exist for bench work and cost nothing at runtime:

- `tap X Y` injects one press/release into the page (`settingsTick` is called
  directly), so hit boxes can be exercised without a finger. It opens the page
  first if needed.
- `shot` streams the composed canvas as raw RGB565 LE (307200 bytes, ~30 s at
  115200) for `displayFrameBuffer()`. There is no camera on the board and the
  canvas already holds the frame; reconstruct with PIL to check layout. Useful
  because the band is legitimately black whenever no voice is sounding.

Hardware limits worth remembering: `RTC_INT` goes only to the 2x16 header, not to
any ESP32 GPIO and not to AXP2101 PWRON, so "wakes from a real power-off" is not
available without a wire. Deep sleep + RTC_INT on a free GPIO would cut standby
current, but touch would no longer wake the device.

## Host preview and synth accuracy fixes

`tools/preview_galaxy.py` now uses 454 × 232 and the same screen-space two-axis camera fit as
the firmware. The 4 s, 9 s and 20 s PNGs were generated and visually inspected: threads,
beads/halos and dashed crosses are present with no blank frame or abnormal clipping.
`docs/band-preview.png` is the 20 s render.

`tools/verify_syrinx.py` originally reproduced four upstream failures: envelope 0.313, AM
0.000255, contour peak 466.02 cents and 1.012% of samples above 5 cents. Targeted fixes now
make the complete checker pass:

- Attack uses the closed form's time comparison, fixing a duration-capped attack boundary
  that previously dropped the envelope from about 1.0 to 0.687 at one sample. Exponential
  decay is re-anchored every 32 samples to stop long-note drift. Maximum error: 1.62e-06.
- AM uses exact cos/sin at each control boundary and advances the recursive oscillator for
  the following sample. Maximum pressure-factor error: 4.90e-07.
- Contour-kink blocks evaluate exact log-pitch per sample while retaining the block's
  vibrato ramp; ordinary blocks retain the multiplicative ramp. A final partial control
  block divides by its actual sample count instead of 32. Peak error: 6.79 cents and only
  18 samples above 5 cents.

Generated bird, calibration and galaxy data were not edited. The Python verification model
was updated to mirror these algorithms, including control-block ordering.

## Web flasher

The page and firmware manifest contain only the Waveshare board. The browser filter retains
Espressif native USB and `boardForChip` rejects anything that is not ESP32-S3. Existing
esptool-js reset, retry and error handling are retained.

The download-mode instruction is: hold BOOT while reconnecting USB or powering on, release
BOOT, then choose the USB JTAG/serial debug unit. Old M5Stack video, poster, caption track,
binaries, manifests and sitemap were removed. SEO uses no fabricated deployment origin.

## 中文本地化

设备通过项目内 FreeType 直接生成 RGB565 抗锯齿位图，不再调用 OpenFontRender
绘制接口。常用 103 个中英文、数字和标点字形缓存到 PSRAM，避免 DSP 更新时反复读取
字体文件。按钮、音量、合唱/独奏、暂停/恢复、关机提示和全部 2423 个鸟名均为中文。
`include/bird_names_zh.h` 与 `SPECIES` 顺序一致，由 `tools/generate_bird_names.py` 生成；
名称来自 IOC 多语言名录、AviList 编译数据及 12 条旧学名人工核对修正。
`tools/verify_bird_names.py` 检查数量、空项、中文字符和异名修正；标题按实际像素宽度
选择字号，不再按 UTF-8 字节数截断长中文名。
已移除 12 × 12 小点阵及生成脚本。提供 `assets/fonts/NotoSansSC.ttf`，复制到 TF 根目录的
`NotoSansSC.ttf`，并保留 `OFL.txt` 许可证。TF 使用 SPI2：SCK 2、MISO 3、MOSI 1、CS 41；
AMOLED 使用 SPI3，避免 GFX 长期占用 SPI2 时使 SD 写命令失效。正常字体读取和 USB 接收器
共用 SdFat，字体流读取时钟为 20 MHz；`LYREBIRD_FONT_UPLOAD=1` 时可用
`tools/push_font.py` 通过 USB 写入字体，不需要读卡器，也不会格式化卡片。
扬声器默认音量已按用户要求设为 0%，需要时长按 C 提高。

烧录网页的语言、操作说明、状态和常见错误提示均为简体中文，页面声明 `zh-CN`。
芯片、USB、MAC、命令及 esptool 原始技术日志保留原文。README 与分享图片已同步中文化。
网页实测文字完整、布局正常。USB 已写入并校验完整字体（17772300 字节，CRC32
`9178B332`）及许可证；正式固件启动日志确认 `font: loaded /NotoSansSC.ttf`，随后星图和
ES8311 正常初始化。中文清晰度、右上音量与 DSP、底部按钮和连续星图均已由用户目视确认。

## Hardware validation

Validated on the connected Waveshare board (`303A:1001`, MAC `44:bd:8d:60:cb:6c`):

- CO5300, CST9220, ES8311 and the 454 × 232 PSRAM canvas all initialize successfully.
- Raw touch press and release work. A/C short presses select birds, holds change volume,
  B toggles pause/resume, and a single-species short B switches chorus/solo.
- B pause produces `B hold: chorus paused`; after 60 seconds the firmware logs
  `pause timeout: going dark`, then the USB serial device disappears. PWR starts a cold boot.
- CLI upload passes Hash verification. Chrome Web Serial identifies the ESP32-S3 and matching
  board, writes the merged image, reports `Installed.`, and the firmware starts normally.
- The user confirmed audible birdsong and a normal star visualization and three-button UI.
- The built-in Kimi browser did not present its USB picker, even after a manual click. The same
  local page worked in system Chrome; this environment limitation is not a firmware failure.

Not yet established by those tests:

- stereo PCM quality, silence while paused, and clicks on resume;
- battery-powered AXP2101 behaviour and the fallback path when `shutdown()` returns;
- multi-touch and visual inspection of display orientation and colours;
- a return from `shutdown()` without an actual power cut.

## Deliberate non-goals

Fire/CoreS3 compatibility, IMU (the 3.5B's QMI8658 is unused), RTC (PCF85063 unused),
microphone, Wi-Fi features, OTA, species search, new audio features and deployment of the
flasher. TF storage is used only for the Chinese font and its license. Single-finger press
zones are not re-implemented on the 3.5B: that board is gesture-only by design. No automatic
commit, push or deployment is part of the port.
