// Alarms: list of up to 8 alarms with on/off switches, and an editor (time, repeat days, label,
// ringtone with live preview, snooze, volume, fade-in). Back from the editor saves.
#include "jx_sysapps.h"
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include "jx_widgets.h"
#include "jx_core.h"
#include "jx_hal.h"

namespace jx::sysapps {
using namespace jx::ui;

namespace {

bool s_changed;  // an editor saved: lists rebuild on their next update

void days_text(uint8_t d, char *out, size_t cap)
{
    static const char *const k[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    d &= 0x7F;
    if (!d) { snprintf(out, cap, "Once"); return; }
    if (d == 0x7F) { snprintf(out, cap, "Every day"); return; }
    if (d == 0x1F) { snprintf(out, cap, "Weekdays"); return; }
    if (d == 0x60) { snprintf(out, cap, "Weekend"); return; }
    out[0] = 0;
    size_t n = 0;
    int cnt = 0;
    for (int i = 0; i < 7; i++) cnt += (d >> i) & 1;
    for (int i = 0; i < 7 && n + 4 < cap; i++) {
        if (!((d >> i) & 1)) continue;
        // three or more days: initials only, so it fits in a value column
        n += snprintf(out + n, cap - n, cnt > 2 ? "%s%.2s" : "%s%s", n ? " " : "", k[i]);
    }
}

void time_text(int h, int m, char *out, size_t cap)
{
    struct tm t = {};
    t.tm_hour = h;
    t.tm_min = m;
    char hm[8];
    clock::fmt_time(hm, sizeof hm, t);
    const char *ap = clock::ampm(t);
    snprintf(out, cap, ap[0] ? "%s %s" : "%s", hm, ap);
}

// ---------------------------------------------------------------- ringtone picker
class RingtonePicker : public ListScreen {
public:
    using Pick = void (*)(void *ctx, const char *ringtone);
    RingtonePicker(const char *current, Pick pick, void *ctx) : ListScreen("Ringtone", kMaxItems), pick_(pick), ctx_(ctx)
    {
        const char *names[16];
        int nb = sound::builtins(names, 16);
        for (int i = 0; i < nb && n_ < kMaxItems; i++) {
            snprintf(paths_[n_], sizeof paths_[n_], "built-in:%s", names[i]);
            sound::display_name(paths_[n_], labels_[n_], sizeof labels_[n_]);
            add(labels_[n_], ItemKind::Action, IconId::Music);
            n_++;
        }
        // Files the PC app put on the card: /sd/janus/ringtones/*.jrt|.wav|.mp3
        if (hal::sd_mount() == hal::SdState::Mounted) {
            if (DIR *d = opendir("/sd/janus/ringtones")) {
                while (struct dirent *e = readdir(d)) {
                    if (n_ >= kMaxItems) break;
                    const char *dot = strrchr(e->d_name, '.');
                    if (!dot || (strcasecmp(dot, ".jrt") && strcasecmp(dot, ".wav") && strcasecmp(dot, ".mp3"))) continue;
                    if (snprintf(paths_[n_], sizeof paths_[n_], "/sd/janus/ringtones/%s", e->d_name) >= (int)sizeof paths_[n_]) continue;
                    sound::display_name(paths_[n_], labels_[n_], sizeof labels_[n_]);
                    add(labels_[n_], ItemKind::Action, IconId::Files);
                    n_++;
                }
                closedir(d);
            }
        }
        for (int i = 0; i < n_; i++)
            if (current && !strcmp(current, paths_[i])) set_selected(i);
        set_callbacks(this, [](void *c, int i) {
            auto *self = (RingtonePicker *)c;
            Pick p = self->pick_;
            void *ctx = self->ctx_;
            char chosen[64];
            snprintf(chosen, sizeof chosen, "%s", self->paths_[i]);
            sound::stop();
            ui::pop();
            p(ctx, chosen);
        });
    }
    void enter() override { preview(); }
    void leave() override { sound::stop(); }
    bool key(const KeyEvent &e) override
    {
        int before = selected();
        bool r = ListScreen::key(e);
        if (selected() != before) preview();  // hear each ringtone as you move over it
        return r;
    }

private:
    void preview()
    {
        int i = selected();
        if (i >= 0 && i < n_) sound::play(paths_[i], false, 0);
    }
    static constexpr int kMaxItems = 24;
    char paths_[kMaxItems][64];
    char labels_[kMaxItems][24];
    int n_ = 0;
    Pick pick_;
    void *ctx_;
};

// ---------------------------------------------------------------- alarm editor
class AlarmEditor : public ListScreen {
public:
    AlarmEditor(int slot) : ListScreen(slot < 0 ? "New alarm" : "Edit alarm", 12), slot_(slot)
    {
        if (slot >= 0) a_ = alarms::get(slot);
        else {
            memset(&a_, 0, sizeof a_);
            a_.used = a_.enabled = 1;
            a_.hour = 7;
            a_.minute = 0;
            a_.days = 0x1F;
            a_.snooze_min = 5;
            a_.ramp = 1;
            strcpy(a_.ringtone, "built-in:dawn");
        }
        i_time_ = add_value("Time", "", IconId::Clock);
        i_days_ = add_value("Repeat", "", IconId::Timetable);
        i_label_ = add_value("Label", "", IconId::Edit);
        i_tone_ = add_value("Ringtone", "", IconId::Music);
        i_snooze_ = add_value("Snooze", "", IconId::Sleep);
        i_vol_ = add_value("Volume", "", IconId::Media);
        i_ramp_ = add_toggle("Fade in", a_.ramp, IconId::Sun);
        i_on_ = add_toggle("Enabled", a_.enabled, IconId::Check);
        if (slot >= 0) i_del_ = add("Delete alarm", ItemKind::Action, IconId::Trash);
        refresh();
        dirty_ = slot < 0;  // a new alarm is created when you leave; an untouched one is left alone
        set_callbacks(this, on_select, on_toggle, on_adjust);
    }
    // Leaving the editor in any way (Back, or G0 straight home) keeps the changes.
    ~AlarmEditor() override { save(); }

private:
    void refresh()
    {
        dirty_ = true;
        char b[32];
        time_text(a_.hour, a_.minute, b, sizeof b);
        set_value(i_time_, b);
        days_text(a_.days, b, sizeof b);
        set_value(i_days_, b);
        set_value(i_label_, a_.label[0] ? a_.label : "None");
        sound::display_name(a_.ringtone, b, sizeof b);
        set_value(i_tone_, b);
        if (a_.snooze_min) snprintf(b, sizeof b, "%u min", a_.snooze_min);
        else snprintf(b, sizeof b, "Off");
        set_value(i_snooze_, b);
        if (a_.volume) snprintf(b, sizeof b, "%u%%", a_.volume);
        else snprintf(b, sizeof b, "System");
        set_value(i_vol_, b);
    }
    void save()
    {
        if (deleted_ || !dirty_) return;
        a_.used = 1;
        if (slot_ < 0) {
            slot_ = alarms::add(a_);
            if (slot_ < 0) { ui::toast("All 8 alarm slots are used"); return; }
        } else {
            alarms::update(slot_, a_);
        }
        dirty_ = false;
        s_changed = true;
        char hm[16], m[48];
        time_text(a_.hour, a_.minute, hm, sizeof hm);
        snprintf(m, sizeof m, a_.enabled ? "Alarm set for %s" : "Saved (off)", hm);
        ui::toast(m);
    }
    static void on_select(void *c, int i)
    {
        auto *s = (AlarmEditor *)c;
        if (i == s->i_time_) {
            ui::push(new TimePickerScreen("Alarm time", s->a_.hour, s->a_.minute,
                                          [](void *c, int h, int m) {
                                              auto *s = (AlarmEditor *)c;
                                              s->a_.hour = (uint8_t)h;
                                              s->a_.minute = (uint8_t)m;
                                              s->refresh();
                                          },
                                          nullptr, s));
        } else if (i == s->i_days_) {
            ui::push(new DaysPickerScreen("Repeat on", s->a_.days,
                                          [](void *c, uint8_t m) {
                                              auto *s = (AlarmEditor *)c;
                                              s->a_.days = m;
                                              s->refresh();
                                          },
                                          nullptr, s));
        } else if (i == s->i_label_) {
            ui::push(new TextInputScreen("Alarm label", s->a_.label, sizeof s->a_.label - 1,
                                         [](void *c, const char *t) {
                                             auto *s = (AlarmEditor *)c;
                                             strncpy(s->a_.label, t, sizeof s->a_.label - 1);
                                             s->a_.label[sizeof s->a_.label - 1] = 0;
                                             s->refresh();
                                         },
                                         nullptr, s, false, "e.g. School"));
        } else if (i == s->i_tone_) {
            ui::push(new RingtonePicker(s->a_.ringtone,
                                        [](void *c, const char *rt) {
                                            auto *s = (AlarmEditor *)c;
                                            strncpy(s->a_.ringtone, rt, sizeof s->a_.ringtone - 1);
                                            s->refresh();
                                        },
                                        s));
        } else if (i == s->i_snooze_) {
            ui::push(new NumberPickerScreen("Snooze", s->a_.snooze_min, 0, 30, 1, " min",
                                            [](void *c, int v) {
                                                auto *s = (AlarmEditor *)c;
                                                s->a_.snooze_min = (uint8_t)v;
                                                s->refresh();
                                            },
                                            nullptr, s));
        } else if (i == s->i_vol_) {
            ui::push(new NumberPickerScreen("Alarm volume", s->a_.volume, 0, 100, 5, "%",
                                            [](void *c, int v) {
                                                auto *s = (AlarmEditor *)c;
                                                s->a_.volume = (uint8_t)v;
                                                s->refresh();
                                            },
                                            nullptr, s));
        } else if (i == s->i_del_ && s->i_del_ >= 0) {
            static const char *const b[] = {"Cancel", "Delete"};
            ui::push(new DialogScreen("Delete alarm?", "This alarm will be removed.", b, 2,
                                      [](void *c, int ch) {
                                          if (ch != 1) return;
                                          auto *s = (AlarmEditor *)c;
                                          alarms::remove(s->slot_);
                                          s->deleted_ = true;
                                          s_changed = true;
                                          ui::pop();
                                          ui::toast("Alarm deleted");
                                      },
                                      s, 0));
        }
    }
    static void on_toggle(void *c, int i, bool on)
    {
        auto *s = (AlarmEditor *)c;
        if (i == s->i_ramp_) s->a_.ramp = on;
        if (i == s->i_on_) s->a_.enabled = on;
        s->dirty_ = true;
    }
    static void on_adjust(void *c, int i, int dir)
    {
        auto *s = (AlarmEditor *)c;
        if (i == s->i_snooze_) {
            int v = s->a_.snooze_min + dir;
            s->a_.snooze_min = (uint8_t)(v < 0 ? 0 : v > 30 ? 30 : v);
        } else if (i == s->i_vol_) {
            int v = s->a_.volume + dir * 10;
            s->a_.volume = (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v);
        } else if (i == s->i_time_) {
            int t = (s->a_.hour * 60 + s->a_.minute + dir * 5 + 1440) % 1440;
            s->a_.hour = (uint8_t)(t / 60);
            s->a_.minute = (uint8_t)(t % 60);
        }
        s->refresh();
    }

    int slot_;
    alarms::Alarm a_;
    bool deleted_ = false, dirty_ = false;
    int i_time_, i_days_, i_label_, i_tone_, i_snooze_, i_vol_, i_ramp_, i_on_, i_del_ = -1;
};

// ---------------------------------------------------------------- alarm list
class AlarmList : public ListScreen {
public:
    AlarmList() : ListScreen("Alarms", alarms::kMax + 1)
    {
        set_callbacks(this, on_select, on_toggle);
    }
    void enter() override { rebuild(); }
    void update(uint32_t dt) override
    {
        ListScreen::update(dt);
        if (s_changed) { s_changed = false; rebuild(); }
    }

private:
    void rebuild()
    {
        int keep = selected();
        clear();
        n_ = 0;
        for (int s = 0; s < alarms::kMax; s++) {
            alarms::Alarm a = alarms::get(s);
            if (!a.used) continue;
            char t[16], d[24];
            time_text(a.hour, a.minute, t, sizeof t);
            days_text(a.days, d, sizeof d);
            if (a.label[0]) snprintf(labels_[n_], sizeof labels_[n_], "%.15s  %.23s", t, a.label);
            else snprintf(labels_[n_], sizeof labels_[n_], "%.15s  %.23s", t, d);
            slots_[n_] = s;
            add_toggle(labels_[n_], a.enabled, IconId::Alarm);
            n_++;
        }
        add(alarms::count() < alarms::kMax ? "New alarm" : "All 8 slots used", ItemKind::Action, IconId::Plus);
        if (!clock::valid()) ui::toast("Clock not set: alarms wait until it is");
        set_selected(keep < count() ? keep : count() - 1);
    }
    static void on_select(void *c, int i)
    {
        auto *s = (AlarmList *)c;
        if (i < s->n_) ui::push(new AlarmEditor(s->slots_[i]));
        else if (alarms::count() < alarms::kMax) ui::push(new AlarmEditor(-1));
    }
    static void on_toggle(void *c, int i, bool on)
    {
        auto *s = (AlarmList *)c;
        if (i >= s->n_) return;
        alarms::Alarm a = alarms::get(s->slots_[i]);
        a.enabled = on;
        alarms::update(s->slots_[i], a);
        sound::blip(sound::Blip::Toggle);
    }
    char labels_[alarms::kMax][44];
    int slots_[alarms::kMax];
    int n_ = 0;
};

}  // namespace

Screen *make_alarms() { return new AlarmList(); }

}  // namespace jx::sysapps
