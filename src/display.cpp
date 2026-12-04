#include "display.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <stdlib.h>

#include "board_config.h"

#ifndef LYREBIRD_PANEL_SELFTEST
#define LYREBIRD_PANEL_SELFTEST 0
#endif

// Vanilla reproduction of the vendor Arduino demo (08_gfx_helloworld).
//
// All three Waveshare 3.5B Arduino sketches use exactly:
//   new Arduino_AXS15231B(bus, -1, 0, false, 320, 480)   // no init table
//   gfx->begin()                                         // 40 MHz default
// i.e. the library's own axs15231b_180640_init_operations, rotation 0 and
// native 320x480. That combination is the only one proven to light this panel,
// so it is the reference point for bisecting the "narrow band + black field"
// symptom. This switch is temporary; delete it once the panel is confirmed.
#ifndef LYREBIRD_35B_VANILLA
#define LYREBIRD_35B_VANILLA 0
#endif

#if defined(BOARD_LCD185C)
#include "st77916_lcd185c_init.h"
#elif defined(BOARD_LCD35B)
#include "axs15231b_35b_init.h"
#elif defined(BOARD_RLCD42)
#include "st7305_panel.h"
#endif

// ---- buses / panels ----
static Arduino_ESP32QSPI s_bus(
    board::LCD_CS, board::LCD_SCLK,
    board::LCD_SDIO0, board::LCD_SDIO1, board::LCD_SDIO2, board::LCD_SDIO3);

#if defined(BOARD_LCD35B)
// AXS15231B native 320x480 portrait panel, driven at rotation 0.
//
// WHY rotation 0 and NOT 1:
//   Hardware rotation 1 (MADCTL = MX|MV) was tried and left the panel black on
//   hardware. The vendor ESP-IDF reference project (esp32-s3-webradio-podcast)
//   does not use MADCTL rotation either: it keeps the controller at rotation 0
//   and rotates in software. So the controller stays at rotation 0.
//
// WHY a full-screen PSRAM canvas instead of drawing straight to the panel:
//   Blitting only sub-rectangles (the 320x78 header, the 306x236 band, the
//   320x148 card bar) put every region at the top of the panel instead of at its
//   own Y offset - the characterising symptom of a partial-address-window write
//   going wrong. The earlier landscape build, which pushed ONE full-frame bitmap
//   per frame, was confirmed on hardware to fill the whole screen correctly.
//   So the working path is "single full-frame blit", and this restores it while
//   keeping the portrait 320x480 layout: the UI draws into s_canvas and
//   displayFlush() pushes that one bitmap. No rotation anywhere - the canvas and
//   the panel share the same 320x480 geometry, so it is a straight copy.
//
// Two init paths, selected by LYREBIRD_35B_VANILLA:
//  VANILLA=1  the library's own axs15231b_180640_init_operations (what every
//             vendor Arduino sketch uses, and the table proven to light this
//             panel on hardware).
//  VANILLA=0  the Waveshare ESP-IDF vendor table from bsp_display.c.
//
// Neither choice affects the geometry fault described above: both were tried on
// hardware and the picture stayed wrong, which is how the sub-rectangle blits
// were ruled out as the cause rather than the init table.
#if LYREBIRD_35B_VANILLA
static Arduino_AXS15231B s_gfx(&s_bus, GFX_NOT_DEFINED, 0 /*rot*/, false /*ips*/,
                               board::TP_RAW_W, board::TP_RAW_H);
#else
static Arduino_AXS15231B s_gfx(&s_bus, GFX_NOT_DEFINED, 0 /*rot*/, false /*ips*/,
                               board::TP_RAW_W, board::TP_RAW_H,
                               0, 0, 0, 0,
                               axs15231b_35b_init, sizeof(axs15231b_35b_init));
#endif
// Full-screen portrait surface the UI draws into. Same 320x480 geometry as the
// panel, rotation 0, so Arduino_Canvas's flush() is a straight full-frame copy.
static PsramCanvas* s_canvas = nullptr;
static constexpr int TCA_ADDR = 0x20;
static bool s_blAttached = false;

static void tcaWrite(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(TCA_ADDR);
    Wire.write(reg); Wire.write(val);
    Wire.endTransmission();
}

