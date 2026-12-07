// See ui.h.
#include "ui.h"

#include <math.h>
#include <esp_heap_caps.h>

#include "display.h"
#include <string.h>

#include "audio.h"
#include "bird_data.h"
#include "bird_names_zh.h"
#include "board_config.h"
#include "buttons.h"
#include "chinese_text.h"
#include "chorus.h"
#include "syrinx.h"

#if LYREBIRD_UI_GALAXY
#include "galaxy.h"
#endif

static_assert(SPECIES_ZH_COUNT == SPECIES_COUNT, "Chinese names must match the species table");

// Temporary investigation switch, shared with galaxy.cpp. Off by default;
// enable with -DLYREBIRD_GALAXY_DIAG=1.
#ifndef LYREBIRD_GALAXY_DIAG
#define LYREBIRD_GALAXY_DIAG 0
#endif

// ---- layout ---------------------------------------------------------------
static int SCR_W = board::LCD_WIDTH;
static int SCR_H = board::LCD_HEIGHT;

#if defined(BOARD_LCD185C)
// 360x360 round "D-pad":
//   top: bird name + volume bar
//   center: galaxy
//   line under galaxy: settings info (slot/mode + voices/DSP)
//   sides: vertical 上一张 / 下一张
//   very bottom: 模式
#define HEAD_H 74
#define NAME_Y 18
#define VOL_Y 66
#define VOL_H 6
#define VOL_X 48
#define VOL_W 264
#define BAND_X 58
#define BAND_W 244
#define BAND_Y 78
#define BAND_H 204
#define INFO_Y 290
#define INFO_X 36
#define MODE_Y 316
#define SIDE_LH 30
#define SIDE_TOP 125
#define SIDE_LX 38
#define SIDE_RX (360 - 38)
// unused-but-required identifiers for shared code
#define SUB_Y 18
#define BAR_Y 250
#define BAR_H 48
#define BAR_X 58
#define BAR_W 244
#define HMARGIN 40
#define NAME_MAX_W 156
#elif defined(BOARD_LCD35B)
// 320x480 portrait (AXS15231B kept at rotation 0, drawn straight to the panel):
//   header 0..78    : row 1 = centred bird name (size 3) with the volume
//                     percentage at the right edge (size 1);
//                     row 2 = slot/state on the left, voices/DSP on the right
//   volume 78..84   : full-width volume bar, just below the header buffer
//   galaxy 86..364  : the band, 308 x 278 (the tall half of the screen)
//   bottom 372..480 : three-zone card bar (上一只 / 静音 / 下一只 >), 108 px
//
// The band deliberately takes the vertical space the card bar gave up: the
// galaxy fits its width first (306/310 is the binding ratio in galaxy.cpp's
// pixelScale), so extra height is what makes the star field read as longer
// instead of just smaller.
//
// Line boxes at the shared renderer's sizes: size1=12px (~17 px box),
// size2=24 (~30), size3=36 (~49).
//
// chineseTextDrawBuffer() refuses to draw a glyph run that would overflow its
// buffer height (y + lineHeight > bufferHeight), so the header budget is
// checked against those boxes: the size-3 name at y=4 covers 4..53, the size-1
// info line at y=56 covers 56..73, both inside the 78 px header.
//
// The volume bar deliberately sits OUTSIDE the header buffer. flushHeader()
// re-blits the whole header whenever the readout changes, so anything painted
// inside it would be wiped on the next redraw.
//
// NAME_MAX_W leaves room for the volume percentage (~40 px) at the right edge
// of row 1 without the two colliding: the name is centred inside the remaining
// width, so its right edge never crosses x = 320 - 12 - 40 - 8.
#define HEAD_H 78
#define NAME_Y 4
#define SUB_Y 56
#define SUB_SIZE 1
#define VOL_Y 78
#define VOL_H 6
#define VOL_X 0
#define VOL_W 320
#define BAR_Y 372
#define BAR_H 108
// Two text lines centred as a block inside the 108 px card:
// (30 + 8 + 17) = 55, so the block starts at (108 - 55) / 2 = 26.
#define BAR_TOP_Y 26
#define BAR_SUB_Y 64
#define BAR_SUB_SIZE 1
#define BAND_X 6
#define BAND_W 308
#define BAR_X 0
#define BAR_W 320
#define HMARGIN 6
#define BAND_Y (VOL_Y + VOL_H + 2)
#define BAND_H (BAR_Y - 8 - BAND_Y)
#define NAME_MAX_W 240
#define NAME_MAX_SIZE 3
#define NAME_Y_FOR(size) (NAME_Y + (3 - (size)) * 4)
#elif defined(BOARD_LCD14H)
// 320x240 landscape (ST7789 at rotation 1, drawn straight to the panel):
//   header 0..52    : row 1 = centred bird name (size 2) with the volume
//                     percentage at the right edge (size 1);
//                     row 2 = slot/state on the left, voices/DSP on the right
//   volume 52..55   : full-width volume bar, just below the header buffer
//   galaxy 57..180  : the band, 308 x 123
//   bottom 184..240 : three-zone card bar (上一只 / 静音 / 下一只 >), 56 px
//
// This is the tightest panel in the family (240 px tall instead of 300/360/480),
// so every box is budgeted against the renderer's real line heights: size2 is a
// 24 px font whose line box is ~30 px, size1 a 12 px font at ~17 px, and
// chineseTextDrawBuffer() refuses a run whose y + lineHeight exceeds the buffer
// height. Name at y=2 covers 2..32, info at y=34 covers 34..51, both inside the
// 52 px header. The card bar holds 30 + 17 px lines at y=2 / y=35 inside 56.
//
// The volume bar sits OUTSIDE the header buffer on purpose: flushHeader()
// re-blits the whole header on every readout change and would wipe it.
#define HEAD_H 52
#define NAME_Y 0
#define SUB_Y 34
#define SUB_SIZE 1
#define VOL_Y 52
#define VOL_H 3
#define VOL_X 0
#define VOL_W 320
#define BAR_Y 184
#define BAR_H 56
#define BAR_TOP_Y 2
#define BAR_SUB_Y 35
#define BAR_SUB_SIZE 1
#define BAND_X 6
#define BAND_W 308
#define BAR_X 0
#define BAR_W 320
#define HMARGIN 6
#define BAND_Y (VOL_Y + VOL_H + 2)
#define BAND_H (BAR_Y - 4 - BAND_Y)
// The name is kept at size 2 at most: a size-3 line box (~49 px) leaves no room
// for the volume percentage on the same row, and this header is only 52 px tall.
// Width is capped at 220 so the centred run cannot reach the corner readout
// (which starts at 320 - 6 - ~36).
#define NAME_MAX_W 220
#define NAME_MAX_SIZE 2
#define NAME_Y_FOR(size) (NAME_Y + ((size) == 2 ? 2 : 8))
#elif defined(BOARD_RLCD42)
// 400x300 横向（ST7305 单色全反射屏，1 bpp，没有背光）：
//   header 0..76    : 左边鸟名（size 3），右边音量百分比（size 2）；
//                     第二行左边槽位/状态，右边声音数/DSP（size 1）
//   volume 76..82   : 整条音量条
//   galaxy 86..224  : 银河带 388 x 138
//   bottom 232..300 : 三格卡片条（上一只 / 无触摸 / 下一只），68 px
//
// 行框高度：size1≈17 px，size2≈30 px，size3≈49 px。
// 头部预算：size3 的名字在 y=2 覆盖 2..51，size1 的信息行在 y=54 覆盖 54..71，
// 都在 76 px 之内（chineseTextDrawBuffer 会把超出行框的笔画整段丢掉）。
#define HEAD_H 76
#define NAME_Y 2
#define SUB_Y 54
#define SUB_SIZE 1
#define VOL_Y 76
#define VOL_H 6
#define VOL_X 0
#define VOL_W 400
#define BAR_Y 232
#define BAR_H 68
#define BAR_TOP_Y 10
#define BAR_SUB_Y 42
#define BAR_SUB_SIZE 1
#define BAND_X 6
#define BAND_W 388
#define BAR_X 0
#define BAR_W 400
#define HMARGIN 6
#define BAND_Y (VOL_Y + VOL_H + 4)
#define BAND_H (BAR_Y - 8 - BAND_Y)
#define NAME_MAX_W 230
#else
// 480x480
#define HEAD_H 112
#define NAME_Y 8
#define SUB_Y 64
#define VOL_Y HEAD_H
#define VOL_H 4
#define VOL_X 0
#define VOL_W 480
#define BAR_Y 382
#define BAR_H 96
#define BAND_X 12
#define BAND_W 456
#define BAR_X 0
#define BAR_W 480
#define HMARGIN 12
#define BAND_Y (VOL_Y + VOL_H + 16)
#define BAND_H (BAR_Y - 16 - BAND_Y)
#define NAME_MAX_W 320
#define SUB_SIZE 2
#define BAR_TOP_Y 10
#define BAR_SUB_Y 48
#define BAR_SUB_SIZE 2
#endif

