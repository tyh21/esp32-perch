#include "rtc_clock.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_config.h"

#if defined(BOARD_LCD35B)

#define RTC_ADDR 0x51
#define RTC_REG_SECONDS 0x04   // 0x04..0x0A run seconds..years, all BCD

static bool s_present = false;

static uint8_t bcd2dec(uint8_t v) { return (uint8_t)(((v >> 4) * 10) + (v & 0x0F)); }
static uint8_t dec2bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static bool readRegs(uint8_t reg, uint8_t* out, uint8_t len) {
    Wire.beginTransmission(RTC_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)RTC_ADDR, len) != len) return false;
    for (uint8_t i = 0; i < len; i++) out[i] = (uint8_t)Wire.read();
    return true;
}

static bool writeRegs(uint8_t reg, const uint8_t* data, uint8_t len) {
    Wire.beginTransmission(RTC_ADDR);
    Wire.write(reg);
    for (uint8_t i = 0; i < len; i++) Wire.write(data[i]);
    return Wire.endTransmission() == 0;
}

bool rtcBegin() {
    if (s_present) return true;
    // Wire is already up: the PMU and the touch panel begin it first. Probe by
    // address, and only re-begin the bus if that failed (never assume the order
    // of setup() calls).
    Wire.beginTransmission(RTC_ADDR);
    if (Wire.endTransmission() == 0) {
        s_present = true;
        return true;
    }
    Wire.begin(board::IIC_SDA, board::IIC_SCL);
    Wire.beginTransmission(RTC_ADDR);
    s_present = Wire.endTransmission() == 0;
    return s_present;
}

bool rtcPresent() { return s_present; }

bool rtcRead(struct tm* out) {
    if (!s_present) return false;
    uint8_t d[7];
    if (!readRegs(RTC_REG_SECONDS, d, sizeof(d))) return false;
    struct tm t = {};
    t.tm_sec = bcd2dec(d[0] & 0x7F);
    t.tm_min = bcd2dec(d[1] & 0x7F);
    t.tm_hour = bcd2dec(d[2] & 0x3F);
    t.tm_mday = bcd2dec(d[3] & 0x3F);
    t.tm_wday = bcd2dec(d[4] & 0x07);
    t.tm_mon = bcd2dec(d[5] & 0x1F) - 1;
    t.tm_year = bcd2dec(d[6]) + 100;  // 2000..2099
    t.tm_isdst = 0;
    *out = t;
    return true;
}

bool rtcWrite(const struct tm* in) {
    if (!s_present) return false;
    struct tm t = *in;
    if (t.tm_year < 100 || t.tm_year > 199) return false;
    const uint8_t d[7] = {
        (uint8_t)(dec2bcd((uint8_t)t.tm_sec) & 0x7F),   // bit 7 = 0 clears OS
        (uint8_t)(dec2bcd((uint8_t)t.tm_min) & 0x7F),
        (uint8_t)(dec2bcd((uint8_t)t.tm_hour) & 0x3F),
        (uint8_t)(dec2bcd((uint8_t)t.tm_mday) & 0x3F),
        (uint8_t)(dec2bcd((uint8_t)t.tm_wday) & 0x07),
        (uint8_t)(dec2bcd((uint8_t)(t.tm_mon + 1)) & 0x1F),
        dec2bcd((uint8_t)(t.tm_year - 100)),
    };
    return writeRegs(RTC_REG_SECONDS, d, sizeof(d));
}

bool rtcTimeValid() {
    if (!s_present) return false;
    uint8_t sec = 0;
    if (!readRegs(RTC_REG_SECONDS, &sec, 1)) return false;
    if (sec & 0x80) return false;  // OS: the oscillator stopped, time is junk
    struct tm t;
    if (!rtcRead(&t)) return false;
    return t.tm_year >= 124 && t.tm_year <= 199;  // 2024..2099
}

time_t rtcEpoch() {
    if (!rtcTimeValid()) return 0;
    struct tm t;
    if (!rtcRead(&t)) return 0;
    t.tm_isdst = -1;
    time_t e = mktime(&t);
    return e > 0 ? e : 0;
}

bool rtcSetEpoch(time_t now) {
    if (now <= 0) return false;
    if (!s_present) return false;
    struct tm t;
    localtime_r(&now, &t);
    return rtcWrite(&t);
}

#else  // ---- boards without a PCF85063 ----

bool rtcBegin() { return false; }
bool rtcPresent() { return false; }
bool rtcRead(struct tm*) { return false; }
bool rtcWrite(const struct tm*) { return false; }
bool rtcTimeValid() { return false; }
time_t rtcEpoch() { return 0; }
bool rtcSetEpoch(time_t) { return false; }

#endif