// TCA9554 has no per-pin register on the wire: every write replaces the whole
// port, so a naive "set PIN1" would silently clobber the other pins' state.
// The official Waveshare firmware therefore uses a read-modify-write helper
// (esp_io_expander / TCA9554::pinMode1 + write1). Mirror that: read the
// register, patch only bit 1, write it back. PIN0 and PIN2..7 stay untouched.
static bool tcaRead(uint8_t reg, uint8_t* out) {
    Wire.beginTransmission(TCA_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(TCA_ADDR, 1) != 1) return false;
    if (Wire.available() < 1) return false;
    *out = (uint8_t)Wire.read();
    return true;
}

static void tcaSetPin1Output(bool level) {
    uint8_t cfg = 0xFF;
    uint8_t out = 0x00;
    // If the config read fails, fall back to the documented reset value
    // (0xFF = all inputs) and keep the remaining pins as inputs.
    tcaRead(0x03, &cfg);
    const uint8_t newCfg = (uint8_t)(cfg & ~0x02);   // bit1 = output
    if (newCfg != cfg) tcaWrite(0x03, newCfg);

    tcaRead(0x01, &out);
    const uint8_t newOut = level ? (uint8_t)(out | 0x02) : (uint8_t)(out & ~0x02);
    if (newOut != out) tcaWrite(0x01, newOut);
}
#elif defined(BOARD_LCD185C)
static Arduino_ST77916 s_gfx(&s_bus, GFX_NOT_DEFINED, 0 /*rot*/, true /*ips*/,
                             board::LCD_WIDTH, board::LCD_HEIGHT,
                             0, 0, 0, 0,
                             st77916_lcd185c_init, sizeof(st77916_lcd185c_init));
static constexpr int PIN_BL = 5;   // LCD backlight (high = on)
static constexpr int TCA_ADDR = 0x20;
static uint8_t s_tcaOut = 0x03;

static void tcaWrite(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(TCA_ADDR);
    Wire.write(reg); Wire.write(val);
    Wire.endTransmission();
}
static void pulseResetBit(uint8_t bit) {
    s_tcaOut &= (uint8_t)~bit; tcaWrite(0x01, s_tcaOut); delay(30);
    s_tcaOut |= bit;           tcaWrite(0x01, s_tcaOut); delay(150);
}
#elif defined(BOARD_RLCD42)

// ---- ESP32-S3-RLCD-4.2 (ST7305, 400x300 单色全反射屏) ----
// 面板只有黑白两级（1 bpp）而且没有背光，所以 UI 画在整屏 PSRAM 画布里，
// displayFlush() 再把整帧抖动成 1 bpp、按厂商排布打包后一次推给面板。
static St7305Panel s_panel(board::LCD_WIDTH, board::LCD_HEIGHT);
static PsramCanvas* s_canvas = nullptr;
#else
static Arduino_CO5300 s_gfx(
    &s_bus, board::LCD_RESET, 0, board::LCD_WIDTH, board::LCD_HEIGHT, 0, 0, 0, 0);
#endif

// ---- PSRAM canvas (kept for both boards) ----
PsramCanvas::PsramCanvas(int16_t w, int16_t h, Arduino_G* output, int16_t x,
                         int16_t y, uint8_t r)
    : Arduino_Canvas(w, h, output, x, y, r) {}

// Full-screen PSRAM surface used by the 3.5B so the UI can be composed locally
// and pushed to the panel as ONE bitmap per frame (the path proven on hardware).
// Created at rotation 0 and 320x480, i.e. exactly the panel's own geometry, so
// flush() is a plain full-frame copy with no transposition anywhere.

bool PsramCanvas::begin(int32_t) {
    if (_framebuffer) return true;
    // NOTE: the backing store is always _width x _height of the CURRENT
    // rotation, because Arduino_GFX::setRotation() swaps them. Every surface
    // built on this class is created at rotation 0, so no swap ever happens and
    // the allocation matches the drawn area exactly.
    const size_t bytes = (size_t)width() * (size_t)height() * sizeof(uint16_t);
    _framebuffer = (uint16_t*)heap_caps_aligned_alloc(
        16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return _framebuffer != nullptr;
}

static bool clipSegment(float& x0, float& y0, float& x1, float& y1,
                        int16_t w, int16_t h, float margin) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    float t0 = 0.0f;
    float t1 = 1.0f;

    const auto test = [&](float p, float q) {
        if (p == 0.0f) return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
        return true;
    };

    if (!test(-dx, x0 + margin) || !test(dx, (float)w - 1.0f + margin - x0)
        || !test(-dy, y0 + margin) || !test(dy, (float)h - 1.0f + margin - y0)) {
        return false;
    }

    const float nx0 = x0 + t0 * dx;
    const float ny0 = y0 + t0 * dy;
    const float nx1 = x0 + t1 * dx;
    const float ny1 = y0 + t1 * dy;
    x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
    return true;
}

