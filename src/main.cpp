// Lyrebird on Waveshare ESP32-S3-Touch-AMOLED-2.16.
// A/C: bird / volume. B: mode / pause. All three are touch zones.
#include <Arduino.h>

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

#if defined(BOARD_LCD35B)
// Set by the gesture handler (called from buttonsUpdate) and consumed by loop().
static bool s_chromeDirty = false;
static bool s_fullDirty = false;
static float s_baseVolume = 0.0f;

static void onGesture(gesture::Action action, float x, float) {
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
#if defined(BOARD_LCD35B)
    audioSetVolume(0.35f);   // comfortable starting level for the ES8311 speaker
    s_baseVolume = audioGetVolume();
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

void loop() {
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

    if (!chorusEnabled()) {
        if (!pausedSinceMs) pausedSinceMs = millis();
        else if (millis() - pausedSinceMs >= PAUSE_OFF_MS && !dark) sleepNow();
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
            dark = false;
            pausedSinceMs = millis();
            displaySetSleep(false);
            displaySetBrightness(AMOLED_BRIGHTNESS);
#if defined(BOARD_LCD35B)
            gesture::gestureBegin();
#endif
            uiFullRedraw();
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
