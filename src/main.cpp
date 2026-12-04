// Lyrebird on Waveshare ESP32-S3-Touch-AMOLED-2.16.
// A/C: bird / volume. B: mode / pause. All three are touch zones.
#include <Arduino.h>
#include <Preferences.h>

#include "audio.h"
#include "bird_data.h"
#include "board_config.h"
#include "board_power.h"
#include "buttons.h"
#include "chorus.h"
#include "display.h"
#include "chinese_text.h"
#if defined(BOARD_LCD35B)
#include "gesture.h"
#endif
#if LYREBIRD_FONT_UPLOAD
#include "font_receiver.h"
#endif
#include "syrinx.h"
#include "ui.h"
#include "net_time.h"
#include "rtc_clock.h"
#include "schedule.h"
#include "settings_page.h"

#include <sys/time.h>
#include <time.h>

#if LYREBIRD_GALAXY_DIAG
// Rendered-on-the-fly glyph counter owned by chinese_text.cpp (uncached size-1
// glyph renders are the suspected cost).
extern uint32_t g_fontGlyphRenders;
#endif

#define AMOLED_BRIGHTNESS 200
#define VOL_HOLD_MS 300
#define VOL_STEP_MS 120
#define VOL_STEP 0.02f
#define PAUSE_HOLD_MS 1000
#define FRAME_MS 40
#define PAUSE_OFF_MS 60000
// One minute per bird, then the device moves to the next slot on its own. The
// minute is a *lower bound*: when it runs out the device stops scheduling new
// songs and switches only once the round in flight has finished singing. Any
// manual slot change restarts the minute; pausing freezes it.
#define SLOT_DWELL_MS 60000
// Safety net for the wait-for-the-round-to-end step: a song is a few seconds,
// so this only fires if a player were left stuck.
#define WRAP_UP_TIMEOUT_MS 10000

// Timed playback. The window is checked a few times a minute, which is plenty
// for a minute-resolution schedule and keeps the RTC reads off the audio path.
#define SCHED_CHECK_MS 5000
// Anything older than this means the clock has never been set (no RTC cell and
// no network yet), which disables the schedule rather than firing at boot.
#define VALID_EPOCH 1700000000L  // 2023-11-14

// Temporary investigation switch, shared with galaxy.cpp. Off by default;
// enable with -DLYREBIRD_GALAXY_DIAG=1.
#ifndef LYREBIRD_GALAXY_DIAG
#define LYREBIRD_GALAXY_DIAG 0
#endif

// 3.5B two-finger gestures. Horizontal travel of one full screen width maps to
// the whole 0..1 volume range (same scale Huetune uses for its 0..100 slider).
#define GESTURE_VOL_SPAN 1.0f

static bool volHoldA = false;
static bool volHoldC = false;
static bool bHoldHandled = false;
static uint32_t lastVolStepMs = 0;
static uint32_t lastToggleMs = 0;
static uint32_t pausedSinceMs = 0;
static bool dark = false;
static uint32_t slotSinceMs = 0;   // when the current slot started its minute
static int lastSlotSeen = -1;      // detects slot changes made anywhere
static bool dwellWrapUp = false;   // minute is up: waiting for the round to end
static uint32_t wrapUpSinceMs = 0;

// Timed playback state.
static bool s_standby = false;      // dark because the schedule parked the device
static bool s_schedPlaying = false; // the window (or a manual override) says play
static bool s_manualPlay = false;   // user woke a standby device outside the window
static int s_lastSyncDay = -1;      // day-of-year of the last daily NTP resync

// Play counter, persisted. The slot the device is on lives in NVS, so a cold
// boot after the pause-timeout shutdown resumes the tour where it stopped
// instead of restarting at the all-birds chorus. One write per slot change - a
// minute apart at worst - and only when the value actually changed, so NVS wear
// stays trivial. The write lands on a switch, i.e. while the chorus is silent,
// so the flash stall during the write cannot click in the middle of a note.
#define PREFS_NS "lyrebird"
#define PREFS_KEY_SLOT "slot"
#define SLOT_NONE 0xFFFF  // the key's own default: "nothing saved yet"

static Preferences s_prefs;
static bool s_prefsReady = false;
static int s_savedSlot = -1;

static int loadSavedSlot() {
    s_prefsReady = s_prefs.begin(PREFS_NS, false);
    if (!s_prefsReady) {
        Serial.println("prefs: NVS unavailable, starting at slot 1");
        return -1;
    }
    const unsigned stored = s_prefs.getUShort(PREFS_KEY_SLOT, SLOT_NONE);
    if (stored == SLOT_NONE) return -1;
    const int n = chorusSlotCount();
    return (int)(stored % (unsigned)n);  // a shorter corpus after an update still lands in range
}

static void saveSlot(int slot) {
    if (slot == s_savedSlot) return;
    s_savedSlot = slot;
    if (!s_prefsReady) return;
    s_prefs.putUShort(PREFS_KEY_SLOT, (uint16_t)slot);
}

