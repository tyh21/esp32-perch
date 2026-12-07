#pragma once

#include <stdint.h>

// Board pin/config selection.
//   default          : Waveshare ESP32-S3-Touch-AMOLED-2.16 (CO5300 480x480, CST9220, AXP2101, SPI-SD)
//   BOARD_LCD185C    : Waveshare ESP32-S3-Touch-LCD-1.85C  (ST77916 360x360, CST816, no PMIC, SDMMC)
//   BOARD_LCD35B     : Waveshare ESP32-S3-Touch-LCD-3.5B   (AXS15231B 480x320, AXS15231B touch, AXP2101, SDMMC)
//   BOARD_RLCD42     : Waveshare ESP32-S3-RLCD-4.2         (ST7305 400x300 mono 1bpp, no touch, no PMIC)
//   BOARD_LCD14H     : ESP32-S3 handheld "14-handheld"     (ST7789 320x240 SPI, FT5x06 touch, ES8311, no PMIC)

namespace board {

#if defined(BOARD_LCD35B)

// ---- ESP32-S3-Touch-LCD-3.5B ----
// Panel is natively 320x480 portrait with an AXS15231B controller on QSPI.
// The controller runs at rotation 0 and the UI is laid out for the panel's own
// 320x480 portrait geometry -- no software rotation, no full-screen blit.
//
// Hardware rotation (MADCTL = MX|MV) renders black on this panel, so landscape
// would require rotating every pixel in software, which cost a full-screen
// 153600-pixel transfer per frame. Drawing portrait straight to the panel keeps
// the same fast incremental path the other two boards use.
constexpr int8_t LCD_SDIO0 = 1;
constexpr int8_t LCD_SDIO1 = 2;
constexpr int8_t LCD_SDIO2 = 3;
constexpr int8_t LCD_SDIO3 = 4;
constexpr int8_t LCD_SCLK = 5;
constexpr int8_t LCD_RESET = -1;   // 经 TCA9554 EXIO1 复位
constexpr int8_t LCD_CS = 12;
constexpr int16_t LCD_WIDTH = 320;
constexpr int16_t LCD_HEIGHT = 480;
constexpr int8_t LCD_BL = 6;       // LEDC ch0 / timer0, 5 kHz, 10 bit

constexpr int8_t IIC_SDA = 8;
constexpr int8_t IIC_SCL = 7;
constexpr int8_t TP_INT = -1;
constexpr int8_t TP_RST = -1;      // 经 TCA9554 EXIO1 复位
constexpr uint8_t TP_ADDR = 0x3B;  // AXS15231B touch

constexpr int8_t I2S_MCLK = 44;
constexpr int8_t I2S_BCLK = 13;
constexpr int8_t I2S_LRCK = 15;
constexpr int8_t I2S_DOUT = 16;
constexpr int8_t I2S_DIN = 14;
constexpr int8_t PA_CTRL = -1;     // 本板无独立功放使能脚（ES8311 直出）

// SD 卡走 SDMMC（1-bit）
constexpr int8_t SD_CLK = 11;
constexpr int8_t SD_CMD = 10;
constexpr int8_t SD_D0 = 9;
// 旧 SPI 名字占位（本板不用）
constexpr int8_t SD_SCK = -1;
constexpr int8_t SD_MISO = -1;
constexpr int8_t SD_MOSI = -1;
constexpr int8_t SD_CS = -1;

// 触摸热区（兜底，双指手势为主）：屏幕底部三键条。
// 竖屏 320x480，底部条从 372 开始到 480（见 ui.cpp 的 BAR_Y/BAR_H），
// 取条带中线 426 作为热区判定线，三键各占 320/3 宽（split 在 106/107 处）。
constexpr int16_t TOUCH_HIT_Y = 426;
constexpr int16_t TOUCH_MODE_Y = 426;
constexpr int16_t TOUCH_SPLIT_X = 106;

// 触摸坐标映射。面板驱动的 MADCTL 不旋转（rot0），触摸上报的就是面板原生
// 320x480 RAM 坐标，与 UI 逻辑坐标完全一致 -> 三个开关全部关闭，直通。
// 若实机上四角实测有偏差，只翻转这里的开关即可（见 buttons.cpp mapPoint）。
constexpr int16_t TP_RAW_W = 320;
constexpr int16_t TP_RAW_H = 480;
constexpr bool TP_SWAP_XY = false;
constexpr bool TP_MIRROR_X = false;
constexpr bool TP_MIRROR_Y = false;
constexpr bool BOARD_HAS_SDMMC = true;

#elif defined(BOARD_LCD185C)

// ---- ESP32-S3-Touch-LCD-1.85C ----
constexpr int8_t LCD_SDIO0 = 46;
constexpr int8_t LCD_SDIO1 = 45;
constexpr int8_t LCD_SDIO2 = 42;
constexpr int8_t LCD_SDIO3 = 41;
constexpr int8_t LCD_SCLK = 40;
constexpr int8_t LCD_RESET = -1;   // 经 TCA9554 EXIO2 复位
constexpr int8_t LCD_CS = 21;
constexpr int16_t LCD_WIDTH = 360;
constexpr int16_t LCD_HEIGHT = 360;

constexpr int8_t IIC_SDA = 11;
constexpr int8_t IIC_SCL = 10;
constexpr int8_t TP_INT = 4;
constexpr int8_t TP_RST = -1;      // 经 TCA9554 EXIO1 复位

constexpr int8_t I2S_MCLK = 2;
constexpr int8_t I2S_BCLK = 48;
constexpr int8_t I2S_LRCK = 38;
constexpr int8_t I2S_DOUT = 47;
constexpr int8_t PA_CTRL = 15;     // 功放使能（高有效）

// SD 卡走 SDMMC（1-bit）
constexpr int8_t SD_CLK = 14;
constexpr int8_t SD_CMD = 17;
constexpr int8_t SD_D0 = 16;
// 旧 SPI 名字占位（本板不用）
constexpr int8_t SD_SCK = -1;
constexpr int8_t SD_MISO = -1;
constexpr int8_t SD_MOSI = -1;
constexpr int8_t SD_CS = -1;

// 触摸热区：屏幕下部（底部三键条）
constexpr int16_t TOUCH_HIT_Y = 282;
// 圆屏方向盘式触摸：星图下方=模式，星图上方左右=上一张/下一张
constexpr int16_t TOUCH_MODE_Y = 284;
constexpr int16_t TOUCH_SPLIT_X = 180;
constexpr bool BOARD_HAS_SDMMC = true;

#elif defined(BOARD_LCD14H)

// ---- ESP32-S3 handheld "14-handheld" (SZP方案板) ----
// Panel: ST7789 320x240 over SPI3 (MOSI=40, SCLK=41, DC=39, CS via PCA9557 bit0)。
// Vendor IDF: swap_xy(1)+mirror(x=1,y=0) -> landscape 320x240 view.
// Touch: FT5x06 @0x38 (SDA=1/SCL=2), native portrait RAM coords, same transform.
// Audio: ES8311 @0x18 (I2S1). PA_EN = PCA9557 bit1. No PMIC.
// Backlight: GPIO42, active LOW (vendor drives it through LEDC with
// flags.output_invert = true; duty 1023 -> pin LOW -> lit).
constexpr int8_t LCD_SDIO0 = -1;   // SPI 模式，不用 QSPI
constexpr int8_t LCD_SDIO1 = -1;
constexpr int8_t LCD_SDIO2 = -1;
constexpr int8_t LCD_SDIO3 = -1;
constexpr int8_t LCD_SCLK = 41;
constexpr int8_t LCD_MOSI = 40;
constexpr int8_t LCD_DC = 39;
constexpr int8_t LCD_RESET = -1;
constexpr int8_t LCD_CS = -1;      // CS 由 PCA9557 bit0 驱动
constexpr int16_t LCD_WIDTH = 320;
constexpr int16_t LCD_HEIGHT = 240;
constexpr int8_t LCD_BL = 42;

constexpr int8_t IIC_SDA = 1;
constexpr int8_t IIC_SCL = 2;
constexpr int8_t TP_INT = -1;
constexpr int8_t TP_RST = -1;
constexpr uint8_t TP_ADDR = 0x38;  // FT5x06

constexpr int8_t I2S_MCLK = 38;
constexpr int8_t I2S_BCLK = 14;
constexpr int8_t I2S_LRCK = 13;
constexpr int8_t I2S_DOUT = 45;
constexpr int8_t I2S_DIN = 12;
constexpr int8_t PA_CTRL = -1;     // PA_EN 在 PCA9557 bit1，非 GPIO

// SD 卡走 SDMMC（1-bit）
constexpr int8_t SD_CLK = 47;
constexpr int8_t SD_CMD = 48;
constexpr int8_t SD_D0 = 21;
constexpr int8_t SD_SCK = -1;
constexpr int8_t SD_MISO = -1;
constexpr int8_t SD_MOSI = -1;
constexpr int8_t SD_CS = -1;

// 触摸热区：320x240 横屏，底部三键条约 190..240。
constexpr int16_t TOUCH_HIT_Y = 194;
constexpr int16_t TOUCH_MODE_Y = 194;
constexpr int16_t TOUCH_SPLIT_X = 106;

// FT5x06 原生 240x320 竖向坐标；UI 用 320x240 横屏。
// 逻辑 x = rawY, y = 239 - rawX  ->  即 SWAP_XY + MIRROR_Y。
// 与 vendor (swap_xy=1, mirror_x=1) 等价方向，实测四角后再定 MIRROR_X/Y。
constexpr int16_t TP_RAW_W = 240;
constexpr int16_t TP_RAW_H = 320;
constexpr bool TP_SWAP_XY = true;
constexpr bool TP_MIRROR_X = false;
constexpr bool TP_MIRROR_Y = true;
constexpr bool BOARD_HAS_SDMMC = true;

#elif defined(BOARD_RLCD42)

// ---- Waveshare ESP32-S3-RLCD-4.2 ----
// 4.2" 全反射式 LCD（RLCD），驱动 IC Sitronix ST7305，300x400 原生分辨率，
// 本工程按横向 400x300 使用。屏幕只有黑白两级（1 bpp）且没有背光，靠环境光
// 成像，所以画面必须先抖动成灰阶再压成 1 bit。
//
// 引脚来自厂商 10_FactoryProgram 的 user_config.h（SPI 面板，不是 QSPI）：
//   RLCD_SCK 11 / MOSI 12 / DC 5 / CS 40 / RST 41，TE 6（未用）
//
// 音频来自厂商 codec_board/board_cfg.txt 的 S3_RLCD_4_2 条目：
//   I2C SDA 13 / SCL 14；I2S MCLK 16 / BCLK 9 / LRCK 45 / DOUT 8；
//   ES8311 播放、ES7210 录音，功放使能 46。
constexpr int8_t LCD_SCLK = 11;
constexpr int8_t LCD_MOSI = 12;
constexpr int8_t LCD_DC = 5;
constexpr int8_t LCD_CS = 40;
constexpr int8_t LCD_RESET = 41;
constexpr int16_t LCD_WIDTH = 400;   // 横向：宽 = 面板的 300 高
constexpr int16_t LCD_HEIGHT = 300;
constexpr int8_t LCD_BL = -1;        // 全反射屏，没有背光

// 本板是 SPI 屏，QSPI 脚位留空以统一编译。
constexpr int8_t LCD_SDIO0 = -1;
constexpr int8_t LCD_SDIO1 = -1;
constexpr int8_t LCD_SDIO2 = -1;
constexpr int8_t LCD_SDIO3 = -1;

constexpr int8_t IIC_SDA = 13;
constexpr int8_t IIC_SCL = 14;
constexpr int8_t TP_INT = -1;        // 本版无触摸（触摸版另有 CST836U）
constexpr int8_t TP_RST = -1;

constexpr int8_t I2S_MCLK = 16;
constexpr int8_t I2S_BCLK = 9;
constexpr int8_t I2S_LRCK = 45;
constexpr int8_t I2S_DOUT = 8;
constexpr int8_t I2S_DIN = -1;       // 麦克风是 ES7210，合成器只放不收
constexpr int8_t PA_CTRL = 46;       // 功放使能（高有效）

// 板载 Micro SD 走 SDMMC（1-bit），引脚取自厂商固件
// (ESP32-S3-RLCD-4.2/main/music/music_player.cpp 的 mount_sd_card)：
//   CLK 38 / CMD 21 / D0 39。
// 卡里放 NotoSansSC.ttf 就能开机自动加载中文字体（和 3.5B / 1.85C 一样）。
constexpr int8_t SD_CLK = 38;
constexpr int8_t SD_CMD = 21;
constexpr int8_t SD_D0 = 39;
constexpr int8_t SD_SCK = -1;
constexpr int8_t SD_MISO = -1;
constexpr int8_t SD_MOSI = -1;
constexpr int8_t SD_CS = -1;
constexpr bool BOARD_HAS_SDMMC = true;

// 无触摸：触摸热区没有意义，置 0 让上层判断"本板无触摸"。
constexpr int16_t TOUCH_HIT_Y = 0;
constexpr int16_t TOUCH_MODE_Y = 0;
constexpr int16_t TOUCH_SPLIT_X = 0;

#else

// ---- ESP32-S3-Touch-AMOLED-2.16 (original) ----
constexpr int8_t LCD_SDIO0 = 4;
constexpr int8_t LCD_SDIO1 = 5;
constexpr int8_t LCD_SDIO2 = 6;
constexpr int8_t LCD_SDIO3 = 7;
constexpr int8_t LCD_SCLK = 38;
constexpr int8_t LCD_RESET = 39;
constexpr int8_t LCD_CS = 12;
constexpr int16_t LCD_WIDTH = 480;
constexpr int16_t LCD_HEIGHT = 480;

constexpr int8_t IIC_SDA = 15;
constexpr int8_t IIC_SCL = 14;
constexpr int8_t TP_INT = 11;
constexpr int8_t TP_RST = 40;

constexpr int8_t I2S_MCLK = 42;
constexpr int8_t I2S_BCLK = 9;
constexpr int8_t I2S_LRCK = 45;
constexpr int8_t I2S_DOUT = 8;
constexpr int8_t PA_CTRL = 46;

constexpr int8_t SD_SCK = 2;
constexpr int8_t SD_MISO = 3;
constexpr int8_t SD_MOSI = 1;
constexpr int8_t SD_CS = 41;

constexpr int16_t TOUCH_HIT_Y = 398;
constexpr int16_t TOUCH_MODE_Y = 398;
constexpr int16_t TOUCH_SPLIT_X = 240;

// 本板无 SDMMC，占位以统一编译
constexpr int8_t SD_CLK = -1;
constexpr int8_t SD_CMD = -1;
constexpr int8_t SD_D0 = -1;
constexpr bool BOARD_HAS_SDMMC = false;

#endif

}  // namespace board

// 编译期可判定的板级能力（#if 需要全局作用域常量）
#if defined(BOARD_LCD35B) || defined(BOARD_LCD185C) || defined(BOARD_RLCD42) || defined(BOARD_LCD14H)
#define LYREBIRD_HAS_SDMMC 1
#else
#define LYREBIRD_HAS_SDMMC 0
#endif

#if defined(BOARD_LCD35B)
#define LYREBIRD_PA_CTRL_PIN (-1)
#elif defined(BOARD_LCD185C)
#define LYREBIRD_PA_CTRL_PIN (15)
#elif defined(BOARD_LCD14H)
#define LYREBIRD_PA_CTRL_PIN (-1)   // PA_EN on PCA9557, driven by display.cpp
#else
#define LYREBIRD_PA_CTRL_PIN (46)
#endif