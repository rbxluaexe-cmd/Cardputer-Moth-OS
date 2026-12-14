// Alarms: NVS-backed slots + RTC-kept fired/snooze state. Scheduling math lives in alarm_logic.cpp.
#include "jx_core.h"
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "alarm_logic.h"

static const char *TAG = "jx.alarms";

namespace jx::alarms {

static_assert(kMax == alarm_logic::kMax, "slot count mismatch");

static constexpr uint8_t kBlobVersion = 1;
static constexpr uint32_t kRtcMagic = 0x4A58414Cu;  // "JXAL"

static Alarm s_a[kMax];
static bool s_loaded;

// Kept over software reset and deep sleep (garbage after power loss -> magic check).
struct RtcState {
    uint32_t magic;
    alarm_logic::State st;
    uint32_t chk;
};
static RTC_NOINIT_ATTR RtcState s_rtc;

static uint32_t chk_of(const RtcState &r)
{
    uint32_t h = 2166136261u;
    const uint8_t *p = (const uint8_t *)&r;
    for (size_t i = 0; i < offsetof(RtcState, chk); i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static void rtc_seal() { s_rtc.magic = kRtcMagic; s_rtc.chk = chk_of(s_rtc); }

static void specs(alarm_logic::Spec *out)
{
    for (int i = 0; i < kMax; i++)
        out[i] = {s_a[i].used, s_a[i].enabled, s_a[i].hour, s_a[i].minute, (uint8_t)(s_a[i].days & 0x7F)};
}

// One buffer for load and save (each a static of its own cost 769 B of RAM twice). Both run on the UI task or under
// the console's frame lock, never at the same time.
static uint8_t s_blob[1 + sizeof(s_a)];

static void save()
{
    uint8_t *blob = s_blob;
    blob[0] = kBlobVersion;
    memcpy(blob + 1, s_a, sizeof s_a);
    settings::set_blob("alarms", blob, sizeof s_blob);
}

static void sanitize(Alarm &a)
{
    if (a.hour > 23) a.hour = 23;
    if (a.minute > 59) a.minute = 59;
    a.days &= 0x7F;
    if (a.volume > 100) a.volume = 100;
    a.label[sizeof a.label - 1] = 0;
    a.ringtone[sizeof a.ringtone - 1] = 0;
    if (!a.ringtone[0]) strcpy(a.ringtone, "built-in:dawn");
    a.used = 1;
}

void init()
{
    memset(s_a, 0, sizeof s_a);
    uint8_t *blob = s_blob;
    if (settings::get_blob("alarms", blob, sizeof s_blob) && blob[0] == kBlobVersion) {
        memcpy(s_a, blob + 1, sizeof s_a);
        for (auto &a : s_a)
            if (a.used) sanitize(a);
    }
    if (s_rtc.magic != kRtcMagic || s_rtc.chk != chk_of(s_rtc)) {
        memset(&s_rtc, 0, sizeof s_rtc);
        s_rtc.st.snooze_slot = -1;
        rtc_seal();
    }
    s_loaded = true;
    ESP_LOGI(TAG, "loaded %d alarm(s)", count());
}

int count()
{
    int n = 0;
    for (auto &a : s_a) n += a.used ? 1 : 0;
    return n;
}

Alarm get(int slot)
{
    if (slot < 0 || slot >= kMax) return Alarm{};
    return s_a[slot];
}

static void consume(int slot)
{
    if (!clock::valid()) { s_rtc.st.fired[slot] = 0; return; }
    alarm_logic::Spec sp[kMax];
    specs(sp);
    alarm_logic::consume_past(sp, s_rtc.st, slot, clock::now());
}

int add(const Alarm &in)
{
    for (int i = 0; i < kMax; i++) {
        if (s_a[i].used) continue;
        s_a[i] = in;
        sanitize(s_a[i]);
        consume(i);
        rtc_seal();
        save();
        return i;
    }
    return -1;
}

void update(int slot, const Alarm &in)
{
    if (slot < 0 || slot >= kMax || !s_a[slot].used) return;
    s_a[slot] = in;
    sanitize(s_a[slot]);
    consume(slot);  // an edit for "right now" must not ring immediately
    rtc_seal();
    save();
}

void remove(int slot)
{
    if (slot < 0 || slot >= kMax) return;
    memset(&s_a[slot], 0, sizeof(Alarm));
    s_rtc.st.fired[slot] = 0;
    if (s_rtc.st.snooze_slot == slot) s_rtc.st.snooze_at = 0;
    rtc_seal();
    save();
}

time_t next(int *slot_out)
{
    if (slot_out) *slot_out = -1;
    if (!clock::valid()) return 0;
    alarm_logic::Spec sp[kMax];
    specs(sp);
    return alarm_logic::next(sp, kMax, s_rtc.st, clock::now(), slot_out);
}

int due(time_t now)
{
    if (!clock::valid()) return -1;
    alarm_logic::Spec sp[kMax];
    specs(sp);
    int r = alarm_logic::due(sp, kMax, s_rtc.st, now);
    rtc_seal();
    return r;
}

void ring_started(int slot)
{
    alarm_logic::Spec sp[kMax];
    specs(sp);
    bool oneshot = alarm_logic::mark_fired(sp, kMax, s_rtc.st, slot, clock::now());
    rtc_seal();
    if (oneshot && slot >= 0 && slot < kMax) {
        s_a[slot].enabled = 0;  // stays listed, can be re-armed
        save();
    }
}

void snooze(int slot)
{
    if (slot < 0 || slot >= kMax || !s_a[slot].used || !s_a[slot].snooze_min) return;
    alarm_logic::set_snooze(s_rtc.st, slot, clock::now(), s_a[slot].snooze_min);
    rtc_seal();
}

void dismiss(int slot)
{
    (void)slot;
    s_rtc.st.snooze_at = 0;
    s_rtc.st.snooze_slot = -1;
    rtc_seal();
}

}  // namespace jx::alarms