// Which sizes the centred name may use, and where each one sits vertically.
// Boards that do not override these keep the original 480x480 behaviour.
#ifndef NAME_MAX_SIZE
#define NAME_MAX_SIZE 3
#endif
#ifndef NAME_Y_FOR
#define NAME_Y_FOR(size) (NAME_Y + (3 - (size)) * 4)
#endif

#define PLOT_X (BAND_X + 1)
#define PLOT_Y (BAND_Y + 1)
#define PLOT_W (BAND_W - 2)
#define PLOT_H (BAND_H - 2)

// Sized off the panel, not off a hard-coded 480: the header blit uses SCR_W as
// its stride, so a wider panel than the buffer would run off the end.
static uint16_t s_headPixels[board::LCD_WIDTH * HEAD_H];
static uint16_t* s_bottomPixels = nullptr;

#define SWEEP_STEP 2
#define F_LO 250.0f
#define F_SPAN 40.0f

#if defined(BOARD_RLCD42)
// 1 bpp 单色屏只有黑/白两档：中间灰会被有序抖动打散成点阵，看着像坏屏。
// 所以这块板上所有界面元素只用纯黑或纯白——文字、分隔线、强调色全是实心色块。
// 背景与文字必然一黑一白，所以不管面板极性是"1=白"还是"1=黑"，都可读。
static const uint16_t C_BG = 0x0000;
static const uint16_t C_HEAD = 0x0000;   // 头部不铺色块，靠分隔线分区
static const uint16_t C_RULE = 0xFFFF;
static const uint16_t C_DIM = 0xFFFF;
static const uint16_t C_TEXT = 0xFFFF;
static const uint16_t C_ACCENT = 0xFFFF;
static const uint16_t C_GRID = 0xFFFF;
#else
static const uint16_t C_BG = 0x0000;
static const uint16_t C_HEAD = 0x18E3;
static const uint16_t C_RULE = 0x39C7;
static const uint16_t C_DIM = 0xFFFF;
static const uint16_t C_TEXT = 0xFFFF;
static const uint16_t C_ACCENT = 0xFD20;
static const uint16_t C_GRID = 0x1082;
#endif

