// See settings_page.h.
#include "settings_page.h"

#include <Arduino.h>

#include "schedule.h"

#if defined(BOARD_LCD35B)

#include "board_config.h"
#include "display.h"
#include "ui.h"

namespace {

constexpr int W = board::LCD_WIDTH;  // 320

// ---- layout ---------------------------------------------------------------
//
//   header   0..50   : title + 返回
//   rows    56..440  : five 72 px cards, 78 px apart
//   footer  450..467 : hint
//
// Every row is the same shape: a small grey label on top, the value at size 3
// underneath, and two 62x48 buttons on the right. The toggle row uses the whole
// card as its hit area and replaces the buttons with a pill.
constexpr int ROW_Y = 56;
constexpr int ROW_PITCH = 78;
constexpr int ROW_H = 72;
constexpr int ROWS = 5;
constexpr int BTN_MINUS_X = 182;
constexpr int BTN_PLUS_X = 250;
constexpr int BTN_W = 62;
constexpr int BTN_H = 48;
constexpr int BTN_DY = 12;

constexpr int BACK_X = 236, BACK_Y = 10, BACK_W = 72, BACK_H = 40;

constexpr uint16_t C_BG = 0x0000;
constexpr uint16_t C_CARD = 0x18E3;
constexpr uint16_t C_LINE = 0x39C7;
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_DIM = 0x9CF3;
constexpr uint16_t C_ACCENT = 0xFD20;
constexpr uint16_t C_ON = 0x2E68;   // muted green for the "enabled" pill
constexpr uint16_t C_OFF = 0x3186;  // grey pill

constexpr int TIME_STEP = 5;      // minutes per tap
constexpr int DUR_STEP = 15;      // minutes per tap
constexpr int DUR_MAX = 180;
constexpr uint32_t HOLD_MS = 450;  // hold this long before the button repeats
constexpr uint32_t REPEAT_MS = 150;

// Hit codes. Rows 1..4 carry their row number in the low digit so one int is
// enough: 11..14 = minus, 21..24 = plus.
enum : int { HIT_NONE = -1, HIT_BACK = 0, HIT_TOGGLE = 1 };
constexpr int HIT_MINUS = 10;
constexpr int HIT_PLUS = 20;

bool s_active = false;
bool s_swallow = true;  // ignore the contact that opened the page
bool s_down = false;
int s_hit = HIT_NONE;
uint32_t s_downMs = 0;
uint32_t s_repeatMs = 0;

int lineHeight(uint8_t size) { return size == 1 ? 17 : (size == 2 ? 30 : 49); }

void drawCentered(int x, int y, int w, int h, uint8_t size, uint16_t fg, uint16_t bg,
                  const char* text) {
    const int tw = uiTextWidth(text, size);
    const int th = lineHeight(size);
    int tx = x + (w - tw) / 2;
    if (tx < x) tx = x;
    int ty = y + (h - th) / 2;
    if (ty < y) ty = y;
    uiDrawText((int16_t)tx, (int16_t)ty, size, fg, bg, text);
}

void drawCard(int x, int y, int w, int h, uint16_t fill) {
    displayGfx().fillRect(x, y, w, h, fill);
    displayGfx().drawRect(x, y, w, h, C_LINE);
}

void drawKey(int x, int y, const char* glyph) {
    drawCard(x, y, BTN_W, BTN_H, C_CARD);
    drawCentered(x, y, BTN_W, BTN_H, 3, C_TEXT, C_CARD, glyph);
}

void formatWindow(char* buf, size_t n, const ScheduleWindow& w) {
    if (w.durMin == 0) {
        snprintf(buf, n, "关闭");
    } else {
        snprintf(buf, n, "%02u:%02u", w.startMin / 60, w.startMin % 60);
    }
}

void drawRow(int row, const char* label, const char* value, uint16_t valueColor) {
    const int y = ROW_Y + row * ROW_PITCH;
    drawCard(6, y, W - 12, ROW_H, C_CARD);
    uiDrawText(16, (int16_t)(y + 4), 1, C_DIM, C_CARD, label);
    uiDrawText(16, (int16_t)(y + 22), 3, valueColor, C_CARD, value);
}

void drawPage() {
    const ScheduleConfig cfg = scheduleGet();
    char buf[24];

    displayGfx().fillScreen(C_BG);

    uiDrawText(12, 12, 2, C_TEXT, C_BG, "定时播放");
    drawCard(BACK_X, BACK_Y, BACK_W, BACK_H, C_CARD);
    drawCentered(BACK_X, BACK_Y, BACK_W, BACK_H, 2, C_TEXT, C_CARD, "返回");

    // Row 0: the master switch. The pill is also the hit area, but the whole
    // card responds because "tap the row" is what a finger aims for.
    {
        const int y = ROW_Y;
        drawCard(6, y, W - 12, ROW_H, C_CARD);
        uiDrawText(16, (int16_t)(y + 4), 1, C_DIM, C_CARD, "每天定时播放");
        uiDrawText(16, (int16_t)(y + 22), 3, cfg.enabled ? C_ACCENT : C_DIM, C_CARD,
                   cfg.enabled ? "已开启" : "已关闭");
        const int px = BTN_MINUS_X, pw = BTN_PLUS_X + BTN_W - BTN_MINUS_X;
        drawCard(px, y + BTN_DY, pw, BTN_H, cfg.enabled ? C_ON : C_OFF);
        drawCentered(px, y + BTN_DY, pw, BTN_H, 2, C_TEXT, cfg.enabled ? C_ON : C_OFF,
                     cfg.enabled ? "开" : "关");
    }

    for (int i = 0; i < SCHED_WINDOWS; i++) {
        const int rowTime = 1 + i * 2;
        const ScheduleWindow& w = cfg.win[i];

        formatWindow(buf, sizeof(buf), w);
        // 24 bytes, not 16: "时段一 开始" is five 3-byte code points plus the
        // terminator, and a 16-byte buffer truncated the last one into a box.
        char label[24];
        snprintf(label, sizeof(label), "时段%s 开始", i == 0 ? "一" : "二");
        drawRow(rowTime, label, buf, w.durMin ? C_TEXT : C_DIM);
        drawKey(BTN_MINUS_X, ROW_Y + rowTime * ROW_PITCH + BTN_DY, "-");
        drawKey(BTN_PLUS_X, ROW_Y + rowTime * ROW_PITCH + BTN_DY, "+");

        if (w.durMin) snprintf(buf, sizeof(buf), "%u 分钟", (unsigned)w.durMin);
        else snprintf(buf, sizeof(buf), "关闭");
        snprintf(label, sizeof(label), "时段%s 时长", i == 0 ? "一" : "二");
        drawRow(rowTime + 1, label, buf, w.durMin ? C_TEXT : C_DIM);
        drawKey(BTN_MINUS_X, ROW_Y + (rowTime + 1) * ROW_PITCH + BTN_DY, "-");
        drawKey(BTN_PLUS_X, ROW_Y + (rowTime + 1) * ROW_PITCH + BTN_DY, "+");
    }

    uiDrawText(12, 450, 1, C_DIM, C_BG, "改动立即保存 · 长按 -/+ 连续调整");
}

int hitTest(int x, int y) {
    if (x >= BACK_X && x < BACK_X + BACK_W && y >= BACK_Y && y < BACK_Y + BACK_H) return HIT_BACK;
    if (y < ROW_Y) return HIT_NONE;
    const int row = (y - ROW_Y) / ROW_PITCH;
    if (row < 0 || row >= ROWS) return HIT_NONE;
    if (row == 0) return HIT_TOGGLE;
    const int rowTop = ROW_Y + row * ROW_PITCH;
    if (y < rowTop + 6 || y > rowTop + ROW_H - 6) return HIT_NONE;
    if (x >= BTN_MINUS_X && x < BTN_MINUS_X + BTN_W) return HIT_MINUS + row;
    if (x >= BTN_PLUS_X && x < BTN_PLUS_X + BTN_W) return HIT_PLUS + row;
    return HIT_NONE;
}

void shiftStart(uint8_t index, int deltaMin) {
    ScheduleConfig cfg = scheduleGet();
    const int start = ((int)cfg.win[index].startMin + deltaMin + 1440) % 1440;
    scheduleSetWindow(index, (uint16_t)start, cfg.win[index].durMin);
}

void shiftDuration(uint8_t index, int deltaMin) {
    ScheduleConfig cfg = scheduleGet();
    int dur = (int)cfg.win[index].durMin + deltaMin;
    if (dur < 0) dur = 0;  // 0 = this window off, and the bottom of the range
    if (dur > DUR_MAX) dur = DUR_MAX;
    scheduleSetWindow(index, cfg.win[index].startMin, (uint16_t)dur);
}

void applyHit(int hit, bool repeat) {
    if (hit == HIT_BACK) {
        settingsClose();
        return;
    }
    if (hit == HIT_TOGGLE) {
        if (repeat) return;  // holding "on" must not flip it every 150 ms
        const bool on = scheduleGet().enabled;
        scheduleSetEnabled(!on);
        Serial.printf("settings: 定时%s\n", on ? "关闭" : "开启");
    } else if (hit >= HIT_MINUS && hit < HIT_PLUS) {
        const int row = hit % 10;               // 1..4
        const uint8_t index = (uint8_t)((row - 1) / 2);
        if (row & 1) shiftStart(index, -TIME_STEP);
        else shiftDuration(index, -DUR_STEP);
    } else if (hit >= HIT_PLUS) {
        const int row = hit % 10;
        const uint8_t index = (uint8_t)((row - 1) / 2);
        if (row & 1) shiftStart(index, TIME_STEP);
        else shiftDuration(index, DUR_STEP);
    } else {
        return;
    }

    const ScheduleConfig cfg = scheduleGet();
    Serial.printf("settings: 定时=%d 时段一 %02u:%02u+%u 时段二 %02u:%02u+%u\n",
                  cfg.enabled ? 1 : 0, cfg.win[0].startMin / 60, cfg.win[0].startMin % 60,
                  (unsigned)cfg.win[0].durMin, cfg.win[1].startMin / 60,
                  cfg.win[1].startMin % 60, (unsigned)cfg.win[1].durMin);
    drawPage();
    displayFlush();
}

}  // namespace

