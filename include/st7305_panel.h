#pragma once

#include <Arduino.h>
#include <Arduino_GFX_Library.h>

// Sitronix ST7305 —— Waveshare ESP32-S3-RLCD-4.2 的 4.2 吋全反射式单色屏。
//
// 这块屏和工程里另外三块不一样：
//   * 只有黑白两级（1 bpp），没有背光，靠环境光成像；
//   * 驱动 IC 走 SPI（不是 QSPI），原生 GRAM 是 300x400，工程按横向 400x300 用；
//   * 写入的字节不是 RGB565，而是厂商把 8 个像素压进 1 字节的特殊排布。
//
// 所以这里的做法是：UI 仍然画在 RGB565 的 PSRAM 画布上，推到屏上之前再把
// 整帧抖动成 1 bpp 并按厂商排布打包，一次整帧写入。
//
// 排布与厂商固件完全一致（10_FactoryProgram / ESP32-S3-RLCD-4.2 的
// DisplayPort::InitLandscapeLUT，横向 400x300）：
//   字节下标 = (x >> 1) * 75 + ((H-1-y) >> 2)
//   位序     = 7 - ((((H-1-y) & 3) << 1) | (x & 1))
// 即：每个字节装 2 列 x 4 行共 8 个像素，200 个字节列 x 75 个字节行 = 15000 字节。
// 字节值 1 = 白（亮），0 = 黑（暗），与厂商 RLCD_ColorClear(ColorWhite) 一致。
class St7305Panel : public Arduino_GFX {
public:
    St7305Panel(int16_t width, int16_t height);

    // speed = SPI 时钟（Hz）。厂商固件用 5 MHz，这里默认一致。
    bool begin(int32_t speed = 5000000) override;

    // Arduino_Canvas::flush() 最终落在这里：一次整帧。
    void draw16bitRGBBitmap(int16_t x, int16_t y, uint16_t* bitmap, int16_t w,
                            int16_t h) override;
    void draw16bitRGBBitmap(int16_t x, int16_t y, const uint16_t bitmap[], int16_t w,
                            int16_t h) override;

    // 这个类只是"帧接收端"，UI 一律画在画布上，所以下面这些一律空实现。
    void writePixelPreclipped(int16_t x, int16_t y, uint16_t color) override {}
    void drawBitmap(int16_t x, int16_t y, uint8_t* bitmap, int16_t w, int16_t h,
                    uint16_t color, uint16_t bg) override {}
    void drawIndexedBitmap(int16_t x, int16_t y, uint8_t* bitmap,
                           uint16_t* color_index, int16_t w, int16_t h,
                           int16_t x_skip = 0) override {}
    void draw3bitRGBBitmap(int16_t x, int16_t y, uint8_t* bitmap, int16_t w,
                           int16_t h) override {}
    void draw24bitRGBBitmap(int16_t x, int16_t y, uint8_t* bitmap, int16_t w,
                            int16_t h) override {}

    void displayOn() override;
    void displayOff() override;

    uint32_t framesPushed() const { return s_frames; }
    uint32_t lastFrameMs() const { return s_lastFrameMs; }
    uint32_t lastPackMs() const { return s_lastPackMs; }

private:
    void sendCommand(uint8_t cmd);
    void sendParam(uint8_t value);
    void sendParams(const uint8_t* values, uint32_t len);
    void pushPackedFrame();
    void packFrame(const uint16_t* rgb565);
    void pushSelfTest(uint32_t elapsedMs);

    uint8_t* s_packed = nullptr;   // 15000 字节的 1bpp 帧
    uint32_t s_spiClock = 10000000;
    uint32_t s_bootMs = 0;
    uint32_t s_lastPhase = 0xFFFFFFFF;
    uint32_t s_frames = 0;
    uint32_t s_lastFrameMs = 0;
    uint32_t s_lastPackMs = 0;
    bool s_ready = false;
};