#if !LYREBIRD_UI_GALAXY
static int s_sweepX = 0;
static float s_logSpan = 0;
#endif

// ---- helpers ---------------------------------------------------------------
static uint16_t hsv565(float h, float s, float v) {
    h -= floorf(h);
    float i = floorf(h * 6.0f);
    float f = h * 6.0f - i;
    float p = v * (1.0f - s);
    float q = v * (1.0f - s * f);
    float t = v * (1.0f - s * (1.0f - f));
    float r, g, b;
    switch ((int)i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return rgb565((uint8_t)(r * 255.0f), (uint8_t)(g * 255.0f), (uint8_t)(b * 255.0f));
}

uint16_t uiVoiceColor(uint8_t tag, float env, bool allBirds) {
    float hue, val;
    if (allBirds) {
        int pairs = chorusRosterSize() / 2;
        hue = (float)(tag / 2) / (float)(pairs > 0 ? pairs : 1);
        val = (tag & 1) ? 0.78f : 1.0f;
    } else {
        hue = 0.06f + 0.21f * (float)(tag & 3);
        val = 1.0f;
    }
    float e = env <= 0.0f ? 0.0f : (env > 1.0f ? 1.0f : env);
    val *= 0.25f + 0.75f * sqrtf(e);
    return hsv565(hue, 0.85f, val);
}

#if !LYREBIRD_UI_GALAXY
static int yForF0(float f0) {
    if (f0 < F_LO) f0 = F_LO;
    float lg = logf(f0 / F_LO) / s_logSpan;
    if (lg < 0.0f) lg = 0.0f;
    else if (lg > 1.0f) lg = 1.0f;
    int y = PLOT_Y + PLOT_H - 1 - (int)(lg * (float)(PLOT_H - 1));
    return y;
}
#endif

static const char* fallbackText(const char* text) {
    if (chineseTextReady()) return text;
    struct Entry { const char* chinese; const char* english; };
    static const Entry entries[] = {
        {"群鸟合唱", "ALL BIRDS"},
        {"上一张", "PREV"},
        {"下一张", "NEXT"},
        {"模式", "MODE"},
        {"轮播", "mix"},
        {"已暂停 正在关机", "paused - powering off"},
        {"已暂停", "paused"},
        {"合唱", "chorus"},
        {"独奏", "solo"},
        {"长按屏幕 = 定时设置", "hold = schedule"},
    };
    for (const auto& entry : entries) {
        if (strcmp(text, entry.chinese) == 0) return entry.english;
    }
    return text;
}

int uiTextWidth(const char* text, uint8_t size) {
    if (chineseTextReady()) return chineseTextWidth(text, size);
    return (int)strlen(fallbackText(text)) * 6 * size;
}

void uiDrawText(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                const char* text) {
    if (chineseTextReady()) {
        chineseTextDraw(x, y, size, fg, bg, text);
        return;
    }
    displayGfx().setTextSize(size);
    displayGfx().setTextColor(fg, bg);
    displayGfx().setCursor(x, y);
    displayGfx().print(fallbackText(text));
}

#if !defined(BOARD_LCD185C)
static void flushHeader() {
    displayGfx().draw16bitRGBBitmap(0, 0, s_headPixels, SCR_W, HEAD_H);
}

static void drawHeaderText(int16_t x, int16_t y, uint8_t size, uint16_t fg, uint16_t bg,
                           const char* text) {
    if (chineseTextReady()) {
        chineseTextDrawBuffer(s_headPixels, SCR_W, HEAD_H, x, y, size, fg, bg, text);
        return;
    }
    uiDrawText(x, y, size, fg, bg, text);
}

#if !defined(BOARD_LCD35B) && !defined(BOARD_LCD14H)
static void drawRightColumn(int y, uint8_t size, uint16_t fg, uint16_t bg,
                            const char* text) {
    const int x = SCR_W - 12 - uiTextWidth(text, size);
    drawHeaderText(x, y, size, fg, bg, text);
}
#endif

static void drawReadouts(bool force = false, bool flush = true) {
    const float load = audioGetLoad();
    int pct = (int)(load * 100.0f + 0.5f);
    if (pct > 999) pct = 999;
#if defined(BOARD_LCD35B) || defined(BOARD_RLCD42) || defined(BOARD_LCD14H)
    // Portrait header is only 78 px tall and shares its single info line with
    // the slot/state text on the left, so the readout is the compact size-1
    // form (12 px per glyph) and is cleared by its own measured rectangle
    // rather than by a fixed-width %17s field.
    // The RLCD-4.2 header is 76 px tall for the same reason.
    const uint8_t readSize = 1;
#else
    const uint8_t readSize = 2;
#endif
    char value[40];
    if (chineseTextReady()) {
        if (readSize == 1) {
            snprintf(value, sizeof(value), "%d/%d声 DSP%d%%", syrinxActiveVoices(),
                     SYRINX_MAX_VOICES, pct);
        } else {
            snprintf(value, sizeof(value), "%d/%d  声    DSP  %d%%", syrinxActiveVoices(),
                     SYRINX_MAX_VOICES, pct);
        }
    } else {
        if (readSize == 1) {
            snprintf(value, sizeof(value), "%d/%d v DSP%d%%", syrinxActiveVoices(),
                     SYRINX_MAX_VOICES, pct);
        } else {
            snprintf(value, sizeof(value), "%d/%d  v dsp  %d%%", syrinxActiveVoices(),
                     SYRINX_MAX_VOICES, pct);
        }
    }

    static char previous[48] = {0};
#if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
    if (!force && strcmp(value, previous) == 0) return;
    const int rw = uiTextWidth(value, readSize);
    const int rx = SCR_W - 12 - rw;
    // Wipe only the band this readout will occupy, right of the slot text.
    if (chineseTextReady()) {
        const int clearFrom = rx < 0 ? 0 : rx;
        for (int y = SUB_Y; y < SUB_Y + 18 && y < HEAD_H; y++) {
            for (int x = clearFrom; x < SCR_W; x++) s_headPixels[y * SCR_W + x] = C_HEAD;
        }
    }
    strlcpy(previous, value, sizeof(previous));
    if (rx >= HMARGIN) {
        drawHeaderText(rx, SUB_Y, readSize, load > 0.9f ? C_ACCENT : C_DIM, C_HEAD, value);
    }
#else
    char buf[48];
    snprintf(buf, sizeof(buf), readSize == 1 ? "%17s" : "%21s", value);
    if (!force && strcmp(buf, previous) == 0) return;
    if (chineseTextReady()) {
        for (int y = SUB_Y; y < HEAD_H; y++) {
            for (int x = SCR_W / 2; x < SCR_W; x++) s_headPixels[y * SCR_W + x] = C_HEAD;
        }
    }
    strlcpy(previous, buf, sizeof(previous));
    drawRightColumn(SUB_Y, readSize, load > 0.9f ? C_ACCENT : C_DIM, C_HEAD, buf);
#endif
    if (flush && chineseTextReady()) flushHeader();
}
#endif

// ---- chrome ----------------------------------------------------------------

static void drawHead() {
#if defined(BOARD_LCD185C)
    displayGfx().fillRect(0, 0, SCR_W, HEAD_H, C_BG);
    const bool all = chorusAllBirds();
    const char* label;
    if (all) label = "群鸟合唱";
    else if (chineseTextReady()) {
        const int species = chorusSpecies();
        label = (species >= 0 && species < SPECIES_ZH_COUNT) ? SPECIES_ZH[species] : chorusLabel();
    } else label = chorusLabel();
    uint8_t size = 3;
    if (uiTextWidth(label, 3) > 156) size = (uiTextWidth(label, 2) <= 156) ? 2 : 1;
    const int nw = uiTextWidth(label, size);
    uiDrawText((SCR_W - nw) / 2, NAME_Y, size, all ? C_ACCENT : C_TEXT, C_BG, label);
#else
    if (chineseTextReady()) {
        for (int i = 0; i < SCR_W * HEAD_H; i++) s_headPixels[i] = C_HEAD;
    } else {
        displayGfx().fillRect(0, 0, SCR_W, HEAD_H, C_HEAD);
    }

    const bool all = chorusAllBirds();
    const int nameMaxW = NAME_MAX_W;

    // Resolve the label once. The two non-185C boards differ only in how it is
    // placed: the 3.5B portrait header has nothing on its right, so the name is
    // centred; the AMOLED header keeps it left-aligned beside the volume readout.
    const char* label;
    if (all) {
        label = "群鸟合唱";
    } else if (chineseTextReady()) {
        const int species = chorusSpecies();
        label = species >= 0 && species < SPECIES_ZH_COUNT ? SPECIES_ZH[species]
                                                          : chorusLabel();
    } else {
        static char shortened[57];
        const char* raw = chorusLabel();
        if (strlen(raw) > 56) {
            memcpy(shortened, raw, 53);
            memcpy(shortened + 53, "...", 4);
            label = shortened;
        } else {
            label = raw;
        }
    }
    const uint8_t nameSize = (NAME_MAX_SIZE >= 3 && uiTextWidth(label, 3) <= nameMaxW) ? 3
                             : (uiTextWidth(label, 2) <= nameMaxW ? 2 : 1);
#if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
    // Row 1 has the name centred, so the volume percentage goes in the top
    // right corner at size 1 rather than in a right-hand column that would
    // collide with it. The bar below the header carries the same figure
    // graphically.
    char vol[16];
    snprintf(vol, sizeof(vol), "%d%%", (int)(audioGetVolume() * 100.0f + 0.5f));
    const int vw = uiTextWidth(vol, 1);
    if (vw > 0) {
        int vx = SCR_W - HMARGIN - vw;
        if (vx < HMARGIN) vx = HMARGIN;
        drawHeaderText(vx, NAME_Y + 14, 1, C_DIM, C_HEAD, vol);
    }
    // Portrait header has nothing else on row 1, so the name is centred in the
    // width left over by that percentage. Guard the result: uiTextWidth()
    // returns 0 when the font is not ready, which would put the run at a
    // negative x and renderText() would reject it outright.
    int nameX = (SCR_W - uiTextWidth(label, nameSize)) / 2;
    if (nameX < HMARGIN) nameX = HMARGIN;
#else
    const int nameX = 12;
#endif
    drawHeaderText(nameX, NAME_Y_FOR(nameSize), nameSize,
                   all ? C_ACCENT : C_TEXT, C_HEAD, label);

#if !defined(BOARD_LCD35B) && !defined(BOARD_LCD14H)
    char value[40];
    if (chineseTextReady()) {
        snprintf(value, sizeof(value), "音量  %d%%", (int)(audioGetVolume() * 100.0f + 0.5f));
    } else {
        snprintf(value, sizeof(value), "vol  %d%%", (int)(audioGetVolume() * 100.0f + 0.5f));
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%12s", value);
    drawRightColumn(NAME_Y + 10, 2, C_DIM, C_HEAD, buf);
#else
    // The volume figure is the bar itself on this board (drawn below the header
    // buffer, so a header refresh cannot wipe it), which leaves the whole
    // right-hand side of the info line to the voices/DSP readout.
    char buf[64];
#endif

    const char* state;
    if (!chorusEnabled()) state = chineseTextReady() ? "已暂停" : "paused";
    else if (all) state = chineseTextReady() ? "合唱" : "chorus";
    else if (chorusMode() == MODE_CHORUS) state = chineseTextReady() ? "合唱" : "chorus";
    else if (chorusMode() == MODE_MIX) state = chineseTextReady() ? "轮播" : "mix";
    else state = chineseTextReady() ? "独奏" : "solo";

    #if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
    // Narrow header: the right column carries the voice/DSP readout, so
    // the left sub-line keeps only slot + state to stay clear of it.
    snprintf(buf, sizeof(buf), "%d/%d  %s", chorusSlot() + 1, chorusSlotCount(), state);
#else
    snprintf(buf, sizeof(buf), "%d/%d  %s  %d", chorusSlot() + 1, chorusSlotCount(), state,
             chorusRosterSize());
#endif
    drawHeaderText(12, SUB_Y, SUB_SIZE, chorusEnabled() ? C_DIM : C_ACCENT, C_HEAD, buf);

    drawReadouts(true, false);
    if (chineseTextReady()) flushHeader();
#endif
}

static void drawVolumeBar() {
#if defined(BOARD_LCD185C)
    const int fill = (int)((float)VOL_W * audioGetVolume());
    displayGfx().fillRect(VOL_X, VOL_Y, fill, VOL_H, C_ACCENT);
    if (fill < VOL_W) displayGfx().fillRect(VOL_X + fill, VOL_Y, VOL_W - fill, VOL_H, C_RULE);
#else
    const int fill = (int)((float)SCR_W * audioGetVolume());
    displayGfx().fillRect(0, VOL_Y, fill, VOL_H, C_ACCENT);
    if (fill < SCR_W) displayGfx().fillRect(fill, VOL_Y, SCR_W - fill, VOL_H, C_RULE);
#endif
}

#if !defined(BOARD_LCD185C)
static void fillBottomRect(int x, int y, int w, int h, uint16_t color) {
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            s_bottomPixels[(y + row) * SCR_W + x + col] = color;
        }
    }
}
#endif

