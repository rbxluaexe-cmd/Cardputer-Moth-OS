// Remote app: macros. A macro is a list of buttons from saved remotes with a pause after each ("TV power, wait 2 s,
// soundbar power, wait 1 s, TV input"). Record one by pressing the buttons in a remote (the pad shows REC), then
// change the pauses with LEFT / RIGHT. Stored as text in /data/remote/macro<N>.txt (internal storage, not the card):
//   line 1: the name;  then one step per line: <pause ms> TAB <button name> TAB <remote, as in My remotes>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kMacros = 8, kSteps = 24;
constexpr const char *kMDir = "/data/remote";
const uint16_t kPauses[] = {300, 500, 1000, 1500, 2000, 3000, 5000, 8000, 10000};
constexpr int kPauseN = sizeof kPauses / sizeof kPauses[0];

struct Step { uint16_t pause_ms; char button[24]; char src[96]; };
struct Macro {
    char name[24] = {};
    int n = 0;
    Step s[kSteps];
};

void path_of(int slot, char *out, size_t cap) { snprintf(out, cap, "%s/macro%d.txt", kMDir, slot); }

bool load(int slot, Macro *m)
{
    char path[48];
    path_of(slot, path, sizeof path);
    char *buf = (char *)malloc(4096);
    if (!buf) return false;
    const long n = storage::read_all(path, buf, 4095);
    if (n <= 0) { free(buf); return false; }
    buf[n] = 0;
    *m = Macro();
    char *save = nullptr;
    int line = 0;
    for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(nullptr, "\n", &save), line++) {
        const size_t len = strlen(l);
        if (len && l[len - 1] == '\r') l[len - 1] = 0;
        if (line == 0) { snprintf(m->name, sizeof m->name, "%s", l); continue; }
        char *t1 = strchr(l, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : nullptr;
        if (!t2 || m->n >= kSteps) continue;
        *t1 = *t2 = 0;
        Step &s = m->s[m->n++];
        s.pause_ms = (uint16_t)atoi(l);
        snprintf(s.button, sizeof s.button, "%s", t1 + 1);
        snprintf(s.src, sizeof s.src, "%s", t2 + 1);
    }
    free(buf);
    return m->name[0] != 0;
}

bool save(int slot, const Macro &m)
{
    if (!storage::ensure_dir(kMDir)) return false;
    char *buf = (char *)malloc(4096);
    if (!buf) return false;
    int n = snprintf(buf, 4096, "%s\n", m.name);
    for (int i = 0; i < m.n && n < 4000; i++)
        n += snprintf(buf + n, 4096 - (size_t)n, "%u\t%s\t%s\n", (unsigned)m.s[i].pause_ms, m.s[i].button, m.s[i].src);
    char path[48];
    path_of(slot, path, sizeof path);
    const bool ok = storage::write_atomic(path, buf, (size_t)n);
    free(buf);
    return ok;
}

// ---------------- running a macro ----------------
class Run : public Screen {
public:
    explicit Run(int slot) { ok_ = load(slot, &m_); power::hold("remote_m"); }
    ~Run() override { delete src_; power::release("remote_m"); release(); }
    const char *title() const override { return m_.name[0] ? m_.name : "Macro"; }
    bool animating() const override { return running(); }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        if (running()) { stopped_ = true; snprintf(msg_, sizeof msg_, "Stopped after %d of %d", i_, m_.n); invalidate(); return true; }
        if (nav_of(e) == Nav::Ok) { i_ = 0; wait_ = 0; stopped_ = false; msg_[0] = 0; invalidate(); return true; }
        if (nav_of(e) == Nav::Back) { pop(); return true; }
        return false;
    }

    void update(uint32_t dt) override
    {
        if (!running()) return;
        if (wait_ > dt) { wait_ -= dt; invalidate(); return; }
        wait_ = 0;
        if (i_ >= m_.n) { invalidate(); return; }  // the last pause is over
        const Step &s = m_.s[i_];
        if (!src_ || strcmp(src_->saved, s.src)) {  // load the step's remote (kept while the next steps use it)
            delete src_;
            char err[64];
            src_ = source_saved(s.src, err, sizeof err);
            if (!src_) { stop(err); return; }
        }
        const int b = src_->find_name(s.button);
        jx::lab::IrSignal sig;
        if (b < 0 || !src_->at(b, &sig)) {
            snprintf(msg_, sizeof msg_, "Step %d: %s has no %s", i_ + 1, src_->title, s.button);
            stopped_ = true;
            invalidate();
            return;
        }
        if (!send(sig, s.button, false, msg_, sizeof msg_)) { stopped_ = true; invalidate(); return; }
        wait_ = s.pause_ms;
        i_++;
        if (i_ >= m_.n) snprintf(msg_, sizeof msg_, "Done: %d buttons sent", m_.n);
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (!ok_ || !m_.n) {
            c.textClip(*th.f_small, a.x + 6, a.y + 30, a.w - 12, ok_ ? "This macro has no steps yet" : "Cannot read this macro",
                      th.danger, Align::Center);
        } else {
            int first = i_ > 0 ? i_ - 1 : 0;
            if (first > m_.n - 4) first = m_.n - 4 > 0 ? m_.n - 4 : 0;
            for (int k = 0; k < 4; k++) {
                const int i = first + k;
                if (i >= m_.n) break;
                const bool cur = running() && i == (wait_ ? i_ - 1 : i_);
                char b[72];
                snprintf(b, sizeof b, "%d. %s, then %.1f s", i + 1, m_.s[i].button, m_.s[i].pause_ms / 1000.0);
                c.fillRoundRect(a.x + 4, a.y + 2 + k * 17, a.w - 8, 15, th.radius, cur ? th.accent : th.surface);
                c.textClip(*th.f_small, a.x + 10, a.y + 3 + k * 17, a.w - 20, b, cur ? th.on_accent : i < i_ ? th.text_dim : th.text);
            }
            draw_progress_bar(c, Rect{(int16_t)(a.x + 6), (int16_t)(a.y + 74), (int16_t)(a.w - 12), 5},
                              (float)i_ / (float)m_.n);
        }
        if (msg_[0]) c.textClip(*th.f_small, a.x + 4, a.y + 86, a.w - 8, msg_, stopped_ ? th.danger : th.ok, Align::Center);
        static const KeyHint hr[] = {{"any key", "stop"}};
        static const KeyHint h[] = {{"ENTER", "run again"}, {"ESC", "back"}};
        if (running()) draw_key_hints(c, a, a.y + kFootY, hr, 1);
        else draw_key_hints(c, a, a.y + kFootY, h, 2);
    }

