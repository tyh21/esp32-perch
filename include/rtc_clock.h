// PCF85063 real-time clock on the board's shared I2C bus.
//
// The 3.5B carries a PCF85063ATL at 0x51 whose VDD comes from the AXP2101's
// VRTC rail, so a cell in the SH1.0 backup header keeps it counting while the
// board is unpowered. Nothing else on the board drives it: the factory BSP
// (components/esp_bsp/bsp_pcf85063.c) only reads and writes the time and never
// touches the alarm registers, and RTC_INT is not routed to any ESP32 pin.
//
// The chip stores local time as BCD with a two-digit year, so everything here
// is local wall-clock, not UTC. Bit 7 of the seconds register is the OS
// ("oscillator stopped") flag: the factory sets it when the cell has been out,
// which is exactly the "this clock has never been set" signal we need.
#pragma once

#include <stdint.h>
#include <time.h>

// Probe 0x51 and report whether the chip answered. Safe to call twice.
bool rtcBegin();
bool rtcPresent();

// Raw chip time, as local time. Returns false if the chip is missing or read
// failed (out is then untouched).
bool rtcRead(struct tm* out);

// Write local time into the chip; also clears the OS flag.
bool rtcWrite(const struct tm* in);

// False until the clock has been set at least once (OS flag or an implausible
// year). Useful for telling "1970" apart from "really 1970".
bool rtcTimeValid();

// Local wall clock from the chip, or 0 when it is missing/invalid.
time_t rtcEpoch();
bool rtcSetEpoch(time_t t);
