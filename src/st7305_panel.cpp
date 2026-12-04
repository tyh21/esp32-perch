#include "board_config.h"

#if defined(BOARD_RLCD42)

// ST7305 单色屏驱动（Waveshare ESP32-S3-RLCD-4.2）。
//
// 协议完全照抄厂商固件（ESP32-S3-RLCD-4.2-Demo/10_FactoryProgram 的
// components/port_bsp/display_bsp.cpp，以及 BSP 里同名的 display_bsp.cpp）：
//   * 初始化命令表用 BSP 那一版（与 solar_os 的 rlcd_waveshare_settings 一致）；
//   * 复位时序 50ms 高 / 20ms 低 / 50ms 高；
//   * 整帧写入前先 CASET(0x12,0x2A) + RASET(0x00,0xC7)，再 0x2C 写 15000 字节。
#include "st7305_panel.h"

#include <SPI.h>
#include <esp_heap_caps.h>
#include <string.h>

// 像素极性：1 = 白（亮），0 = 黑（暗）。
// 厂商固件 RLCD_ColorClear(ColorWhite) 就是 memset(0xFF)，界面上文字（深色）
// 写 0、背景（浅色）写 1，所以这里保持同样的约定。
// 像素极性。
// 默认 0 = 暗底亮字：背景(黑)压暗，文字/线条/星点(白)提亮，
// 星图那种"暗背景 + 稀疏亮点"才成立——反色会把暗淡的星点变成
// 亮底上的亮点，等于把整片星图抹掉。
// 置 1 则整体反过来（亮底暗字），适合想要纸面观感时切换。
#ifndef LYREBIRD_RLCD42_INVERT
#define LYREBIRD_RLCD42_INVERT 0
#endif

// 开机自检图案：前 12 秒依次推 全白 / 全黑 / 棋盘 / 竖条纹，
// 用来区分"面板没被驱动"和"画面内容太暗"两种情况。之后回到正常 UI。
// 开机自检图案：1 = 开机 12 秒依次推 全白 / 全黑 / 棋盘 / 竖条纹，
// 用来快速判断"面板没被驱动"还是"画面内容有问题"。平时关掉。
// 需要时在 platformio.ini 的 build_flags 里加 -DLYREBIRD_RLCD42_SELFTEST=1。
#ifndef LYREBIRD_RLCD42_SELFTEST
#define LYREBIRD_RLCD42_SELFTEST 0
#endif

namespace {

// 8x8 Bayer 有序抖动矩阵：把 RGB565 的亮度压成 1 bit 时的阈值表。
// 选有序抖动而不是误差扩散，是因为界面里大量是实心色块（文字、边框），
// 有序抖动能保持字形干净；Floyd-Steinberg 会在笔画边缘拖出灰边。
const uint8_t kBayer8[64] = {
     0, 32,  8, 40,  2, 34, 10, 42,
    48, 16, 56, 24, 50, 18, 58, 26,
    12, 44,  4, 36, 14, 46,  6, 38,
    60, 28, 52, 20, 62, 30, 54, 22,
     3, 35, 11, 43,  1, 33,  9, 41,
    51, 19, 59, 27, 49, 17, 57, 25,
    15, 47,  7, 39, 13, 45,  5, 37,
    63, 31, 55, 23, 61, 29, 53, 21,
};

inline uint8_t luma565(uint16_t c) {
    const uint8_t r = (c >> 11) & 0x1F;
    const uint8_t g = (c >> 5) & 0x3F;
    const uint8_t b = c & 0x1F;
    // 5/6/5 -> 8 位亮度，权重 0.299 / 0.587 / 0.114。
    // 注意：r/g/b 是 5/6/5 的原始值，不是 8 位值，权重必须按
    //   0.299*255/31, 0.587*255/63, 0.114*255/31
    // 换算后再右移 5 位，否则输出会被压到 0..49，
    // 那样几乎所有像素都低于抖动阈值，整个画面会变成稀疏点阵。
    // 校核：白色 (31,63,31) -> (31*79 + 63*76 + 31*30) >> 5 = 255。
    return (uint8_t)((r * 79 + g * 76 + b * 30) >> 5);
}

}  // namespace