static void drawBottomStrip() {
#if defined(BOARD_LCD185C)
    // settings info line just under the galaxy (small, centered)
    displayGfx().fillRect(0, INFO_Y - 3, SCR_W, 20, C_BG);
    const char* state;
    if (!chorusEnabled()) state = chineseTextReady() ? "已暂停" : "paused";
    else if (chorusAllBirds()) state = chineseTextReady() ? "合唱" : "chorus";
    else if (chorusMode() == MODE_CHORUS) state = chineseTextReady() ? "合唱" : "chorus";
    else if (chorusMode() == MODE_MIX) state = chineseTextReady() ? "轮播" : "mix";
    else state = chineseTextReady() ? "独奏" : "solo";
    const int loadPct = (int)(audioGetLoad() * 100.0f + 0.5f);
    char ibuf[72];
    if (chineseTextReady())
        snprintf(ibuf, sizeof(ibuf), "%d/%d %s   %d/%d声 DSP%d%%", chorusSlot() + 1,
                 chorusSlotCount(), state, syrinxActiveVoices(), SYRINX_MAX_VOICES, loadPct);
    else
        snprintf(ibuf, sizeof(ibuf), "%d/%d %s  %d/%d v DSP%d%%", chorusSlot() + 1,
                 chorusSlotCount(), state, syrinxActiveVoices(), SYRINX_MAX_VOICES, loadPct);
    const int iw = uiTextWidth(ibuf, 1);
    uiDrawText((SCR_W - iw) / 2, INFO_Y, 1, chorusEnabled() ? C_DIM : C_ACCENT, C_BG, ibuf);

    // side vertical prev / next
    auto drawVertical = [](int cx, int ytop, const char* text) {
        const char* p = text;
        int y = ytop;
        while (*p) {
            const uint8_t* b = (const uint8_t*)p;
            const int len = (*b < 0x80) ? 1 : (((*b & 0xE0) == 0xC0) ? 2 : (((*b & 0xF0) == 0xE0) ? 3 : 4));
            char one[5];
            memcpy(one, p, len);
            one[len] = 0;
            const int w = uiTextWidth(one, 2);
            uiDrawText(cx - w / 2, y, 2, C_TEXT, C_BG, one);
            y += SIDE_LH;
            p += len;
        }
    };
    drawVertical(SIDE_LX, SIDE_TOP, "上一张");
    drawVertical(SIDE_RX, SIDE_TOP, "下一张");

    // very bottom: mode
    const int mw = uiTextWidth("模式", 2);
    uiDrawText((SCR_W - mw) / 2, MODE_Y, 2, C_TEXT, C_BG, "模式");
    return;
#else
#if defined(BOARD_RLCD42)
    // 本板没有触摸，只有 KEY(GPIO18) 和 BOOT(GPIO0) 两个物理键，
    // 所以卡片条按实际可用的键来写。
    static const char* top[3] = {"< 上一只", "无触摸", "下一只 >"};
    static const char* sub[3] = {"KEY·长按减音", "串口设模式", "BOOT·长按增音"};
#elif defined(BOARD_LCD35B) || defined(BOARD_LCD14H)
    // Gestures are the primary input here, so the bottom bar advertises them
    // instead of the legacy press-and-hold hints.
    static const char* top[3] = {"< 上一只", "静音", "下一只 >"};
    static const char* sub[3] = {"长按减音", chorusEnabled() ? "双指双击" : "轻触唤醒",
                                 "长按增音"};
#else
    static const char* top[3] = {"< 上一只", "模式", "下一只 >"};
    static const char* sub[3] = {
        "长按减音", chorusEnabled() ? "长按暂停" : "长按恢复", "长按增音"
    };
#endif

    const int zw = BAR_W / 3;
#if defined(BOARD_LCD35B)
    // The three cards give up the bottom 24 px so the schedule editor has a
    // visible door: a long press is otherwise undiscoverable.
    const int cardH = BAR_H - 24;
    static const char* scheduleHint = "长按屏幕 = 定时设置";
#else
    const int cardH = BAR_H;
#endif

    if (chineseTextReady() && s_bottomPixels) {
        for (int i = 0; i < SCR_W * BAR_H; i++) s_bottomPixels[i] = C_BG;
        for (int i = 0; i < 3; i++) {
            const int x = BAR_X + i * zw;
            const int w = (i == 2) ? (BAR_X + BAR_W - x) : zw;
            for (int border = 0; border < 2; border++) {
                fillBottomRect(x + 4, border, w - 8, 1, C_RULE);
                fillBottomRect(x + 4, cardH - 1 - border, w - 8, 1, C_RULE);
                fillBottomRect(x + 4 + border, 0, 1, cardH, C_RULE);
                fillBottomRect(x + w - 5 - border, 0, 1, cardH, C_RULE);
            }
            chineseTextDrawBuffer(s_bottomPixels, SCR_W, BAR_H,
                                  x + (w - uiTextWidth(top[i], 2)) / 2, BAR_TOP_Y,
                                  2, C_TEXT, C_BG, top[i]);
            chineseTextDrawBuffer(s_bottomPixels, SCR_W, BAR_H,
                                  x + (w - uiTextWidth(sub[i], BAR_SUB_SIZE)) / 2, BAR_SUB_Y,
                                  BAR_SUB_SIZE, C_DIM, C_BG, sub[i]);
        }
#if defined(BOARD_LCD35B)
        chineseTextDrawBuffer(s_bottomPixels, SCR_W, BAR_H,
                              (SCR_W - uiTextWidth(scheduleHint, 1)) / 2, cardH + 3, 1,
                              C_DIM, C_BG, scheduleHint);
#endif
        displayGfx().draw16bitRGBBitmap(0, BAR_Y, s_bottomPixels, SCR_W, BAR_H);
        return;
    }

    displayGfx().fillRect(0, BAR_Y, SCR_W, SCR_H - BAR_Y, C_BG);
    for (int i = 0; i < 3; i++) {
        int x = BAR_X + i * zw;
        int w = (i == 2) ? (BAR_X + BAR_W - x) : zw;
        displayGfx().fillRect(x + 4, BAR_Y, w - 8, 2, C_RULE);
        displayGfx().fillRect(x + 4, BAR_Y + cardH - 2, w - 8, 2, C_RULE);
        displayGfx().fillRect(x + 4, BAR_Y, 2, cardH, C_RULE);
        displayGfx().fillRect(x + w - 6, BAR_Y, 2, cardH, C_RULE);
        uiDrawText(x + (w - uiTextWidth(top[i], 2)) / 2, BAR_Y + BAR_TOP_Y, 2, C_TEXT, C_BG,
                   top[i]);
        uiDrawText(x + (w - uiTextWidth(sub[i], BAR_SUB_SIZE)) / 2, BAR_Y + BAR_SUB_Y,
                   BAR_SUB_SIZE, C_DIM, C_BG, sub[i]);
    }
#if defined(BOARD_LCD35B)
    uiDrawText((SCR_W - uiTextWidth(scheduleHint, 1)) / 2, BAR_Y + cardH + 3, 1, C_DIM, C_BG,
               scheduleHint);
#endif
#endif
}