void PsramCanvas::drawSpot(int32_t x, int32_t y, float r, uint16_t color) {
    if (!_framebuffer || !isfinite(r) || r <= 0.0f) return;
    const float maxDimension = (float)(width() > height() ? width() : height());
    if (r > maxDimension * 2.0f) return;
    const float fx = (float)x;
    const float fy = (float)y;
    if (fx + r < 0.0f || fy + r < 0.0f
        || fx - r > (float)(width() - 1) || fy - r > (float)(height() - 1)) {
        return;
    }
    int16_t radius = (int16_t)(r + 0.5f);
    if (radius < 1) radius = 1;
    fillCircle(x, y, radius, color);
}

void PsramCanvas::drawWedgeLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                float r0, float r1, uint16_t color) {
    if (!_framebuffer || !isfinite(r0) || !isfinite(r1)) return;
    if (r0 < 0.0f) r0 = 0.0f;
    if (r1 < 0.0f) r1 = 0.0f;

    const float maxR = r0 > r1 ? r0 : r1;
    const float maxDimension = (float)(width() > height() ? width() : height());
    if (maxR > maxDimension * 2.0f) return;

    float fx0 = (float)x0;
    float fy0 = (float)y0;
    float fx1 = (float)x1;
    float fy1 = (float)y1;
    if (fmaxf(fx0, fx1) + maxR < 0.0f || fmaxf(fy0, fy1) + maxR < 0.0f
        || fminf(fx0, fx1) - maxR > (float)(width() - 1)
        || fminf(fy0, fy1) - maxR > (float)(height() - 1)) {
        return;
    }
    if (!clipSegment(fx0, fy0, fx1, fy1, width(), height(), maxR)) return;

    const float dx = fx1 - fx0;
    const float dy = fy1 - fy0;
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.0f) {
        drawSpot((int32_t)lroundf(fx1), (int32_t)lroundf(fy1), maxR, color);
        return;
    }

    const float px = -dy / len;
    const float py = dx / len;
    const int16_t ax0 = (int16_t)lroundf(fx0 + px * r0);
    const int16_t ay0 = (int16_t)lroundf(fy0 + py * r0);
    const int16_t bx0 = (int16_t)lroundf(fx0 - px * r0);
    const int16_t by0 = (int16_t)lroundf(fy0 - py * r0);
    const int16_t ax1 = (int16_t)lroundf(fx1 + px * r1);
    const int16_t ay1 = (int16_t)lroundf(fy1 + py * r1);
    const int16_t bx1 = (int16_t)lroundf(fx1 - px * r1);
    const int16_t by1 = (int16_t)lroundf(fy1 - py * r1);

    fillTriangle(ax0, ay0, ax1, ay1, bx1, by1, color);
    fillTriangle(ax0, ay0, bx1, by1, bx0, by0, color);
    drawSpot((int32_t)lroundf(fx0), (int32_t)lroundf(fy0), r0, color);
    drawSpot((int32_t)lroundf(fx1), (int32_t)lroundf(fy1), r1, color);
}