bool settingsActive() { return s_active; }

void settingsOpen() {
    if (s_active) return;
    s_active = true;
    s_swallow = true;  // the long press that opened this page is still down
    s_down = false;
    s_hit = HIT_NONE;
    Serial.println("settings: 打开定时设置页");
    drawPage();
    displayFlush();
}

void settingsClose() {
    if (!s_active) return;
    s_active = false;
    s_down = false;
    s_hit = HIT_NONE;
    Serial.println("settings: 关闭定时设置页");
}

bool settingsTick(const gesture::Point* points, int count) {
    if (!s_active) return false;
    const uint32_t now = millis();

    if (s_swallow) {
        // Wait for the finger that long-pressed to lift before accepting input,
        // otherwise the page would open onto a button and "tap" it straight away.
        if (count == 0) s_swallow = false;
        return true;
    }

    if (count > 0) {
        const int hit = hitTest((int)points[0].x, (int)points[0].y);
        if (!s_down) {
            s_down = true;
            s_downMs = now;
            s_repeatMs = now;
            s_hit = hit;
            if (hit != HIT_NONE) applyHit(hit, false);
        } else if (hit != s_hit) {
            s_hit = HIT_NONE;  // finger slid off the button: stop repeating
        } else if (s_hit >= HIT_MINUS && now - s_downMs >= HOLD_MS
                   && now - s_repeatMs >= REPEAT_MS) {
            s_repeatMs = now;
            applyHit(s_hit, true);
        }
    } else {
        s_down = false;
        s_hit = HIT_NONE;
    }
    return s_active;
}

#else  // ---- boards without this touch panel ----

bool settingsActive() { return false; }
void settingsOpen() {}
void settingsClose() {}

#endif
