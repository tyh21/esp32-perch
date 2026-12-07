#include "buttons.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_config.h"
#include "gesture.h"

#if defined(BOARD_LCD35B) || defined(BOARD_LCD14H)

// ---- touch via raw I2C reads (3.5B: AXS15231B @0x3B / 14H: FT5x06 @0x38) ----
// Both controllers share the same generic pattern: a small command, then a
// fixed-length frame whose byte 1 carries the contact count and where every
// point is 6 bytes of packed coordinates. The parsing below is shared; only the
// raw read differs per controller.
namespace {

constexpr uint8_t TP_ADDR = board::TP_ADDR;
constexpr int RAW_W = board::TP_RAW_W;   // native short side
constexpr int RAW_H = board::TP_RAW_H;   // native long side
constexpr uint32_t DEBOUNCE_MS = 30;

bool s_ready = false;
gesture::Point s_points[2];
int s_pointCount = 0;
// Raw (pre-map, pre-gesture) contacts from the last successful read, kept so the
// serial `tp` probe can report what the controller actually sent.
int s_rawX[2] = {0, 0};
int s_rawY[2] = {0, 0};
int s_rawCount = 0;
int s_lastRawX[2] = {0, 0};
int s_lastRawY[2] = {0, 0};
int s_lastRawCount = 0;

#if defined(BOARD_LCD14H)
// ---- bottom-bar keys (14H only) ----
// A contact counted here only while it stays inside the card bar; the gesture
// engine gets every contact regardless, so the bar and the swipes do not fight.
struct BarKey {
    bool raw = false;
    bool down = false;
    bool released = false;
    uint32_t rawSince = 0;
    uint32_t downSince = 0;

    void update(uint32_t now, bool pressed) {
        released = false;
        if (pressed != raw) {
            raw = pressed;
            rawSince = now;
        }
        if (down != raw && now - rawSince >= DEBOUNCE_MS) {
            down = raw;
            if (down) downSince = now;
            else released = true;
        }
    }

    bool pressedFor(uint32_t now, uint32_t duration) const {
        return down && now - downSince >= duration;
    }

    bool takeRelease() {
        const bool value = released;
        released = false;
        return value;
    }
};

BarKey s_barA, s_barC;
#endif

#if defined(BOARD_LCD35B)
// AXS15231B: write an 11-byte command, read 14 bytes:
//   data[1] = contact count (0..2), data[0]==0xFF or data[1]>2 -> invalid.
//   point i (0..1): x = ((d[2+6i] & 0x0F) << 8) | d[3+6i]
//                   y = ((d[4+6i] & 0x0F) << 8) | d[5+6i]
bool readTouchRaw(uint8_t* data) {
    static const uint8_t kCmd[11] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00,
                                     0x00, 0x0E, 0x00, 0x00, 0x00};
    Wire.beginTransmission(TP_ADDR);
    for (uint8_t i = 0; i < sizeof(kCmd); i++) Wire.write(kCmd[i]);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)TP_ADDR, (uint8_t)14) != 14) return false;
    for (int i = 0; i < 14; i++) data[i] = Wire.read();
    return true;
}
int touchCount(const uint8_t* data) { return data[1] & 0x0F; }
bool touchValid(const uint8_t* data) { return data[0] != 0xFF; }
#else
// FT5x06: register 0x02 = contact count; from 0x03 on, 6 bytes per point:
//   x = ((d[0] & 0x0F) << 8) | d[1]; y = ((d[2] & 0x0F) << 8) | d[3].
// 13 bytes from reg 0x02 = count + two 6-byte point records. Stored
// AXS-compatible: data[1] = count, data[2..13] = point registers, so the
// shared parser below needs no board branch.
bool readTouchRaw(uint8_t* data) {
    Wire.beginTransmission(TP_ADDR);
    Wire.write((uint8_t)0x02);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)TP_ADDR, (uint8_t)13) != 13) return false;
    data[1] = (uint8_t)Wire.read();          // reg 0x02: contact count
    for (int i = 2; i < 14; i++) data[i] = (uint8_t)Wire.read();
    data[0] = 0x00;                          // "valid" sentinel for touchValid
    return true;
}
int touchCount(const uint8_t* data) { return data[1] & 0x0F; }
bool touchValid(const uint8_t* data) { (void)data; return true; }
#endif