bool boardDisplayBegin() {
    Wire.begin(board::IIC_SDA, board::IIC_SCL);
#if defined(BOARD_LCD35B)
    Wire.setClock(400000);
    // TCA9554: only EXIO1 is driven, exactly like the factory ESP-IDF image
    // (io_expander_init: set_dir(PIN_1, OUTPUT) -> level 0 -> 100 ms -> level 1
    // -> 200 ms). The Arduino demo adds a high pulse before the low one; the
    // factory sequence is the authoritative one for this product.
    // PIN0 is deliberately left untouched - the demo firmware never drives it,
    // so pulling it low could hold something unintended in reset.
    tcaSetPin1Output(false);
    delay(100);
    tcaSetPin1Output(true);
    delay(200);

    // Backlight PWM: 5 kHz / 10 bit, same as the official BSP (LEDC timer0 ch0).
    s_blAttached = ledcAttach(board::LCD_BL, 5000, 10);
    ledcWrite(board::LCD_BL, 0);

    // Speed: the vendor Arduino demo calls gfx->begin() with NO argument, so it
    // runs at Arduino_AXS15231B's own default of 32 MHz, and its source comment
    // says "AXS15231B Maximum supported speed" = 32 MHz. We previously forced
    // 40 MHz, which overclocks the panel bus and can corrupt the init stream and
    // every pixel write -> black panel. Match the verified demo exactly.
    const bool ok = s_gfx.begin();
    if (ok) {
        // The vendor sketch turns the backlight ON right after gfx->begin() and
        // BEFORE drawing. Ours used to leave it at 0 until displaySetBrightness()
        // at the very end of this function - i.e. the 8 s self-test image was
        // being painted on a backlight that was still off, so it looked black.
        displaySetBrightness(200);
#if LYREBIRD_PANEL_SELFTEST
        // Panel self test, modelled one-to-one on the vendor sketch
        // 08_gfx_helloworld which is proven to light this panel:
        //   Arduino_AXS15231B(bus, -1, 0 /*rotation*/, false, 320, 480)
        //   gfx->begin()            -> 32 MHz
        // and painting through Arduino_Canvas::flush() -> draw16bitRGBBitmap().
        // Native geometry is 320x480 portrait and the controller stays at
        // rotation 0, so the frame drawn here is the panel's own orientation.
        {
            const int16_t w = s_gfx.width();
            const int16_t h = s_gfx.height();
            Serial.printf("selftest: rotation 0 (%dx%d) 4 horizontal bands\n", w, h);
            uint16_t* fb = (uint16_t*)heap_caps_malloc(
                (size_t)w * h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!fb) {
                Serial.println("selftest: framebuffer alloc failed");
            } else {
                // Four horizontal bands, top to bottom: red / green / blue / white.
                for (int16_t y = 0; y < h; y++) {
                    const int band = (int)((int32_t)y * 4 / h);
                    uint16_t c = 0xF800;                  // red
                    if (band == 1) c = 0x07E0;            // green
                    else if (band == 2) c = 0x001F;       // blue
                    else if (band == 3) c = 0xFFFF;       // white
                    for (int16_t x = 0; x < w; x++) fb[(int32_t)y * w + x] = c;
                }
                s_gfx.draw16bitRGBBitmap(0, 0, fb, w, h);
                Serial.println("selftest: 4-band portrait drawn");
                heap_caps_free(fb);
                delay(8000);
            }
        }
#endif
        // The vendor demo fills black through a Canvas too; keep the same call so
        // the steady state after the self test matches the proven sketch.
        s_gfx.fillScreen(RGB565_BLACK);

        // Compose the UI in PSRAM and push one full frame at a time (see the
        // note on s_canvas). 320x480x2 = 307200 bytes from the octal PSRAM.
        // Output target is the panel; spelled out so the 6-arg overload is
        // selected (a literal 0 would be ambiguous with the int16_t x,y form).
        s_canvas = new PsramCanvas(board::LCD_WIDTH, board::LCD_HEIGHT,
                                   (Arduino_G*)&s_gfx, 0, 0, 0);
        const bool canvasOk = s_canvas && s_canvas->begin();
        Serial.printf("display: %dx%d full-frame canvas %s (%u PSRAM free)\n",
                      board::LCD_WIDTH, board::LCD_HEIGHT,
                      canvasOk ? "ok" : "FAILED", (unsigned)ESP.getFreePsram());
        if (!canvasOk) {
            delete s_canvas;
            s_canvas = nullptr;
        }
    }
    displaySetBrightness(200);
    return ok;
#elif defined(BOARD_LCD185C)
    // TCA9554: EXIO1=触摸复位, EXIO2=LCD 复位 (输出)
    tcaWrite(0x03, 0xFC);
    tcaWrite(0x01, 0x03);
    pulseResetBit(0x01);
    pulseResetBit(0x02);

    pinMode(PIN_BL, OUTPUT);
    digitalWrite(PIN_BL, 0);
    const bool ok = s_gfx.begin(40000000);
    if (ok) s_gfx.fillScreen(RGB565_BLACK);
    digitalWrite(PIN_BL, 1);
    return ok;
#elif defined(BOARD_RLCD42)
    // ST7305：复位 + 初始化命令表 + 先刷一帧全白，确认面板已经点亮。
    const bool ok = s_panel.begin(10000000);   // 厂商 10_FactoryProgram demo 用的 10 MHz
    if (!ok) {
        Serial.println("display: ST7305 初始化失败");
        return false;
    }
    // 整屏画布（400x300x2 = 240000 字节，走 octal PSRAM）。
    // 输出目标写明是面板，避免命中 PsramCanvas 那个有歧义的构造重载。
    s_canvas = new PsramCanvas(board::LCD_WIDTH, board::LCD_HEIGHT,
                               (Arduino_G*)&s_panel, 0, 0, 0);
    const bool canvasOk = s_canvas && s_canvas->begin();
    Serial.printf("display: %dx%d 整帧画布 %s（%u PSRAM free）\n",
                  board::LCD_WIDTH, board::LCD_HEIGHT,
                  canvasOk ? "ok" : "FAILED", (unsigned)ESP.getFreePsram());
    if (!canvasOk) {
        delete s_canvas;
        s_canvas = nullptr;
    }
    return true;
#else
    if (!s_gfx.begin()) return false;
    s_bus.writeC8D8(0x36, 0xA0);
    s_gfx.fillScreen(RGB565_BLACK);
    s_gfx.setBrightness(200);
    return true;
#endif
}