// One place for the schedule readout, so the boot log, `time` and `sched` all
// agree - including on which window is switched off.
static void printSchedule() {
    const ScheduleConfig cfg = scheduleGet();
    Serial.printf("定时: %s\n", cfg.enabled ? "开" : "关");
    for (int i = 0; i < SCHED_WINDOWS; i++) {
        const ScheduleWindow& w = cfg.win[i];
        if (w.durMin == 0) {
            Serial.printf("  时段%d: 关闭\n", i + 1);
            continue;
        }
        Serial.printf("  时段%d: %02u:%02u - %02u:%02u（%u 分钟）\n", i + 1, w.startMin / 60,
                      w.startMin % 60, (w.startMin + w.durMin) / 60 % 24,
                      (w.startMin + w.durMin) % 60, (unsigned)w.durMin);
    }
}

#if defined(BOARD_LCD35B)
// Set by the gesture handler (called from buttonsUpdate) and consumed by loop().
static bool s_chromeDirty = false;
static bool s_fullDirty = false;
static float s_baseVolume = 0.0f;

static void onGesture(gesture::Action action, float x, float) {
    // The settings page owns the panel while it is open; a two-finger swipe or a
    // two-finger double tap underneath it would fight the on-screen buttons.
    if (settingsActive()) return;
    switch (action) {
        case gesture::Action::Begin:
        case gesture::Action::TwoBegin:
            // Anchor every new gesture to the volume it started at, so a swipe is
            // absolute from its origin instead of accumulating drift.
            s_baseVolume = audioGetVolume();
            break;
        case gesture::Action::Volume: {
            const float delta = x / (float)board::LCD_WIDTH * GESTURE_VOL_SPAN;
            audioSetVolume(s_baseVolume + delta);
            s_chromeDirty = true;
            break;
        }
        case gesture::Action::VolumeEnd:
            s_baseVolume = audioGetVolume();
            s_chromeDirty = true;
            break;
        case gesture::Action::Track:
            // Vertical two-finger swipe: next / previous bird slot.
            chorusSetSlot(chorusSlot() + (x > 0 ? 1 : -1));
            s_fullDirty = true;
            break;
        case gesture::Action::Mute: {
            // Two-finger double tap: pause / resume.
            const bool on = !chorusEnabled();
            chorusSetEnabled(on);
            audioSetRunning(on);
            s_chromeDirty = true;
            break;
        }
        case gesture::Action::Long:
            // Single-finger long press: the schedule editor. It is the one
            // screen the device needs that gestures cannot reach by accident.
            settingsOpen();
            break;
        default:
            break;
    }
}
#endif

