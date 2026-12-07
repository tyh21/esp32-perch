#include "schedule.h"

#include <Preferences.h>

#define SCHED_NS "lyrebird"
// Window 1 keeps the original keys, so a device flashed with the single-window
// firmware keeps its 07:00 setting instead of losing it on the update.
#define KEY_ON "scOn"
#define KEY_START "scStart"
#define KEY_DUR "scDur"
#define KEY_START2 "scS2"
#define KEY_DUR2 "scD2"

#define DEFAULT_START 450    // 07:30
#define DEFAULT_START2 1110  // 18:30
#define DEFAULT_DUR 60

static Preferences s_prefs;
static ScheduleConfig s_cfg = {false, {{DEFAULT_START, DEFAULT_DUR}, {DEFAULT_START2, DEFAULT_DUR}}};

static void sanitise(ScheduleWindow& w) {
    if (w.startMin >= 1440) w.startMin %= 1440;
    if (w.durMin > 1439) w.durMin = 1439;  // 0 is legal: window off
}

void scheduleBegin() {
    s_prefs.begin(SCHED_NS, false);
    s_cfg.enabled = s_prefs.getBool(KEY_ON, false);
    s_cfg.win[0].startMin = (uint16_t)s_prefs.getUShort(KEY_START, DEFAULT_START);
    s_cfg.win[0].durMin = (uint16_t)s_prefs.getUShort(KEY_DUR, DEFAULT_DUR);
    s_cfg.win[1].startMin = (uint16_t)s_prefs.getUShort(KEY_START2, DEFAULT_START2);
    s_cfg.win[1].durMin = (uint16_t)s_prefs.getUShort(KEY_DUR2, DEFAULT_DUR);
    for (auto& w : s_cfg.win) sanitise(w);
}

ScheduleConfig scheduleGet() { return s_cfg; }

void scheduleSetEnabled(bool enabled) {
    s_cfg.enabled = enabled;
    s_prefs.putBool(KEY_ON, enabled);
}

bool scheduleSetWindow(uint8_t index, uint16_t startMin, uint16_t durMin) {
    if (index >= SCHED_WINDOWS) return false;
    ScheduleWindow& w = s_cfg.win[index];
    w.startMin = startMin % 1440;
    w.durMin = durMin > 1439 ? 1439 : durMin;
    if (index == 0) {
        s_prefs.putUShort(KEY_START, w.startMin);
        s_prefs.putUShort(KEY_DUR, w.durMin);
    } else {
        s_prefs.putUShort(KEY_START2, w.startMin);
        s_prefs.putUShort(KEY_DUR2, w.durMin);
    }
    return true;
}

bool scheduleInWindow(uint16_t minutesOfDay) {
    const uint32_t t = minutesOfDay % 1440;
    for (const auto& w : s_cfg.win) {
        if (w.durMin == 0) continue;  // window switched off
        const uint32_t start = w.startMin;
        const uint32_t len = w.durMin;
        if (start + len <= 1440) {
            if (t >= start && t < start + len) return true;
        } else if (t >= start || t < (start + len) % 1440) {
            return true;  // wraps past midnight
        }
    }
    return false;
}

uint16_t scheduleNextStart(uint16_t minutesOfDay) {
    if (!s_cfg.enabled) return 0xFFFF;
    const uint16_t now = minutesOfDay % 1440;
    uint16_t best = 0xFFFF;
    uint16_t bestDelta = 0xFFFF;
    for (const auto& w : s_cfg.win) {
        if (w.durMin == 0) continue;
        const uint16_t delta = (uint16_t)((w.startMin + 1440 - now) % 1440);
        if (delta < bestDelta) {
            bestDelta = delta;
            best = w.startMin;
        }
    }
    return best;
}