St7305Panel::St7305Panel(int16_t width, int16_t height)
    : Arduino_GFX(width, height) {
    // 打包缓冲放内部 RAM：只有 15 KB，但打包时是散写，放 PSRAM 会慢好几倍。
    const size_t bytes = (size_t)width * (size_t)height / 8;
    s_packed = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (s_packed) memset(s_packed, 0xFF, bytes);
    else Serial.println("st7305: 帧缓冲申请失败");
}

bool St7305Panel::begin(int32_t speed) {
    if (!s_packed) return false;

    pinMode(board::LCD_RESET, OUTPUT);
    digitalWrite(board::LCD_RESET, HIGH);
    pinMode(board::LCD_DC, OUTPUT);
    digitalWrite(board::LCD_DC, HIGH);

    // SPI.begin 的参数顺序是 (sck, miso, mosi, ss)。
    //
    // 片选必须自己驱动：Arduino-ESP32 3.x 的 SPIClass::begin() 只是把 ss
    // 记下来，只有显式调用 setHwCs(true) 才会把 GPIO 接到硬件 SS 信号上；
    // 不调用的话 CS 一直是高电平，面板一个字节都收不到（表现为整屏无变化）。
    // 这里直接用 GPIO 软件片选，时序完全自己控制。
    pinMode(board::LCD_CS, OUTPUT);
    digitalWrite(board::LCD_CS, HIGH);
    SPI.begin(board::LCD_SCLK, -1, board::LCD_MOSI, -1);
    s_spiClock = speed > 0 ? (uint32_t)speed : 10000000u;

    // 复位：50ms 高 -> 20ms 低 -> 50ms 高（厂商时序）
    digitalWrite(board::LCD_RESET, HIGH);
    delay(50);
    digitalWrite(board::LCD_RESET, LOW);
    delay(20);
    digitalWrite(board::LCD_RESET, HIGH);
    delay(50);

    // 初始化命令表（厂商 BSP 版）
    static const uint8_t kInit[] = {
        0xD6, 0x17, 0x02,                 // NVM Load Control
        0xD1, 0x01,                       // Booster Enable
        0xC0, 0x11, 0x04,                 // Gate Voltage Control
        0xC1, 0x69, 0x69, 0x69, 0x69,     // VSHP
        0xC2, 0x19, 0x19, 0x19, 0x19,     // VSHN
        0xC4, 0x4B, 0x4B, 0x4B, 0x4B,     // VFP
        0xC5, 0x19, 0x19, 0x19, 0x19,     // VVS
        0xD8, 0x80, 0xE9,                 // VDV
        0xB2, 0x02,                       // Display Control
        0xB3, 0xE5, 0xF6, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45,
        0xB4, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45,
        0x62, 0x32, 0x03, 0x1F,           // Gate Timing
        0xB7, 0x13,                       // VDD
        0xB0, 0x64,                       // VCM
    };
    size_t i = 0;
    while (i < sizeof(kInit)) {
        const uint8_t cmd = kInit[i++];
        sendCommand(cmd);
        // 每个命令的参数个数由命令自己决定，这里用一张对照表。
        uint8_t params = 0;
        switch (cmd) {
            case 0xD6: case 0xC0: case 0xD8: params = 2; break;
            case 0x62: params = 3; break;
            case 0xD1: case 0xB2: case 0xB7: case 0xB0: params = 1; break;
            case 0xC1: case 0xC2: case 0xC4: case 0xC5: params = 4; break;
            case 0xB3: params = 10; break;
            case 0xB4: params = 8; break;
            default: params = 0; break;
        }
        for (uint8_t p = 0; p < params; p++) sendParam(kInit[i++]);
    }

    sendCommand(0x11);   // Sleep Out
    delay(200);
    sendCommand(0xC9); sendParam(0x00);
    sendCommand(0x36); sendParam(0x48);   // MADCTL: MX | BGR
    sendCommand(0x3A); sendParam(0x11);   // Pixel Format: RGB565
    sendCommand(0xB9); sendParam(0x20);
    sendCommand(0xB8); sendParam(0x29);
    sendCommand(0x21);                   // Display Inversion On
    sendCommand(0x35); sendParam(0x00);  // TEON
    sendCommand(0xD0); sendParam(0xFF);
    sendCommand(0x38);                   // HPM（高性能刷新模式）
    sendCommand(0x29);                   // Display On

    // 整屏窗口：列 0x12..0x2A（12 像素一个单位，25 个单位 = 300px），
    // 行 0x00..0xC7（2 行一个单位，200 个单位 = 400px）。
    sendCommand(0x2A); sendParam(0x12); sendParam(0x2A);
    sendCommand(0x2B); sendParam(0x00); sendParam(0xC7);

    // 先刷一帧全白，确认面板已经点亮
    memset(s_packed, 0xFF, (size_t)width() * (size_t)height() / 8);
    pushPackedFrame();

    s_ready = true;
    s_bootMs = millis();
    Serial.printf("st7305: %dx%d 1bpp, SPI %u Hz, %u bytes/frame\n",
                  (int)width(), (int)height(), (unsigned)s_spiClock,
                  (unsigned)((size_t)width() * (size_t)height() / 8));
    return true;
}