// Map a native contact to logical screen space via the board flags.
void mapPoint(int rawX, int rawY, gesture::Point& out) {
    int lx = board::TP_SWAP_XY ? rawY : rawX;
    int ly = board::TP_SWAP_XY ? rawX : rawY;
    const int lxMax = board::TP_SWAP_XY ? RAW_H : RAW_W;
    const int lyMax = board::TP_SWAP_XY ? RAW_W : RAW_H;
    if (board::TP_MIRROR_X) lx = lxMax - 1 - lx;
    if (board::TP_MIRROR_Y) ly = lyMax - 1 - ly;
    out.x = (float)lx;
    out.y = (float)ly;
}

}  // namespace

void buttonsBegin() {
    Wire.beginTransmission(TP_ADDR);
    s_ready = (Wire.endTransmission() == 0);
#if defined(BOARD_LCD35B)
    Serial.println(s_ready ? "touch: AXS15231B ready (3.5B)"
                           : "touch: AXS15231B not found");
#else
    Serial.println(s_ready ? "touch: FT5x06 ready (14H)"
                           : "touch: FT5x06 not found");
#endif
    gesture::gestureBegin();
}

bool buttonsAreTouch() { return true; }

void buttonsUpdate() {
    if (!s_ready) return;

    uint8_t data[14] = {0};
    s_pointCount = 0;
    s_rawCount = 0;
    const uint8_t reported = readTouchRaw(data) ? touchCount(data) : 0;
    if (reported >= 1 && reported <= 2 && touchValid(data)) {
        for (uint8_t i = 0; i < reported && i < 2; i++) {
            // Shared frame layout: data[2+6i..5+6i] = point i XH/XL/YH/YL.
            const int rawX = ((data[2 + 6 * i] & 0x0F) << 8) | data[3 + 6 * i];
            const int rawY = ((data[4 + 6 * i] & 0x0F) << 8) | data[5 + 6 * i];
            if (rawX > RAW_W || rawY > RAW_H) continue;
            if (s_rawCount < 2) {
                s_rawX[s_rawCount] = rawX;
                s_rawY[s_rawCount] = rawY;
                s_rawCount++;
            }
            gesture::Point& p = s_points[s_pointCount++];
            mapPoint(rawX, rawY, p);
            p.id = (int)i;
        }
    }

    // Latch the last non-empty sample so a probe/host can still read it after
    // the finger has lifted (contact reads only last a few frames).
    if (s_rawCount > 0) {
        s_lastRawCount = s_rawCount;
        for (int i = 0; i < s_rawCount; i++) {
            s_lastRawX[i] = s_rawX[i];
            s_lastRawY[i] = s_rawY[i];
        }
    }

    const uint32_t now = millis();
    gesture::gestureFeed(now, s_points, s_pointCount);
    gesture::gestureTick(now);

#if defined(BOARD_LCD14H)
    // Bottom card bar -> two keys. Only a single contact inside the bar counts,
    // so a two-finger swipe above it is never mistaken for a key press. The bar
    // spans the full width; the split line matches the drawn card divider.
    bool barA = false, barC = false;
    if (s_pointCount == 1 && s_points[0].y >= TOUCH_HIT_Y) {
        if (s_points[0].x < board::TOUCH_SPLIT_X) barA = true;
        else if (s_points[0].x >= 2 * board::TOUCH_SPLIT_X) barC = true;
    }
    s_barA.update(now, barA);
    s_barC.update(now, barC);
#endif
}

// --- calibration probe ------------------------------------------------------
// Raw contacts from the most recent *pressed* sample, and their mapped logical
// coordinates (what the gesture engine and hit tests actually see).
void buttonsProbeLast(int* rawCount, int* rawX, int* rawY,
                     int* mapCount, float* mapX, float* mapY) {
    if (rawCount) *rawCount = s_rawCount;
    if (rawX && rawY) {
        for (int i = 0; i < 2; i++) {
            rawX[i] = s_rawX[i];
            rawY[i] = s_rawY[i];
        }
    }
    if (mapCount) *mapCount = s_pointCount;
    if (mapX && mapY) {
        for (int i = 0; i < 2; i++) {
            mapX[i] = s_points[i].x;
            mapY[i] = s_points[i].y;
        }
    }
}

void buttonsProbeLatch(int* count, int* rawX, int* rawY) {
    if (count) *count = s_lastRawCount;
    if (rawX && rawY) {
        for (int i = 0; i < 2; i++) {
            rawX[i] = s_lastRawX[i];
            rawY[i] = s_lastRawY[i];
        }
    }
}

