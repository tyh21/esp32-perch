#pragma once

#include <Arduino_GFX_Library.h>

class PsramCanvas : public Arduino_Canvas {
public:
    // The output surface is always explicit: an implicit "draw to the panel"
    // form would be ambiguous against the int16_t x,y overload and silently
    // pick the wrong one.
    PsramCanvas(int16_t w, int16_t h, Arduino_G* output, int16_t x, int16_t y,
                uint8_t r = 0);

    bool begin(int32_t speed = GFX_SKIP_OUTPUT_BEGIN) override;
    void drawSpot(int32_t x, int32_t y, float r, uint16_t color);
    void drawWedgeLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                       float r0, float r1, uint16_t color);
};

bool boardDisplayBegin();
// Return the base class so the same UI code drives CO5300 or ST77916.
Arduino_GFX& displayGfx();
#if defined(BOARD_LCD14H)
// 14-handheld: PA enable lives on the PCA9557 IO expander (bit1), not a GPIO.
void boardPaEnable(bool enable);
#else
Arduino_ESP32QSPI& displayBus();
#endif
void displaySetBrightness(uint8_t value);
void displaySetSleep(bool sleep);
#if defined(BOARD_LCD14H)
// Bench diagnostics: dump the PCA9557 output/config registers and the GPIO42
// input level as the chip actually sees them, plus an I2C bus scan. Used to
// separate "panel not initialised" from "backlight not lit" on hardware.
void displayDiag();
#endif
// Push the composed frame to the panel. On the 3.5B this transfers the whole
// PSRAM canvas as one bitmap; on the other boards the UI already drew straight
// to the panel, so it is a no-op. Call once per frame after all drawing.
void displayFlush();
// The surface a compositing layer (the galaxy band) should render into. On the
// 3.5B this is the full-frame canvas, so band pixels land in the frame that
// displayFlush() pushes; on the other boards it is the panel itself.
Arduino_G& displaySurface();

// The composed frame, for the `shot` serial command: LCD_WIDTH * LCD_HEIGHT
// RGB565 pixels in panel order. nullptr on boards that draw straight to the
// panel (there is nothing to read back from an SPI display).
uint16_t* displayFrameBuffer();

#if defined(BOARD_RLCD42)
// Panel-side counters (ST7305): pushed frames, last frame time, last pack time.
uint32_t displayPanelFrames();
uint32_t displayPanelLastFrameMs();
uint32_t displayPanelLastPackMs();
#endif

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)(r & 0xF8) << 8) | ((uint16_t)(g & 0xFC) << 3) | (b >> 3);
}