void St7305Panel::sendCommand(uint8_t cmd) {
    SPI.beginTransaction(SPISettings(s_spiClock, MSBFIRST, SPI_MODE0));
    digitalWrite(board::LCD_CS, LOW);
    digitalWrite(board::LCD_DC, LOW);
    SPI.transfer(cmd);
    digitalWrite(board::LCD_DC, HIGH);
    SPI.endTransaction();
    digitalWrite(board::LCD_CS, HIGH);
}

void St7305Panel::sendParam(uint8_t value) {
    SPI.beginTransaction(SPISettings(s_spiClock, MSBFIRST, SPI_MODE0));
    digitalWrite(board::LCD_CS, LOW);
    digitalWrite(board::LCD_DC, HIGH);
    SPI.transfer(value);
    SPI.endTransaction();
    digitalWrite(board::LCD_CS, HIGH);
}

void St7305Panel::sendParams(const uint8_t* values, uint32_t len) {
    if (!len) return;
    SPI.beginTransaction(SPISettings(s_spiClock, MSBFIRST, SPI_MODE0));
    digitalWrite(board::LCD_CS, LOW);
    digitalWrite(board::LCD_DC, HIGH);
    SPI.writeBytes(values, len);
    SPI.endTransaction();
    digitalWrite(board::LCD_CS, HIGH);
}

void St7305Panel::pushPackedFrame() {
    const size_t bytes = (size_t)width() * (size_t)height() / 8;
    sendCommand(0x2A); sendParam(0x12); sendParam(0x2A);
    sendCommand(0x2B); sendParam(0x00); sendParam(0xC7);
    sendCommand(0x2C);
    sendParams(s_packed, (uint32_t)bytes);
    s_frames++;
}

// 按厂商排布写一个像素。
inline void setPackedPixel(uint8_t* out, int h, int x, int y, bool on) {
    const int invY = h - 1 - y;
    const int blockY = invY >> 2;
    const int localY = invY & 3;
    const int byteIndex = (x >> 1) * (h >> 2) + blockY;
    const int bitIndex = 7 - ((localY << 1) | (x & 1));
    if (on) out[byteIndex] |= (uint8_t)(1 << bitIndex);
}