// ---- display surface ----
//
// The two smaller boards draw straight to their panel object, which keeps the
// incremental refresh path (only the drawn region is pushed). The 3.5B instead
// returns its full-frame PSRAM canvas: composing locally and pushing one bitmap
// per frame is the only write path confirmed to address the whole panel
// correctly (see the note on s_canvas).

#if defined(BOARD_LCD35B)
Arduino_GFX& displayGfx() { return s_canvas ? (Arduino_GFX&)*s_canvas : (Arduino_GFX&)s_gfx; }
#elif defined(BOARD_RLCD42)
// UI 一律画在整屏画布上；画布没建起来时退回面板对象（此时绘制是空操作）。
Arduino_GFX& displayGfx() { return s_canvas ? (Arduino_GFX&)*s_canvas : (Arduino_GFX&)s_panel; }
#else
Arduino_GFX& displayGfx() { return s_gfx; }
#endif
Arduino_ESP32QSPI& displayBus() { return s_bus; }

#if defined(BOARD_LCD35B) || defined(BOARD_RLCD42)
// Push the composed frame. Arduino_Canvas::flush() calls the panel's
// draw16bitRGBBitmap(0, 0, framebuffer, w, h) - one full-frame transfer.
// On the RLCD-4.2 that call is what dithers the frame down to 1 bpp and
// pushes it to the ST7305.
void displayFlush() { if (s_canvas) s_canvas->flush(); }
#else
// No intermediate surface to push: drawing already went to the panel. Kept as a
// no-op so shared UI code can call it unconditionally.
void displayFlush() {}
#endif

// The surface other layers (the galaxy band) must composite INTO, rather than
// blitting straight to the panel. On the 3.5B that is the full-frame canvas, so
// a band flush lands in the frame that displayFlush() will push. On the other
// boards both are the panel itself, so their behaviour is unchanged.
Arduino_G& displaySurface() {
#if defined(BOARD_LCD35B)
    return s_canvas ? (Arduino_G&)*s_canvas : (Arduino_G&)s_gfx;
#elif defined(BOARD_RLCD42)
    return s_canvas ? (Arduino_G&)*s_canvas : (Arduino_G&)s_panel;
#else
    return (Arduino_G&)s_gfx;
#endif
}

// Only the canvas keeps a readable copy of the frame; the other boards write
// through to an SPI panel, so there is nothing to hand back.
uint16_t* displayFrameBuffer() {
#if defined(BOARD_LCD35B) || defined(BOARD_RLCD42)
    return s_canvas ? s_canvas->getFramebuffer() : nullptr;
#else
    return nullptr;
#endif
}

void displaySetBrightness(uint8_t value) {
#if defined(BOARD_LCD35B)
    if (!s_blAttached) return;
    // 0..255 -> 0..1023 duty (10-bit)
    ledcWrite(board::LCD_BL, (uint32_t)value * 1023u / 255u);
#elif defined(BOARD_LCD185C)
    digitalWrite(PIN_BL, value > 0 ? HIGH : LOW);
#elif defined(BOARD_RLCD42)
    // 全反射屏没有背光，亮度不可调（屏幕靠环境光成像），这里直接忽略。
    (void)value;
#else
    s_gfx.setBrightness(value);
#endif
}

#if defined(BOARD_RLCD42)
uint32_t displayPanelFrames() { return s_panel.framesPushed(); }
uint32_t displayPanelLastFrameMs() { return s_panel.lastFrameMs(); }
uint32_t displayPanelLastPackMs() { return s_panel.lastPackMs(); }
#endif

void displaySetSleep(bool sleep) {
#if defined(BOARD_RLCD42)
    if (sleep) s_panel.displayOff();
    else s_panel.displayOn();
#else
    if (sleep) s_gfx.displayOff();
    else s_gfx.displayOn();
#endif
}