// These boards use gestures; the legacy three-zone API always reports "not pressed".
#if defined(BOARD_LCD14H)
// The bottom three-zone card bar is also a key surface. The gesture engine owns
// the screen above it, but on a 240 px tall panel a two-finger horizontal swipe
// is a thin target, so the bar carries the legacy press-and-hold volume control
// as a fallback: short press = previous / next bird, long press = quieter /
// louder. Split at TOUCH_SPLIT_X, the same line the card bar is drawn on.
bool btnPressedFor(uint8_t index, uint32_t ms) {
    const uint32_t now = millis();
    if (index == BTN_A) return s_barA.pressedFor(now, ms);
    if (index == BTN_C) return s_barC.pressedFor(now, ms);
    return false;
}

bool btnWasReleased(uint8_t index) {
    if (index == BTN_A) return s_barA.takeRelease();
    if (index == BTN_C) return s_barC.takeRelease();
    return false;
}
#else
bool btnPressedFor(uint8_t index, uint32_t ms) { (void)index; (void)ms; return false; }
bool btnWasReleased(uint8_t index) { (void)index; return false; }
#endif

gesture::Point* buttonsRawPoints(int* count) {
    if (count) *count = s_pointCount;
    return s_points;
}

#elif defined(BOARD_RLCD42)

// ---- ESP32-S3-RLCD-4.2: 两个物理按键，没有触摸 ----
// KEY  (GPIO18, 低有效): 短按 = 上一只，长按 = 减音量  -> BTN_A
// BOOT (GPIO0,  低有效): 短按 = 下一只，长按 = 增音量  -> BTN_C
//
// 触摸版有三个逻辑区，这块板只有两个物理键，BTN_B（模式/暂停）暂时没有触发源，
// 界面上的卡片条也按实际能按的键来写。
namespace {

constexpr uint32_t DEBOUNCE_MS = 30;

struct Key {
    bool raw = false;
    bool down = false;
    bool released = false;
    uint32_t rawSince = 0;
    uint32_t downSince = 0;

    void update(uint32_t now, bool pressed) {
        released = false;
        if (pressed != raw) {
            raw = pressed;
            rawSince = now;
        }
        if (down != raw && now - rawSince >= DEBOUNCE_MS) {
            down = raw;
            if (down) downSince = now;
            else released = true;
        }
    }

    bool pressedFor(uint32_t now, uint32_t duration) const {
        return down && now - downSince >= duration;
    }

    bool takeRelease() {
        const bool value = released;
        released = false;
        return value;
    }
};

constexpr int KEY_BTN_PIN = 18;   // 板载 KEY
constexpr int BOOT_BTN_PIN = 0;   // 板载 BOOT（复用成第二个功能键）
// 注意：别用 BOOT_PIN / KEY_PIN 这两个名字，Arduino 核心里已经有同名宏。

Key s_key;    // BTN_A
Key s_boot;   // BTN_C

}  // namespace

void buttonsBegin() {
    pinMode(KEY_BTN_PIN, INPUT_PULLUP);
    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    Serial.println("keys: KEY(GPIO18) + BOOT(GPIO0) ready (RLCD-4.2, 无触摸)");
}

bool buttonsAreTouch() { return false; }

void buttonsUpdate() {
    const uint32_t now = millis();
    s_key.update(now, digitalRead(KEY_BTN_PIN) == LOW);
    s_boot.update(now, digitalRead(BOOT_BTN_PIN) == LOW);
}

bool btnPressedFor(uint8_t index, uint32_t ms) {
    if (index == BTN_A) return s_key.pressedFor(millis(), ms);
    if (index == BTN_C) return s_boot.pressedFor(millis(), ms);
    return false;
}

bool btnWasReleased(uint8_t index) {
    if (index == BTN_A) return s_key.takeRelease();
    if (index == BTN_C) return s_boot.takeRelease();
    return false;
}

#else  // ---- AMOLED-2.16 / LCD-1.85C ----

#if !defined(BOARD_LCD185C)
#include <TouchDrvCSTXXX.hpp>
#endif

namespace {
constexpr uint32_t DEBOUNCE_MS = 30;

struct LogicalButton {
    bool raw = false;
    bool down = false;
    bool released = false;
    uint32_t rawSince = 0;
    uint32_t downSince = 0;