static void drawBandFrame() {
    displayGfx().drawRect(BAND_X, BAND_Y, BAND_W, BAND_H, C_RULE);
    displayGfx().fillRect(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, C_BG);
#if !LYREBIRD_UI_GALAXY
    static const float marks[] = {500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f};
    displayGfx().setTextSize(1);
    displayGfx().setTextColor(C_GRID, C_BG);
    for (float f : marks) {
        int y = yForF0(f);
        for (int x = PLOT_X; x < PLOT_X + PLOT_W; x += 6) displayGfx().drawPixel(x, y, C_GRID);
    }
#endif
}

// ---- public ----------------------------------------------------------------

void uiInit() {
#if !LYREBIRD_UI_GALAXY
    s_logSpan = logf(F_SPAN);
#endif
    displayGfx().setTextWrap(false);
    SCR_W = displayGfx().width();
    SCR_H = displayGfx().height();
#if !defined(BOARD_LCD185C)
    if (!s_bottomPixels) {
        s_bottomPixels = (uint16_t*)heap_caps_malloc(
            SCR_W * BAR_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_bottomPixels) Serial.println("ui: bottom buffer allocation failed");
    }
#endif
#if LYREBIRD_UI_GALAXY
    galaxyInit(PLOT_X, PLOT_Y, PLOT_W, PLOT_H);
#endif
#if LYREBIRD_GALAXY_DIAG
    // Layout dump: the header blit covers 0..HEAD_H, the band frame is drawn at
    // BAND_Y with BAND_H, and the galaxy canvas sits at PLOT_X/PLOT_Y. If the
    // band overlaps the header on the panel, the numbers below say which of the
    // three is out of place instead of leaving it to guesswork.
    Serial.printf("ui layout: panel=%dx%d HEAD_H=%d SUB_Y=%d VOL_Y=%d VOL_H=%d "
                  "BAND=(%d,%d %dx%d) PLOT=(%d,%d %dx%d) BAR_Y=%d BAR_H=%d\n",
                  SCR_W, SCR_H, HEAD_H, SUB_Y, VOL_Y, VOL_H,
                  BAND_X, BAND_Y, BAND_W, BAND_H,
                  PLOT_X, PLOT_Y, PLOT_W, PLOT_H, BAR_Y, BAR_H);
#endif
}