private:
    bool running() const { return ok_ && !stopped_ && m_.n > 0 && (i_ < m_.n || wait_ > 0); }
    void stop(const char *why) { stopped_ = true; snprintf(msg_, sizeof msg_, "%s", why); invalidate(); }

    Macro m_;
    Source *src_ = nullptr;
    int i_ = 0;
    uint32_t wait_ = 0;
    bool ok_ = false, stopped_ = false;
    char msg_[72] = {};
};

// ---------------- editing (and recording) a macro ----------------
class Edit : public Screen, public Recorder {
public:
    Edit(int slot, bool fresh) : slot_(slot)
    {
        if (fresh || !load(slot, &m_)) {
            m_ = Macro();
            snprintf(m_.name, sizeof m_.name, "Macro %d", slot + 1);
        }
    }
    ~Edit() override { save(slot_, m_); }
    const char *title() const override { return "Edit macro"; }

    bool add(const char *saved, const char *button) override
    {
        if (m_.n >= kSteps) return false;
        Step &s = m_.s[m_.n++];
        s.pause_ms = 1000;
        snprintf(s.button, sizeof s.button, "%s", button);
        snprintf(s.src, sizeof s.src, "%s", saved);
        sel_ = m_.n - 1;
        return true;
    }
    int count() const override { return m_.n; }