    void update(uint32_t now, bool pressed) {
        released = false;
        if (pressed != raw) {
            raw = pressed;
            rawSince = now;
        }
        if (down != raw && now - rawSince >= DEBOUNCE_MS) {
            down = raw;
            if (down) downSince = now;
            else released = true;
        }
    }

    bool pressedFor(uint32_t now, uint32_t duration) const {
        return down && now - downSince >= duration;
    }

    bool takeRelease() {
        const bool value = released;
        released = false;
        return value;
    }
};

LogicalButton s_zone[3];
bool s_ready = false;

#if !defined(BOARD_LCD185C)
TouchDrvCST92xx s_touch;
#else
constexpr int TP_ADDR = 0x15;

// CST816: read gesture/point registers directly.
bool readPoint(int16_t& x, int16_t& y) {
    Wire.beginTransmission(TP_ADDR);
    Wire.write((uint8_t)0x02);            // number-of-touch-points register
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)TP_ADDR, (uint8_t)5) != 5) return false;
    uint8_t b[5];
    for (int i = 0; i < 5; i++) b[i] = Wire.read();
    if ((b[0] & 0x0F) == 0) return false;
    x = ((b[1] & 0x0F) << 8) | b[2];
    y = ((b[3] & 0x0F) << 8) | b[4];
    return true;
}
#endif
}  // namespace

void buttonsBegin() {
#if defined(BOARD_LCD185C)
    Wire.beginTransmission(TP_ADDR);
    s_ready = (Wire.endTransmission() == 0);
    if (!s_ready) {
        Serial.println("touch: CST816 not found");
    } else {
        Serial.println("touch: CST816 ready (1.85C)");
    }
#else
    s_touch.setPins(board::TP_RST, board::TP_INT);
    s_ready = s_touch.begin(Wire, CST92XX_SLAVE_ADDRESS, board::IIC_SDA, board::IIC_SCL);
    if (!s_ready) {
        Serial.println("touch: CST9220 not found");
        return;
    }
    s_touch.setMaxCoordinates(board::LCD_WIDTH, board::LCD_HEIGHT);
    s_touch.setSwapXY(true);
    s_touch.setMirrorXY(true, false);
    Serial.printf("touch: %s\n", s_touch.getModelName());
#endif
}

bool buttonsAreTouch() { return true; }

void buttonsUpdate() {
    if (!s_ready) return;

    bool down[3] = {false, false, false};
    int16_t x[2] = {0, 0}, y[2] = {0, 0};
    uint8_t count = 0;

#if defined(BOARD_LCD185C)
    int16_t px, py;
    if (readPoint(px, py)) { x[0] = px; y[0] = py; count = 1; }
#else
    count = s_touch.getPoint(x, y, s_touch.getSupportTouchPoint());
#endif

    for (uint8_t i = 0; i < count; i++) {
#if defined(BOARD_LCD185C)
        // Below the star chart -> 模式; above it split left/right -> 上一张/下一张.
        int zone;
        if (y[i] >= board::TOUCH_MODE_Y) zone = 1;         // mode area (below star)
        else if (x[i] < board::TOUCH_SPLIT_X) zone = 0;    // 上一张 (BTN_A)
        else zone = 2;                                     // 下一张 (BTN_C)
        down[zone] = true;
#else
        if (y[i] < TOUCH_HIT_Y) continue;
        int zone = (int)((int32_t)x[i] * 3 / board::LCD_WIDTH);
        if (zone < 0) zone = 0;
        else if (zone > 2) zone = 2;
        down[zone] = true;
#endif
    }

    const uint32_t now = millis();
    for (uint8_t i = 0; i < 3; i++) {
        s_zone[i].update(now, down[i]);
#if LYREBIRD_DEBUG_TOUCH
        static bool previous[3] = {false, false, false};
        if (previous[i] != s_zone[i].down) {
            Serial.printf("touch %c %s\n", 'A' + i, s_zone[i].down ? "down" : "up");
            previous[i] = s_zone[i].down;
        }
#endif
    }
}

bool btnPressedFor(uint8_t index, uint32_t ms) {
    return index <= BTN_C && s_zone[index].pressedFor(millis(), ms);
}

bool btnWasReleased(uint8_t index) {
    return index <= BTN_C && s_zone[index].takeRelease();
}

gesture::Point* buttonsRawPoints(int* count) {
    if (count) *count = 0;
    return nullptr;
}

#endif