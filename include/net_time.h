// Wi-Fi station + SNTP, used only to keep the clock honest.
//
// The device has no keypad, so credentials live in NVS and are typed once over
// the USB serial console (`wifi <ssid> <password>` in main.cpp). At boot we
// associate, wait for an SNTP answer, push it into the PCF85063, and then switch
// the radio off again: the chorus is the point of the device, and a live Wi-Fi
// link only adds power draw and the odd audio hiccup once the clock is set.
// Once a day the schedule re-arms a short resync, so a device left plugged in
// for weeks does not drift with the RTC crystal.
#pragma once

// Load credentials and, if any are stored, start associating. Non-blocking.
void netTimeBegin();

// Drive the state machine. Call every loop() iteration; it never blocks.
void netTimeTick();

bool netTimeConfigured();  // credentials stored
bool netTimeSynced();      // this boot has already written the clock
bool netTimeBusy();        // associating or syncing right now

// Store credentials (persisted) and reconnect. Passing an empty ssid forgets.
void netTimeSetCredentials(const char* ssid, const char* pass);

// Ask for one more sync window (used by the daily schedule). No-op without
// credentials or while a sync is already running.
void netTimeRequestSync();

const char* netTimeStateName();  // for the serial console and the log