    void enter() override { save(slot_, m_); invalidate(); }  // back from recording: keep what was recorded

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        const char ch = (char)(e.ch | 0x20);
        if (e.ch && ch == 'a') { record(); return true; }
        if (e.ch && ch == 'r') { rename(); return true; }
        if (e.ch && ch == 'g') { save(slot_, m_); push(new Run(slot_)); return true; }
        if ((e.key == K_DEL || (e.ch && ch == 'd')) && sel_ < m_.n) {
            memmove(&m_.s[sel_], &m_.s[sel_ + 1], sizeof(Step) * (size_t)(m_.n - sel_ - 1));
            m_.n--;
            if (sel_ >= m_.n && sel_ > 0) sel_--;
            invalidate();
            return true;
        }
        switch (nav_rep(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Up: if (sel_ > 0) sel_--; invalidate(); return true;
            case Nav::Down: if (sel_ < m_.n - 1) sel_++; invalidate(); return true;
            case Nav::Left: pause(-1); return true;
            case Nav::Right: pause(1); return true;
            case Nav::Ok: if (!m_.n) record(); return true;
            default: return false;
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        c.textClip(*th.f_bold, a.x + 4, a.y, a.w - 60, m_.name, th.text);
        char b[96];
        snprintf(b, sizeof b, "%d/%d", m_.n, kSteps);
        c.text(*th.f_small, a.x + a.w - 4, a.y + 2, b, th.text_dim, Align::Right);
        if (!m_.n) {
            c.textBox(*th.f_small, Rect{(int16_t)(a.x + 8), (int16_t)(a.y + 22), (int16_t)(a.w - 16), 60},
                      "No steps yet. Press A, pick a saved remote and press its buttons in order: each one is sent and "
                      "added. ESC comes back here.", th.text_dim);
        } else {
            if (sel_ < top_) top_ = sel_;
            if (sel_ >= top_ + 4) top_ = sel_ - 3;
            for (int k = 0; k < 4 && top_ + k < m_.n; k++) {
                const int i = top_ + k;
                const Step &s = m_.s[i];
                char lab[48];
                saved_label(s.src, lab, sizeof lab);
                snprintf(b, sizeof b, "%d. %s  (%s)", i + 1, s.button, lab);
                const bool sel = i == sel_;
                const int y = a.y + 17 + k * 18;
                c.fillRoundRect(a.x + 4, y, a.w - 8, 16, th.radius, sel ? th.accent : th.surface);
                c.textClip(*th.f_small, a.x + 9, y + 2, a.w - 60, b, sel ? th.on_accent : th.text);
                snprintf(b, sizeof b, sel ? "< %.1f s >" : "%.1f s", s.pause_ms / 1000.0);
                c.text(*th.f_small, a.x + a.w - 9, y + 2, b, sel ? th.on_accent : th.text_dim, Align::Right);
            }
        }
        static const KeyHint h[] = {{"A", "record"}, {"G", "run"}, {"D", "delete"}, {"R", "name"}};
        draw_key_hints(c, a, a.y + kFootY, h, 4);
    }

private:
    void pause(int d)
    {
        if (sel_ >= m_.n) return;
        uint16_t &p = m_.s[sel_].pause_ms;
        int i = 0;
        while (i < kPauseN - 1 && kPauses[i] < p) i++;
        i += d;
        if (i < 0) i = 0;
        if (i >= kPauseN) i = kPauseN - 1;
        p = kPauses[i];
        invalidate();
    }

    void record()
    {
        // pick one of My remotes; its pad records into this macro
        ListScreen *l = new ListScreen("Record from", kSaved + 1);
        nsv_ = 0;
        for (int i = 0; i < kSaved; i++) {
            char s[96];
            if (!saved_get(i, s, sizeof s)) continue;
            snprintf(sv_[nsv_], sizeof sv_[0], "%s", s);
            saved_label(s, svl_[nsv_], sizeof svl_[0]);
            l->add(svl_[nsv_], ItemKind::Submenu, IconId::Infrared);
            nsv_++;
        }
        if (!nsv_) {
            delete l;
            toast("Save a remote first: open one and press S", 2500);
            return;
        }
        l->set_callbacks(this, [](void *ctx, int i) {
            Edit *e = (Edit *)ctx;
            char err[64];
            Source *s = source_saved(e->sv_[i], err, sizeof err);
            if (!s) { toast(err); return; }
            replace(make_pad(s, e), Transition::Slide);  // the list goes away: ESC in the pad comes back to the macro
        });
        push(l);
    }

    void rename()
    {
        push(new TextInputScreen("Macro name", m_.name, sizeof m_.name - 1,
                                 [](void *ctx, const char *t) {
                                     Edit *e = (Edit *)ctx;
                                     if (t[0]) snprintf(e->m_.name, sizeof e->m_.name, "%s", t);
                                     save(e->slot_, e->m_);
                                     e->invalidate();
                                 },
                                 nullptr, this));
    }

    int slot_, sel_ = 0, top_ = 0, nsv_ = 0;
    Macro m_;
    char sv_[kSaved][96], svl_[kSaved][44];
};

// ---------------- the list ----------------
class List : public ListScreen {
public:
    List() : ListScreen("Macros", kMacros + 1) {}
    void enter() override
    {
        const int keep = selected();
        clear();
        n_ = 0;
        free_ = -1;
        Macro *m = new Macro();
        for (int i = 0; i < kMacros; i++) {
            if (load(i, m)) {
                slot_[n_] = i;
                snprintf(name_[n_], sizeof name_[0], "%s", m->name);
                char v[16];
                snprintf(v, sizeof v, m->n == 1 ? "1 step" : "%d steps", m->n);
                add(name_[n_], ItemKind::Submenu, IconId::Timer, v);
                n_++;
            } else if (free_ < 0) free_ = i;
        }
        delete m;
        add(free_ >= 0 ? "New macro" : "All 8 macros used", ItemKind::Action, IconId::Plus);
        set_callbacks(this, [](void *ctx, int i) {
            List *l = (List *)ctx;
            if (i < l->n_) push(new Run(l->slot_[i]));
            else if (l->free_ >= 0) push(new Edit(l->free_, true));
        });
        if (keep < count()) set_selected(keep);
    }
    bool key(const KeyEvent &e) override
    {
        const char ch = (char)(e.ch | 0x20);
        if ((e.flags & KF_DOWN) && e.ch && selected() < n_) {
            if (ch == 'e') { push(new Edit(slot_[selected()], false)); return true; }
            if (ch == 'd' || e.key == K_DEL) {
                static const char *const btn[] = {"Delete", "Keep"};
                push(new DialogScreen("Delete macro?", name_[selected()], btn, 2,
                                      [](void *ctx, int choice) {
                                          List *l = (List *)ctx;
                                          if (choice != 0) return;
                                          char p[48];
                                          path_of(l->slot_[l->selected()], p, sizeof p);
                                          storage::remove(p);  // our own file in /data, never the card
                                          l->enter();
                                      },
                                      this, 1));
                return true;
            }
        }
        return ListScreen::key(e);
    }
private:
    int n_ = 0, free_ = -1, slot_[kMacros];
    char name_[kMacros][24];
};

}  // namespace

Screen *make_macros() { return new List(); }

}  // namespace studio::remote
