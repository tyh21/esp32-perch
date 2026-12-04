#include "net_time.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <time.h>

#include "rtc_clock.h"

#define NET_NS "netcfg"
#define CONNECT_TIMEOUT_MS 15000UL
#define SYNC_TIMEOUT_MS 20000UL
#define KEEP_MS 4000UL        // stay associated a moment after writing the clock
#define RETRY_GAP_MS 300000UL // 5 min between attempts
#define RETRY_MAX 3
#define VALID_EPOCH 1700000000L  // 2023-11; anything older means SNTP has not answered

enum NetState : uint8_t { ST_IDLE, ST_CONNECTING, ST_SYNCING, ST_KEEP, ST_FAILED };

static Preferences s_prefs;
static char s_ssid[33];
static char s_pass[65];
static bool s_configured = false;
static bool s_synced = false;
static NetState s_state = ST_IDLE;
static uint32_t s_stateSince = 0;
static uint32_t s_retryAt = 0;
static uint8_t s_attempts = 0;
static bool s_syncWanted = false;

static void wifiOff() {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
}

static void startConnect() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(s_ssid, s_pass);
    s_state = ST_CONNECTING;
    s_stateSince = millis();
    s_attempts++;
    Serial.printf("net: 连接 \"%s\"（第 %u 次）\n", s_ssid, (unsigned)s_attempts);
}

void netTimeBegin() {
    s_prefs.begin(NET_NS, false);
    s_ssid[0] = 0;
    s_pass[0] = 0;
    s_configured = s_prefs.getString("ssid", s_ssid, sizeof(s_ssid)) > 1 && s_ssid[0];
    if (s_configured) s_prefs.getString("pass", s_pass, sizeof(s_pass));

    // Set the timezone now: localtime()/mktime() and the RTC module both assume
    // local time, and the PCF85063 stores local time. No network needed for this.
    configTzTime("CST-8", "ntp.aliyun.com", "cn.pool.ntp.org", "ntp.tencent.com");

    if (!s_configured) {
        Serial.println("net: 未配置 Wi-Fi，串口输入 wifi <名称> <密码> 后自动对时");
        return;
    }
    startConnect();
}

static void fail(const char* why) {
    Serial.printf("net: %s，稍后重试\n", why);
    wifiOff();
    s_state = ST_FAILED;
    s_retryAt = millis() + RETRY_GAP_MS;
}

void netTimeTick() {
    if (!s_configured) return;
    const uint32_t nowMs = millis();
    switch (s_state) {
        case ST_CONNECTING:
            if (WiFi.status() == WL_CONNECTED) {
                Serial.printf("net: 已连接，IP %s\n", WiFi.localIP().toString().c_str());
                s_state = ST_SYNCING;
                s_stateSince = nowMs;
            } else if (nowMs - s_stateSince > CONNECT_TIMEOUT_MS) {
                fail("连接超时");
            }
            break;
        case ST_SYNCING: {
            const time_t t = time(nullptr);
            if (t > VALID_EPOCH) {
                if (rtcSetEpoch(t)) {
                    struct tm lt;
                    localtime_r(&t, &lt);
                    Serial.printf("rtc: 已校准 %04d-%02d-%02d %02d:%02d:%02d\n",
                                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour,
                                  lt.tm_min, lt.tm_sec);
                } else {
                    Serial.println("rtc: 芯片未响应，只用系统时间");
                }
                s_synced = true;
                s_syncWanted = false;
                s_state = ST_KEEP;
                s_stateSince = nowMs;
            } else if (nowMs - s_stateSince > SYNC_TIMEOUT_MS) {
                fail("SNTP 无应答");
            }
            break;
        }
        case ST_KEEP:
            if (nowMs - s_stateSince > KEEP_MS) {
                wifiOff();
                Serial.println("net: 电波已关，靠 RTC 走时");
                s_state = ST_IDLE;
            }
            break;
        case ST_FAILED:
            if (s_attempts < RETRY_MAX && (int32_t)(nowMs - s_retryAt) >= 0) startConnect();
            break;
        default:
            if (s_syncWanted) {
                s_syncWanted = false;
                s_attempts = 0;
                startConnect();
            }
            break;
    }
}

bool netTimeConfigured() { return s_configured; }
bool netTimeSynced() { return s_synced; }
bool netTimeBusy() { return s_state == ST_CONNECTING || s_state == ST_SYNCING; }

void netTimeSetCredentials(const char* ssid, const char* pass) {
    if (!ssid || !ssid[0]) {
        s_prefs.remove("ssid");
        s_prefs.remove("pass");
        s_configured = false;
        s_ssid[0] = 0;
        s_state = ST_IDLE;
        s_synced = false;
        wifiOff();
        Serial.println("net: 凭据已清除");
        return;
    }
    strncpy(s_ssid, ssid, sizeof(s_ssid) - 1);
    s_ssid[sizeof(s_ssid) - 1] = 0;
    strncpy(s_pass, pass ? pass : "", sizeof(s_pass) - 1);
    s_pass[sizeof(s_pass) - 1] = 0;
    s_prefs.putString("ssid", s_ssid);
    s_prefs.putString("pass", s_pass);
    s_configured = true;
    s_attempts = 0;
    if (WiFi.status() == WL_CONNECTED) wifiOff();
    startConnect();
}

void netTimeRequestSync() {
    if (!s_configured) return;
    if (netTimeBusy()) return;
    s_syncWanted = true;  // picked up by the next tick
}

const char* netTimeStateName() {
    switch (s_state) {
        case ST_CONNECTING: return "连接中";
        case ST_SYNCING: return "对时中";
        case ST_KEEP: return "已对时";
        case ST_FAILED: return "连接失败";
        default: return s_synced ? "已对时" : "待机";
    }
}