void setup() {
    Serial.begin(115200);
#if defined(BOARD_LCD35B)
    Serial.println("Lyrebird starting on Waveshare ESP32-S3-Touch-LCD-3.5B");
#elif defined(BOARD_LCD185C)
    Serial.println("Lyrebird starting on Waveshare ESP32-S3-Touch-LCD-1.85C");
#elif defined(BOARD_RLCD42)
    Serial.println("Lyrebird starting on Waveshare ESP32-S3-RLCD-4.2");
#else
    Serial.println("Lyrebird starting on Waveshare ESP32-S3-Touch-AMOLED-2.16");
#endif

    // Order matters on the 3.5B: the factory app_main() brings the PMU rails up
    // BEFORE the IO expander pulses the panel reset. ALDO1 (3.3 V) feeds the
    // LCD/touch domain, so pulsing reset with the rail still off leaves the
    // panel un-latched - backlight lights (LEDC on GPIO6) but no image appears.
#if defined(BOARD_LCD35B)
    if (!boardPowerBegin()) Serial.println("power: AXP2101 not found; shutdown disabled");
    if (!boardDisplayBegin()) Serial.println("display: AXS15231B init failed");
#elif defined(BOARD_RLCD42)
    // RLCD-4.2 没有 PMIC，电池是分立电路管的，所以上电顺序只有屏 + 音频。
    // Wire(13/14) 由 boardDisplayBegin() 打开，正是 ES8311 编解码器所在的那条 I2C。
    if (!boardDisplayBegin()) Serial.println("display: ST7305 init failed");
#else
    if (!boardDisplayBegin()) Serial.println("display: CO5300 init failed");
    if (!boardPowerBegin()) Serial.println("power: AXP2101 not found; shutdown disabled");
#endif

#if defined(BOARD_LCD35B)
    gesture::gestureSetHandler(onGesture);
#endif
    buttonsBegin();
    chineseTextBegin();
#if LYREBIRD_FONT_UPLOAD
    fontReceiverRun();
#endif
    uiInit();
    audioInit();
    chorusInit();

    // Resume the tour: the last slot played is in NVS. Boot-time slot 0 is the
    // all-birds chorus, so a fresh device (or a wiped NVS) still starts there.
    const int savedSlot = loadSavedSlot();
    if (savedSlot > 0) {
        chorusSetSlot(savedSlot);
        Serial.printf("prefs: resuming at slot %d/%d\n", chorusSlot() + 1, chorusSlotCount());
    }
    s_savedSlot = chorusSlot();  // do not rewrite what was just read

    // Clock, then schedule. netTimeBegin() also installs the timezone, which
    // rtcEpoch() depends on: the PCF85063 stores *local* time, so the epoch must
    // be built with the same CST-8 rules that localtime() will use later.
    netTimeBegin();
    rtcBegin();
    const time_t rtcNow = rtcEpoch();
    if (rtcNow > VALID_EPOCH) {
        struct timeval tv = {rtcNow, 0};
        settimeofday(&tv, nullptr);
        struct tm lt;
        localtime_r(&rtcNow, &lt);
        Serial.printf("rtc: 时钟 %04d-%02d-%02d %02d:%02d:%02d\n", lt.tm_year + 1900,
                      lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
    } else if (rtcPresent()) {
        Serial.println("rtc: 芯片在，时间未校准；等 Wi-Fi 对时或 settime");
    } else {
        Serial.println("rtc: 未检测到 PCF85063（仅本板有）");
    }

    scheduleBegin();
    printSchedule();
    s_schedPlaying = true;  // we boot playing; the first check parks us if we must
#if defined(BOARD_LCD35B) || defined(BOARD_RLCD42)
    audioSetVolume(0.35f);   // comfortable starting level for the ES8311 speaker
#if defined(BOARD_LCD35B)
    s_baseVolume = audioGetVolume();
#endif
#endif
    audioSetRunning(true);

    uiFullRedraw();
}

static void sleepNow() {
    Serial.println("pause timeout: going dark");
    audioSetRunning(false);
    displayGfx().fillScreen(RGB565_BLACK);
    displayGfx().setTextSize(2);
    displayGfx().setTextColor(RGB565_WHITE, RGB565_BLACK);
    displayGfx().setCursor(12, 12);
    uiDrawText(12, 12, 2, RGB565_WHITE, RGB565_BLACK, "已暂停 正在关机");
    displayFlush();
    delay(900);
    displayGfx().fillScreen(RGB565_BLACK);
    displayFlush();
    displaySetBrightness(0);
    displaySetSleep(true);

    boardPowerShutdown();
    dark = true;
}

// ---- timed playback -------------------------------------------------------
//
// The device stays powered between windows: the schedule is useless if the rail
// is cut, so while a schedule is armed the pause timeout parks the device in a
// dark standby instead of calling AXP2101 shutdown. That trade (a few tens of mA
// around the clock) is the price of "it sings at 7:00 without being touched".

static void schedPlay() {
    Serial.println("sched: 开始播放");
    if (dark) {
        dark = false;
        s_standby = false;
        displaySetSleep(false);
        displaySetBrightness(AMOLED_BRIGHTNESS);
#if defined(BOARD_LCD35B)
        gesture::gestureBegin();
#endif
    }
    if (!chorusEnabled()) chorusSetEnabled(true);
    audioSetRunning(true);
    pausedSinceMs = 0;
    uiFullRedraw();
}

// Paints the parked screen. Kept separate from schedStandby() so a schedule edit
// made while the device is already parked can refresh the frame without
// re-running the 2.6 s hold or touching the backlight.
static void drawStandbyPage() {
    const ScheduleConfig cfg = scheduleGet();
    char buf[48];
    const int x = 18;
    const uint16_t blue = rgb565(90, 200, 255);
    displayGfx().fillScreen(RGB565_BLACK);
    uiDrawText(x, 84, 3, RGB565_WHITE, RGB565_BLACK, "定时播放");

    // Both windows, so the parked screen answers "when will it sing next"
    // without anyone reaching for a phone.
    int y = 146;
    for (int i = 0; i < SCHED_WINDOWS; i++) {
        const ScheduleWindow& w = cfg.win[i];
        if (w.durMin == 0) continue;
        snprintf(buf, sizeof(buf), "时段%d  %02u:%02u - %02u:%02u", i + 1, w.startMin / 60,
                 w.startMin % 60, (w.startMin + w.durMin) / 60 % 24,
                 (w.startMin + w.durMin) % 60);
        uiDrawText(x, y, 2, blue, RGB565_BLACK, buf);
        y += 40;
    }

    const time_t now = time(nullptr);
    if (now > VALID_EPOCH) {
        struct tm lt;
        localtime_r(&now, &lt);
        snprintf(buf, sizeof(buf), "现在 %02d:%02d", lt.tm_hour, lt.tm_min);
        uiDrawText(x, 262, 2, rgb565(170, 170, 170), RGB565_BLACK, buf);
        const uint16_t next =
            scheduleNextStart((uint16_t)(lt.tm_hour * 60 + lt.tm_min));
        if (next != 0xFFFF) {
            snprintf(buf, sizeof(buf), "下次 %02u:%02u", next / 60, next % 60);
            uiDrawText(x, 296, 2, rgb565(170, 170, 170), RGB565_BLACK, buf);
        }
        uiDrawText(x, 332, 1, rgb565(120, 120, 120), RGB565_BLACK, netTimeStateName());
    } else {
        uiDrawText(x, 262, 2, rgb565(220, 120, 120), RGB565_BLACK, "时间未校准");
        uiDrawText(x, 300, 1, rgb565(150, 150, 150), RGB565_BLACK, "串口输入 wifi 名称 密码");
    }
    uiDrawText(x, 386, 2, rgb565(130, 130, 130), RGB565_BLACK, "轻触屏幕立即播放");
    displayFlush();
}

static void schedStandby() {
    if (dark) {
        s_standby = true;
        drawStandbyPage();  // backlight is off, but the frame must stay current
        displaySetBrightness(0);
        return;
    }
    Serial.println("sched: 进入待机，等待下一次定时");
    chorusSetEnabled(false);
    audioSetRunning(false);
    pausedSinceMs = 0;

    drawStandbyPage();
    delay(2600);

    // Backlight off, but deliberately *no* panel sleep: the AXS15231B touch
    // controller starts reporting a phantom contact a few seconds after the
    // panel receives display-off, which would wake the device straight back up.
    // A black frame at brightness 0 is indistinguishable in the room.
    displaySetBrightness(0);
    dark = true;
    s_standby = true;
}

static void scheduleTick() {
    // While the schedule editor is open the panel belongs to the user: blanking
    // the screen under their finger because a window just ended would be a
    // surprise, and the clock sync can wait a minute.
    if (settingsActive()) return;

    static uint32_t lastCheck = 0;
    static uint32_t lastClockSync = 0;
    const ScheduleConfig cfg = scheduleGet();
    if (!cfg.enabled) {
        s_schedPlaying = false;
        return;
    }
    if (millis() - lastCheck < SCHED_CHECK_MS) return;
    lastCheck = millis();

    // The ESP32's own RTC drifts; the PCF85063 is the accurate one. Once a
    // minute, re-seed the system clock from the chip so a device left in standby
    // for weeks still opens its window on time. NTP writes the chip, so this
    // reads back exactly what was calibrated.
    if (millis() - lastClockSync >= 60000) {
        lastClockSync = millis();
        const time_t rtcNowSync = rtcEpoch();
        if (rtcNowSync > VALID_EPOCH) {
            const time_t sysNow = time(nullptr);
            if (sysNow <= VALID_EPOCH || (rtcNowSync > sysNow ? rtcNowSync - sysNow
                                                              : sysNow - rtcNowSync) >= 2) {
                struct timeval tv = {rtcNowSync, 0};
                settimeofday(&tv, nullptr);
            }
        }
    }

    const time_t now = time(nullptr);
    if (now < VALID_EPOCH) return;  // clock unknown: never guess
    struct tm lt;
    localtime_r(&now, &lt);
    const uint16_t minuteOfDay = (uint16_t)(lt.tm_hour * 60 + lt.tm_min);
    const bool inWindow = scheduleInWindow(minuteOfDay);
    if (inWindow) s_manualPlay = false;  // the window takes over from a manual wake
    const bool shouldPlay = inWindow || s_manualPlay;

    // One resync a day keeps the RTC crystal honest over weeks of standby.
    if (lt.tm_hour == 3 && lt.tm_min == 0 && s_lastSyncDay != lt.tm_yday) {
        s_lastSyncDay = lt.tm_yday;
        netTimeRequestSync();
    }

    if (shouldPlay && !s_schedPlaying) {
        s_schedPlaying = true;
        Serial.printf("sched: tick %02u:%02u 窗口内=%d 手动=%d\n", lt.tm_hour, lt.tm_min,
                      inWindow ? 1 : 0, s_manualPlay ? 1 : 0);
        schedPlay();
    } else if (!shouldPlay && s_schedPlaying) {
        s_schedPlaying = false;
        Serial.printf("sched: tick %02u:%02u 窗口结束\n", lt.tm_hour, lt.tm_min);
        schedStandby();
    }
}

// ---- serial console -------------------------------------------------------
//
// There is no keyboard on this board, so the clock and the schedule are set from
// the USB serial port. Everything typed here is a one-liner, and `help` prints
// the list. Commands are deliberately terse because they get used on a phone's
// serial app as often as on a laptop.

static void printClock() {
    const time_t now = time(nullptr);
    char buf[32];
    if (now > VALID_EPOCH) {
        struct tm lt;
        localtime_r(&now, &lt);
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &lt);
        Serial.printf("现在: %s (CST-8)\n", buf);
    } else {
        Serial.println("现在: 未知（RTC 未设置且未对时）");
    }
    struct tm rt;
    if (rtcRead(&rt)) {
        Serial.printf("RTC : 20%02d-%02d-%02d %02d:%02d:%02d%s\n", rt.tm_year - 100,
                      rt.tm_mon + 1, rt.tm_mday, rt.tm_hour, rt.tm_min, rt.tm_sec,
                      rtcTimeValid() ? "" : "  [未校准]");
    } else {
        Serial.println("RTC : 未检测到芯片");
    }
    Serial.printf("网络: %s，%s\n", netTimeConfigured() ? "已配置" : "未配置", netTimeStateName());
    printSchedule();
    Serial.printf("状态: %s\n", s_schedPlaying ? "播放中" : (s_standby ? "待机" : "空闲"));
}