void uiFullRedraw() {
    displayGfx().fillScreen(C_BG);
    drawHead();
    drawBandFrame();
    drawVolumeBar();
    drawBottomStrip();
#if LYREBIRD_UI_GALAXY
    galaxyReset();
#else
    s_sweepX = 0;
#endif
    displayFlush();
}

void uiChrome() {
    drawHead();
    drawVolumeBar();
    drawBottomStrip();
    displayFlush();
}

void uiFrame() {
    SyrinxVoiceInfo voices[SYRINX_MAX_VOICES];
    int n = syrinxSnapshot(voices, SYRINX_MAX_VOICES);

#if LYREBIRD_UI_GALAXY
    galaxyFrame();
#else
    bool all = chorusAllBirds();
    static const float marks[] = {500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f};
    for (int dx = 0; dx < SWEEP_STEP; dx++) {
        int col = s_sweepX + dx;
        displayGfx().drawFastVLine(PLOT_X + col, PLOT_Y, PLOT_H, C_BG);
        if ((col % 6) == 0) {
            for (float f : marks) displayGfx().drawPixel(PLOT_X + col, yForF0(f), C_GRID);
        }
    }
    for (int i = 0; i < n; i++) {
        if (voices[i].env <= 0.004f) continue;
        int y = yForF0(voices[i].f0);
        uint16_t c = uiVoiceColor(voices[i].tag, voices[i].env, all);
        int top = y - 1 < PLOT_Y ? PLOT_Y : y - 1;
        int h = (top + 3 > PLOT_Y + PLOT_H) ? PLOT_Y + PLOT_H - top : 3;
        displayGfx().fillRect(PLOT_X + s_sweepX, top, SWEEP_STEP, h, c);
    }
    s_sweepX = (s_sweepX + SWEEP_STEP) % PLOT_W;
    displayGfx().drawFastVLine(PLOT_X + s_sweepX, PLOT_Y, PLOT_H, C_RULE);
#endif

#if !defined(BOARD_LCD185C)
    drawReadouts();
#endif
    displayFlush();
}