// Clock: system time + validity tracking that survives software resets and deep sleep.
#include "jx_core.h"
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>
#include "esp_attr.h"
#include "jx_util.h"
#include "esp_log.h"
#include "jx_hal.h"
#include "esp_rom_sys.h"
#include "soc/reset_reasons.h"

static const char *TAG = "jx.clock";

namespace jx::clock {

static constexpr const char *kDefaultTz = "CET-1CEST,M3.5.0,M10.5.0/3";
static constexpr time_t kSane = 1735689600;  // 2025-01-01 00:00:00 UTC
static constexpr uint32_t kMagic = 0x4A58434Bu;  // "JXCK"

// Lives in RTC memory without init: kept over software reset and deep sleep, garbage after power loss.
struct RtcClock {
    uint32_t magic;
    uint32_t magic_inv;
    int64_t last_sync;
    char src[8];
    uint32_t chk;
};
static RTC_NOINIT_ATTR RtcClock s_rtc;

static char s_tz[64];
static bool s_valid;
static time_t s_last_sync;
static char s_src[8];
static bool s_h24 = true;
static uint32_t s_h24_ms;

static uint32_t chk_of(const RtcClock &r)
{
    uint32_t h = 2166136261u;
    const uint8_t *p = (const uint8_t *)&r;
    for (size_t i = 0; i < offsetof(RtcClock, chk); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool rtc_ok()
{
    return s_rtc.magic == kMagic && s_rtc.magic_inv == ~kMagic && s_rtc.chk == chk_of(s_rtc);
}

static void rtc_store(time_t t, const char *src)
{
    s_rtc.magic = kMagic;
    s_rtc.magic_inv = ~kMagic;
    s_rtc.last_sync = (int64_t)t;
    memset(s_rtc.src, 0, sizeof s_rtc.src);
    jx_cpy(s_rtc.src, sizeof s_rtc.src, src);
    s_rtc.chk = chk_of(s_rtc);
}

static void apply_tz(const char *tz)
{
    jx_cpy(s_tz, sizeof s_tz, tz);
    s_tz[sizeof s_tz - 1] = 0;
    setenv("TZ", s_tz, 1);
    tzset();
}

void init()
{
    char tz[64];
    settings::get_s("tz", tz, sizeof tz, kDefaultTz);
    apply_tz(tz[0] ? tz : kDefaultTz);

    // last sync for display (NVS) - independent of validity
    int64_t ls = 0;
    settings::get_blob("clk_sync", &ls, sizeof ls);
    s_last_sync = (time_t)ls;
    settings::get_s("clk_src", s_src, sizeof s_src, "");

    // Leaving USB drive mode resets the RTC domain on purpose (see apps/menu/main/drive_usb.cpp), which also resets
    // the RTC timer. carry_save() wrote the time just before; put it back (about a second late) on that reset only.
    struct { int64_t ms; char src[8]; } hop = {};
    if (settings::get_blob("clk_hop", &hop, sizeof hop) && hop.ms) {
        int64_t zero[2] = {0, 0};
        settings::set_blob("clk_hop", zero, sizeof hop);  // used once
        if (esp_rom_get_reset_reason(0) == RESET_REASON_SYS_RTC_WDT && hop.ms / 1000 >= kSane) {
            int64_t ms = hop.ms + 1200;  // watchdog delay + boot to here, measured roughly
            struct timeval tv = {(time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000)};
            settimeofday(&tv, nullptr);
            hop.src[sizeof hop.src - 1] = 0;
            rtc_store((time_t)s_rtc.last_sync >= kSane && rtc_ok() ? (time_t)s_rtc.last_sync : tv.tv_sec, hop.src);
        }
    }
    time_t t = time(nullptr);
    if (rtc_ok() && t >= kSane && t >= (time_t)s_rtc.last_sync) {
        s_valid = true;
        s_last_sync = (time_t)s_rtc.last_sync;
        memcpy(s_src, s_rtc.src, sizeof s_src);
        s_src[sizeof s_src - 1] = 0;
    } else {
        s_valid = false;
        memset(&s_rtc, 0, sizeof s_rtc);  // invalid until set()
    }
    ESP_LOGI(TAG, "init: valid=%d tz=%s t=%lld", (int)s_valid, s_tz, (long long)t);
}

bool valid() { return s_valid; }

time_t now() { return time(nullptr); }

struct tm local(time_t t)
{
    if (t == 0) t = time(nullptr);
    struct tm out;
    localtime_r(&t, &out);
    return out;
}

int64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

void carry_save()
{
    if (!s_valid) return;
    struct { int64_t ms; char src[8]; } hop = {};
    hop.ms = now_ms();
    memcpy(hop.src, s_src, sizeof hop.src);
    hop.src[sizeof hop.src - 1] = 0;
    settings::set_blob("clk_hop", &hop, sizeof hop);
}

void set(time_t utc_epoch, const char *source)
{
    struct timeval before;
    gettimeofday(&before, nullptr);
    struct timeval tv = {utc_epoch, 0};
    settimeofday(&tv, nullptr);
    // a running countdown keeps its remaining time when the wall clock jumps
    timer::clock_jumped(((int64_t)utc_epoch - before.tv_sec) * 1000 - before.tv_usec / 1000);
    if (!source) source = "manual";
    s_valid = utc_epoch >= kSane;
    s_last_sync = utc_epoch;
    memset(s_src, 0, sizeof s_src);
    jx_cpy(s_src, sizeof s_src, source);
    if (s_valid) rtc_store(utc_epoch, s_src);
    int64_t ls = (int64_t)utc_epoch;
    settings::set_blob("clk_sync", &ls, sizeof ls);
    settings::set_s("clk_src", s_src);
    ESP_LOGI(TAG, "set %lld from %s (valid=%d)", (long long)utc_epoch, s_src, (int)s_valid);
}

void set_tz(const char *posix_tz)
{
    if (!posix_tz || !*posix_tz) posix_tz = kDefaultTz;
    apply_tz(posix_tz);
    settings::set_s("tz", s_tz);
}

const char *tz() { return s_tz; }
time_t last_sync() { return s_last_sync; }
const char *last_sync_source() { return s_src; }

static bool h24()
{
    uint32_t ms = jx::hal::millis();
    if (!s_h24_ms || ms - s_h24_ms > 1000) {  // settings can change at any time; avoid hitting NVS every frame
        s_h24 = settings::get_i("h24", 1) != 0;
        s_h24_ms = ms ? ms : 1;
    }
    return s_h24;
}

void fmt_time(char *out, size_t cap, const struct tm &t, bool seconds)
{
    int h = t.tm_hour;
    if (!h24()) {
        h %= 12;
        if (h == 0) h = 12;
    }
    int n;
    if (h24()) n = snprintf(out, cap, "%02d:%02d", h, t.tm_min);
    else n = snprintf(out, cap, "%d:%02d", h, t.tm_min);
    if (seconds && n > 0 && (size_t)n < cap) snprintf(out + n, cap - n, ":%02d", t.tm_sec);
}

void fmt_date(char *out, size_t cap, const struct tm &t)
{
    static const char *const kDay[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    snprintf(out, cap, "%s %d %s", kDay[(unsigned)t.tm_wday % 7], t.tm_mday, kMon[(unsigned)t.tm_mon % 12]);
}

const char *ampm(const struct tm &t)
{
    if (h24()) return "";
    return t.tm_hour >= 12 ? "PM" : "AM";
}

}  // namespace jx::clock