void St7305Panel::pushSelfTest(uint32_t elapsedMs) {
    const int w = width();
    const int h = height();
    const size_t bytes = (size_t)w * (size_t)h / 8;
    memset(s_packed, 0, bytes);
    const uint32_t phase = elapsedMs / 3000;
    switch (phase) {
        case 0:
            memset(s_packed, 0xFF, bytes);   // 全 1
            break;
        case 1:
            break;                           // 全 0
        case 2:
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    if ((((x >> 4) + (y >> 4)) & 1) != 0)
                        setPackedPixel(s_packed, h, x, y, true);
            break;
        default:
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    if (((x >> 4) & 1) != 0)
                        setPackedPixel(s_packed, h, x, y, true);
            break;
    }
    if (phase != s_lastPhase) {
        s_lastPhase = phase;
        Serial.printf("selftest: phase %u (%s)\n", (unsigned)phase,
                      phase == 0 ? "全白" : phase == 1 ? "全黑"
                                 : phase == 2 ? "棋盘" : "竖条纹");
    }
}

void St7305Panel::packFrame(const uint16_t* rgb565) {
    const int w = width();
    const int h = height();
    const int bytesPerCol = h >> 2;   // 300/4 = 75
    uint8_t* out = s_packed;
    memset(out, 0, (size_t)w * h / 8);

    // 厂商横向排布：每个字节装 2 列 x 4 行，共 8 个像素；
    // 字节下标 = (x>>1)*bytesPerCol + ((h-1-y)>>2)，
    // 位序     = 7 - ((((h-1-y)&3)<<1) | (x&1))。
    //
    // 这里按画布的行顺序读（画布在 PSRAM，顺序读才快），再散写进 15 KB 的
    // 打包缓冲（内部 RAM，缓存得住）。反过来按字节读画布会让 PSRAM 每次都
    // 跨 4 条缓存行取同一列的像素，打包耗时从 ~6 ms 涨到 25 ms。
    for (int y = 0; y < h; y++) {
        const int invY = h - 1 - y;
        const int blockY = invY >> 2;
        const int localY = invY & 3;
        const uint16_t* row = rgb565 + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            const uint8_t lum = luma565(row[x]);
            const uint8_t threshold = kBayer8[(y & 7) * 8 + (x & 7)] * 4;
            uint8_t bit = (lum > threshold) ? 1 : 0;
#if LYREBIRD_RLCD42_INVERT
            bit = bit ? 0 : 1;
#endif
            if (!bit) continue;
            setPackedPixel(out, h, x, y, true);
        }
    }
}

void St7305Panel::draw16bitRGBBitmap(int16_t x, int16_t y, uint16_t* bitmap,
                                     int16_t w, int16_t h) {
    if (!s_ready || !s_packed || !bitmap || w <= 0 || h <= 0) return;
    // 只支持整帧推送（UI 就是整帧画的）。
    if (x != 0 || y != 0 || w != width() || h != height()) {
        Serial.println("st7305: 只支持整帧推送，忽略局部 blit");
        return;
    }
    const uint32_t t0 = millis();
#if LYREBIRD_RLCD42_SELFTEST
    if (s_bootMs != 0 && (millis() - s_bootMs) < 12000) {
        pushSelfTest(millis() - s_bootMs);
    } else {
        packFrame(bitmap);
    }
#else
    packFrame(bitmap);
#endif
    const uint32_t t1 = millis();
    pushPackedFrame();
    s_lastPackMs = t1 - t0;
    s_lastFrameMs = millis() - t0;
}

void St7305Panel::draw16bitRGBBitmap(int16_t x, int16_t y, const uint16_t bitmap[],
                                     int16_t w, int16_t h) {
    draw16bitRGBBitmap(x, y, const_cast<uint16_t*>(bitmap), w, h);
}

void St7305Panel::displayOn() {
    if (!s_ready) return;
    sendCommand(0x29);
}

void St7305Panel::displayOff() {
    if (!s_ready) return;
    sendCommand(0x28);
}

#endif  // BOARD_RLCD42
