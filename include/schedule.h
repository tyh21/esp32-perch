// Timed playback: up to two daily windows during which the device sings by
// itself.
//
// The windows are stored in NVS so they survive the power cycle the pause
// timeout performs. Wall-clock time comes from the system clock, which is
// seeded by the PCF85063 at boot and corrected by SNTP whenever the radio finds
// a network.
//
// Two windows, not one, because "morning and evening" is how a bird device gets
// used: 07:00-08:00 and 18:00-19:00. A window with `durMin == 0` is switched
// off, which is how a single-window setup is expressed without a second
// "count" field that could disagree with the array.
#pragma once

#include <stdint.h>

#define SCHED_WINDOWS 2

struct ScheduleWindow {
    uint16_t startMin;  // minutes after local midnight, 0..1439
    uint16_t durMin;    // window length in minutes, 0..1439 (0 = window off)
};

struct ScheduleConfig {
    bool enabled;
    ScheduleWindow win[SCHED_WINDOWS];
};

void scheduleBegin();  // load from NVS
ScheduleConfig scheduleGet();

void scheduleSetEnabled(bool enabled);  // persists

// index is 0-based. A durMin of 0 turns that window off. Returns false when the
// index is out of range. Persists.
bool scheduleSetWindow(uint8_t index, uint16_t startMin, uint16_t durMin);

// True when `minutesOfDay` falls inside any enabled window. A window that runs
// past midnight (e.g. 23:30 + 90) is handled as one range, not two.
bool scheduleInWindow(uint16_t minutesOfDay);

// Start minute of the window that opens next, or 0xFFFF when nothing is armed.
// When the current minute is inside a window this returns that window's start,
// which the standby screen shows as "直到 08:00".
uint16_t scheduleNextStart(uint16_t minutesOfDay);