static void handleCommand(char* line) {
    // Split the verb off, keep the rest for commands that take free text.
    char* verb = strtok(line, " \t");
    if (!verb) return;
    char* rest = strtok(nullptr, "");  // the remainder of the line, spaces intact
    while (rest && (*rest == ' ' || *rest == '\t')) rest++;

    if (!strcmp(verb, "help") || !strcmp(verb, "?")) {
        Serial.println("命令: help | time | wifi <名称> <密码> | wifi - | "
                       "settime YYYY-MM-DD HH:MM:SS");
        Serial.println("      sched on|off | sched 1 07:00 60 | sched 2 18:00 60 | settings");
        Serial.println("      分钟填 0 表示关掉该时段；屏幕长按可直接打开定时设置页");
        Serial.println("      shot 把当前画面按 RGB565 原始数据从串口发出（调试用）");
        Serial.println("      tap X Y 向设置页注入一次点击（调试用）");
    } else if (!strcmp(verb, "time")) {
        printClock();
    } else if (!strcmp(verb, "settings")) {
#if defined(BOARD_LCD35B)
        if (settingsActive()) {
            settingsClose();
            uiFullRedraw();
            Serial.println("settings: 已从串口关闭");
        } else if (dark) {
            Serial.println("settings: 屏幕在待机，先轻触屏幕唤醒");
        } else {
            settingsOpen();
        }
#else
        Serial.println("settings: 只有 3.5B 的触摸屏有设置页");
#endif
    } else if (!strcmp(verb, "wifi")) {
        if (!rest || !*rest) {
            Serial.printf("wifi: %s\n", netTimeConfigured() ? "已配置" : "未配置");
        } else if (!strcmp(rest, "-")) {
            netTimeSetCredentials("", "");
        } else {
            char* ssid = strtok(rest, " \t");
            char* pass = strtok(nullptr, "");  // password may itself contain spaces
            while (pass && *pass == ' ') pass++;
            netTimeSetCredentials(ssid, pass ? pass : "");
        }
    } else if (!strcmp(verb, "sched")) {
        if (!rest || !*rest) {
            printSchedule();
        } else if (!strcmp(rest, "on") || !strcmp(rest, "off")) {
            const bool on = !strcmp(rest, "on");
            scheduleSetEnabled(on);
            s_manualPlay = false;
            Serial.printf("sched: %s\n", on ? "已开启" : "已关闭");
            if (!on) {
                s_schedPlaying = false;
                // Turning the schedule off must not leave a dark, parked device.
                if (dark && s_standby) schedPlay();
            } else {
                s_schedPlaying = true;  // the next tick decides: play or park
                // A parked device keeps its frame on the canvas; refresh it so
                // the panel shows the windows that were just set.
                if (dark && s_standby) schedStandby();
            }
        } else {
            unsigned idx = 1, hh = 0, mm = 0, dur = 0;
            int n = sscanf(rest, "%u:%u %u", &hh, &mm, &dur);  // without the index
            if (n != 3) n = sscanf(rest, "%u %u:%u %u", &idx, &hh, &mm, &dur);
            if (n >= 3 && idx >= 1 && idx <= SCHED_WINDOWS && hh < 24 && mm < 60
                && dur <= 180) {
                scheduleSetWindow((uint8_t)(idx - 1), (uint16_t)(hh * 60 + mm),
                                  (uint16_t)dur);
                scheduleSetEnabled(true);
                s_manualPlay = false;
                // We are playing right now, so the next tick can park the device
                // if this new window has not started yet.
                s_schedPlaying = chorusEnabled() && !dark;
                Serial.println("sched: 已保存");
                printSchedule();
                if (dark && s_standby) schedStandby();  // keep the parked frame current
            } else {
                Serial.println("sched: 用法 sched on|off | sched 1 07:00 60 | sched 2 18:00 60");
            }
        }
    } else if (!strcmp(verb, "settime")) {
    } else if (!strcmp(verb, "shot")) {
        // Diagnostic: stream the composed frame as raw RGB565 (LE) so a host can
        // rebuild what the panel is showing. There is no camera on this board and
        // the canvas already holds the answer; at 115200 it blocks for ~30 s.
        uint16_t* fb = displayFrameBuffer();
        if (!fb) {
            Serial.println("shot: 本板没有全屏缓冲");
        } else {
            const size_t bytes = (size_t)board::LCD_WIDTH * board::LCD_HEIGHT * 2;
            Serial.printf("shot: %dx%d %u bytes\n", board::LCD_WIDTH, board::LCD_HEIGHT,
                          (unsigned)bytes);
            Serial.flush();
            Serial.write((const uint8_t*)fb, bytes);
            Serial.flush();
            Serial.println("\nshot: done");
        }
    } else if (!strcmp(verb, "tap")) {
        // Bench aid: inject one contact into the schedule editor, so its hit
        // boxes and buttons can be exercised over serial (no finger needed).
#if defined(BOARD_LCD35B)
        int x = 0, y = 0;
        if (!rest || sscanf(rest, "%d %d", &x, &y) != 2) {
            Serial.println("tap: 用法 tap 200 90（会先打开设置页）");
        } else {
            if (!settingsActive()) {
                if (dark) schedPlay();
                settingsOpen();
            }
            gesture::Point p;
            p.x = (float)x;
            p.y = (float)y;
            p.id = 0;
            settingsTick(nullptr, 0);  // clear the swallow / held-contact state
            settingsTick(&p, 1);       // press on the target
            settingsTick(nullptr, 0);  // release
            if (!settingsActive()) {
                Serial.println("tap: 设置页已关闭");
                gesture::gestureBegin();
                uiFullRedraw();
            }
        }
#else
        Serial.println("tap: 只有 3.5B 有设置页");
#endif
    } else if (!strcmp(verb, "settime")) {
        int Y = 0, M = 0, D = 0, h = 0, m = 0, s = 0;
        if (rest && sscanf(rest, "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &m, &s) >= 5) {
            struct tm t = {};
            t.tm_year = Y - 1900;
            t.tm_mon = M - 1;
            t.tm_mday = D;
            t.tm_hour = h;
            t.tm_min = m;
            t.tm_sec = s;
            t.tm_isdst = -1;
            const time_t e = mktime(&t);
            if (e > VALID_EPOCH) {
                struct timeval tv = {e, 0};
                settimeofday(&tv, nullptr);
                rtcSetEpoch(e);
                Serial.println("settime: 已写入系统时钟与 RTC");
            } else {
                Serial.println("settime: 解析失败");
            }
        } else {
            Serial.println("settime: 用法 settime 2026-12-03 21:05:00");
        }
    } else {
        Serial.printf("未知命令 \"%s\"，输入 help 查看\n", verb);
    }
}

static void pollSerialConsole() {
    static char buf[96];
    static size_t n = 0;
    while (Serial.available()) {
        const int c = Serial.read();
        if (c < 0) break;
        if (c == '\r') continue;
        if (c == '\n') {
            buf[n] = 0;
            if (n) handleCommand(buf);
            n = 0;
        } else if (n < sizeof(buf) - 1) {
            buf[n++] = (char)c;
        }
    }
}

void loop() {
#if defined(BOARD_RLCD42)
    // Heartbeat for the mono panel: also reports how fast the 1 bpp frame
    // actually reaches the ST7305 (pack time + SPI transfer).
    static uint32_t s_lastHb = 0;
    if (millis() - s_lastHb >= 5000) {
        s_lastHb = millis();
        Serial.printf("hb: font=%d vol=%d%% slot=%d chorus=%d dark=%d heap=%u psram=%u "
                      "frames=%lu frame=%lums pack=%lums\n",
                      chineseTextReady() ? 1 : 0,
                      (int)(audioGetVolume() * 100.0f + 0.5f),
                      chorusSlot() + 1, chorusEnabled() ? 1 : 0, dark ? 1 : 0,
                      (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(),
                      (unsigned long)displayPanelFrames(),
                      (unsigned long)displayPanelLastFrameMs(),
                      (unsigned long)displayPanelLastPackMs());
    }
#endif
#if defined(BOARD_LCD185C)
    static uint32_t s_lastHb = 0;
    if (millis() - s_lastHb >= 5000) {
        s_lastHb = millis();
        Serial.printf("hb: font=%d vol=%d%% slot=%d chorus=%d dark=%d heap=%u\n",
                      chineseTextReady() ? 1 : 0,
                      (int)(audioGetVolume() * 100.0f + 0.5f),
                      chorusSlot() + 1, chorusEnabled() ? 1 : 0, dark ? 1 : 0,
                      (unsigned)ESP.getFreeHeap());
    }
#endif
    chineseTextMaintain();
#if LYREBIRD_GALAXY_DIAG
    // Loop-stage timing. galaxyFrame() reports a steady ~24 ms/frame at both 24 fps
    // and 2 fps, so the missing half second is spent somewhere outside it. These
    // three totals name the stage instead of leaving it to guesswork.
    static uint64_t s_usTouch = 0, s_usChorus = 0, s_usUi = 0;
    static uint64_t s_usChrome = 0, s_usFrame = 0;
    static uint32_t s_usLoops = 0, s_usReport = 0;
    const uint32_t tStage0 = micros();
#endif
    buttonsUpdate();
#if LYREBIRD_GALAXY_DIAG
    const uint32_t tStage1 = micros();
#endif
    chorusTick();
#if LYREBIRD_GALAXY_DIAG
    const uint32_t tStage2 = micros();
#endif
    netTimeTick();
    pollSerialConsole();
    scheduleTick();

#if defined(BOARD_LCD35B)
    // The schedule editor is modal: it owns the panel and the touch contacts, and
    // the chorus keeps singing underneath so a change can be heard immediately.
    if (settingsActive()) {
        int touchCount = 0;
        const gesture::Point* points = buttonsRawPoints(&touchCount);
        if (!settingsTick(points, touchCount)) {
            // Closed from the page itself (返回): hand the panel back. The dwell
            // timer restarts so the bird on screen gets its full minute again.
            gesture::gestureBegin();
            lastSlotSeen = chorusSlot();
            slotSinceMs = millis();
            dwellWrapUp = false;
            chorusWrapUp(false);
            uiFullRedraw();
        }
        delay(20);
        return;
    }
#endif

    if (!chorusEnabled()) {
        if (!pausedSinceMs) pausedSinceMs = millis();
        else if (millis() - pausedSinceMs >= PAUSE_OFF_MS && !dark) {
            // With a schedule armed the rail must stay up, so a pause parks the
            // device in standby instead of asking AXP2101 to cut power. Without a
            // clock there is no window to wait for, so fall back to shutdown.
            if (scheduleGet().enabled && time(nullptr) > VALID_EPOCH) schedStandby();
            else sleepNow();
        }
    } else {
        pausedSinceMs = 0;
    }

    if (dark) {
#if defined(BOARD_LCD35B)
        // Any contact wakes the screen; the gesture engine is reset so the wake
        // tap is not also read as a tap/long-press.
        int touchCount = 0;
        const gesture::Point* points = buttonsRawPoints(&touchCount);
        const bool touched = points && touchCount > 0;
#else
        const bool touched = btnWasReleased(BTN_A) || btnWasReleased(BTN_B)
                             || btnWasReleased(BTN_C);
#endif
        if (touched) {
#if defined(BOARD_LCD35B)
            Serial.printf("sched: 轻触唤醒（触点 %d，待机=%d）\n", touchCount, s_standby ? 1 : 0);
#else
            Serial.printf("sched: 按键唤醒（待机=%d）\n", s_standby ? 1 : 0);
#endif
            if (s_standby) {
                // A touch during a scheduled standby means "sing now": resume and
                // hold that until the next window boundary.
                s_manualPlay = true;
                s_schedPlaying = true;
                schedPlay();
            } else {
                // Paused: the wake only lights the panel, the device stays paused.
                dark = false;
                pausedSinceMs = millis();
                displaySetSleep(false);
                displaySetBrightness(AMOLED_BRIGHTNESS);
#if defined(BOARD_LCD35B)
                gesture::gestureBegin();
#endif
                uiFullRedraw();
            }
        }
        delay(20);
        return;
    }

    bool chromeDirty = false;
    bool fullDirty = false;

#if defined(BOARD_LCD35B)
    // Everything on this board is driven by gestures, which already recorded
    // their effect in the handler; just publish the dirty flags.
    chromeDirty = s_chromeDirty;
    fullDirty = s_fullDirty;
    s_chromeDirty = false;
    s_fullDirty = false;
#else
    if (btnPressedFor(BTN_A, VOL_HOLD_MS)) {
        volHoldA = true;
        uint32_t nowMs = millis();
        if (nowMs - lastVolStepMs >= VOL_STEP_MS) {
            audioSetVolume(audioGetVolume() - VOL_STEP);
            lastVolStepMs = nowMs;
            chromeDirty = true;
        }
    }
    if (btnWasReleased(BTN_A)) {
        if (!volHoldA) {
            chorusSetSlot(chorusSlot() - 1);
            fullDirty = true;
        }
        volHoldA = false;
    }

    if (btnPressedFor(BTN_B, PAUSE_HOLD_MS) && !bHoldHandled
        && millis() - lastToggleMs > 400) {
        bHoldHandled = true;
        lastToggleMs = millis();
        bool on = !chorusEnabled();
        chorusSetEnabled(on);
        audioSetRunning(on);
        Serial.printf("B hold: chorus %s\n", on ? "on" : "paused");
        chromeDirty = true;
    }
    if (btnWasReleased(BTN_B)) {
        if (!bHoldHandled && chorusEnabled() && !chorusAllBirds()) {
            ChorusMode nm = MODE_CHORUS;
            if (chorusMode() == MODE_CHORUS) nm = MODE_SOLO;
            else if (chorusMode() == MODE_SOLO) nm = MODE_MIX;
            else nm = MODE_CHORUS;
            chorusSetMode(nm);
            chromeDirty = true;
        }
        bHoldHandled = false;
    }

    if (btnPressedFor(BTN_C, VOL_HOLD_MS)) {
        volHoldC = true;
        uint32_t nowMs = millis();
        if (nowMs - lastVolStepMs >= VOL_STEP_MS) {
            audioSetVolume(audioGetVolume() + VOL_STEP);
            lastVolStepMs = nowMs;
            chromeDirty = true;
        }
    }
    if (btnWasReleased(BTN_C)) {
        if (!volHoldC) {
            chorusSetSlot(chorusSlot() + 1);
            fullDirty = true;
        }
        volHoldC = false;
    }
#endif

    // Each bird gets one minute, then the next slot takes over on its own. The
    // minute counts from the last slot change rather than from boot, so a
    // manual pick (touch zone or two-finger swipe) always gets its full minute
    // instead of being cut short by a timer that was already running. This sits
    // after the input block so a manual switch made this iteration wins.
    const int slotNow = chorusSlot();
    if (slotNow != lastSlotSeen) {  // switched by the touch zones or a gesture
        lastSlotSeen = slotNow;
        slotSinceMs = millis();
        dwellWrapUp = false;
    }
    if (!chorusEnabled()) {
        slotSinceMs = millis();  // paused: hold this bird, resume restarts the minute
        dwellWrapUp = false;
    } else if (!dwellWrapUp && millis() - slotSinceMs >= SLOT_DWELL_MS) {
        // The minute is up, but a song is probably mid-phrase. Stop scheduling
        // new songs so this round can play out, and switch once it has: a cut
        // in the middle of a note is the one thing a bird impressionist hates.
        dwellWrapUp = true;
        wrapUpSinceMs = millis();
        chorusWrapUp(true);
        Serial.println("dwell: 60 s up, letting the round finish");
    } else if (dwellWrapUp
               && (chorusIdle() || millis() - wrapUpSinceMs >= WRAP_UP_TIMEOUT_MS)) {
        dwellWrapUp = false;
        chorusSetSlot(slotNow + 1);  // also cancels the wrap-up inside the chorus
        lastSlotSeen = chorusSlot();
        slotSinceMs = millis();
        fullDirty = true;
        Serial.printf("dwell: round over, now slot %d\n", lastSlotSeen + 1);
    }

    // Play counter. Deduped inside, so this is one integer compare per loop and
    // one flash write per slot change, whichever route changed it (touch zone,
    // gesture or the dwell timer).
    saveSlot(chorusSlot());

    if (fullDirty) uiFullRedraw();
    else if (chromeDirty) uiChrome();
#if LYREBIRD_GALAXY_DIAG
    const uint32_t tStage2a = micros();
#endif

    static uint32_t lastFrameMs = 0;
    uint32_t now = millis();
    if (now - lastFrameMs >= FRAME_MS) {
        lastFrameMs = now;
        uiFrame();
    }
#if LYREBIRD_GALAXY_DIAG
    {
        const uint32_t tStage3 = micros();
        s_usTouch += tStage1 - tStage0;
        s_usChorus += tStage2 - tStage1;
        s_usChrome += tStage2a - tStage2;
        s_usFrame += tStage3 - tStage2a;
        s_usUi += tStage3 - tStage2;
        s_usLoops++;
        if (millis() - s_usReport >= 1000) {
            s_usReport = millis();
            const uint32_t n = s_usLoops ? s_usLoops : 1;
            Serial.printf("loop: n=%u touch=%.2f chorus=%.2f chrome=%.2f frame=%.2f ui=%.2f ms glyphs=%u\n",
                          (unsigned)s_usLoops,
                          (double)s_usTouch / 1000.0 / (double)n,
                          (double)s_usChorus / 1000.0 / (double)n,
                          (double)s_usChrome / 1000.0 / (double)n,
                          (double)s_usFrame / 1000.0 / (double)n,
                          (double)s_usUi / 1000.0 / (double)n,
                          (unsigned)g_fontGlyphRenders);
            g_fontGlyphRenders = 0;
            s_usTouch = s_usChorus = s_usChrome = s_usFrame = s_usUi = 0;
            s_usLoops = 0;
        }
    }
#endif

#if LYREBIRD_DEBUG_TOUCH
    static uint32_t lastPerfMs = 0;
    if (now - lastPerfMs >= 2000) {
        lastPerfMs = now;
        Serial.printf("perf: t=%lu slot=%d voices=%d dsp=%d%% vol=%d%% chorus=%d\n",
                      (unsigned long)now, chorusSlot() + 1, syrinxActiveVoices(),
                      (int)(audioGetLoad() * 100.0f + 0.5f),
                      (int)(audioGetVolume() * 100.0f + 0.5f), chorusEnabled());
    }
#endif

    delay(4);
}
