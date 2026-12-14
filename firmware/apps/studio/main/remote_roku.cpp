// Remote app: Roku over Wi-Fi (Roku External Control Protocol: plain HTTP on port 8060, no pairing). Finds Rokus
// (and Roku TVs) with SSDP, then sends keys as POST /keypress/<Key>; T types text into a search box (Lit_ keys).
// Newer Roku OS needs Settings > System > Advanced system settings > Control by mobile apps > Network access on.
// Wi-Fi is started when the finder opens and stopped when it closes (about 50 KB of RAM while on); Bluetooth is
// stopped first (they never run together).
#include <atomic>
#include <ctype.h>
#include <mutex>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "jx_net.h"
#include "lab_common.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;
namespace irdb = jx::lab::irdb;
namespace net = jx::lab::net;

namespace {

constexpr int kMaxRoku = 8;
constexpr uint16_t kPort = 8060;

struct Roku { char ip[16]; uint16_t port; char name[40]; };

// ---------------- the search, on a worker (it may outlive the screen: whoever finishes last frees it) ----------------
struct FindJob {
    std::atomic<int> st{0};  // 0 idle, 1 running, 2 done, 3 screen gone
    const char *err = nullptr;
    int n = 0;
    Roku r[kMaxRoku];
};

void name_of(Roku &r)
{
    char xml[1024], v[40];
    r.name[0] = 0;
    if (net::http_request("GET", r.ip, r.port, "/query/device-info", xml, sizeof xml, 1500) != 200) return;
    if (net::xml_text(xml, "user-device-name", v, sizeof v) && v[0]) snprintf(r.name, sizeof r.name, "%s", v);
    else if (net::xml_text(xml, "friendly-device-name", v, sizeof v) && v[0]) snprintf(r.name, sizeof r.name, "%s", v);
    else if (net::xml_text(xml, "model-name", v, sizeof v)) snprintf(r.name, sizeof r.name, "%s", v);
}

void find_fn(void *p)
{
    FindJob *j = (FindJob *)p;
    j->err = nullptr;
    j->n = 0;
    jx::lab::ble_stop();
    if (wifi::start() != ESP_OK) j->err = "Wi-Fi could not start (memory)";
    else if (wifi::state() != wifi::State::Connected && wifi::connect_saved(12000) != ESP_OK)
        j->err = "No Wi-Fi: connect in Settings > Wi-Fi first";
    else {
        net::Found f[kMaxRoku];
        const int n = net::ssdp_search("roku:ecp", 3000, f, kMaxRoku);
        if (n < 0) j->err = "Network error";
        for (int i = 0; i < n && i < kMaxRoku; i++) {
            Roku &r = j->r[j->n++];
            memcpy(r.ip, f[i].ip, sizeof r.ip);
            r.port = f[i].port;
            name_of(r);
        }
    }
    int exp = 1;
    if (!j->st.compare_exchange_strong(exp, 2)) {  // the finder is gone
        wifi::stop();
        delete j;
    }
}

// ---------------- the Roku remote: a small queue of requests, sent by a worker loop ----------------
struct Sender {
    std::mutex mu;
    char q[16][48];
    int head = 0, tail = 0;
    char ip[16];
    std::atomic<int> last{0}, sent{0};  // last HTTP status (-1 = no answer), requests done
};

void send_step(void *p)
{
    Sender *s = (Sender *)p;
    char path[48];
    {
        std::lock_guard<std::mutex> g(s->mu);
        if (s->head == s->tail) path[0] = 0;
        else {
            memcpy(path, s->q[s->tail], sizeof path);
            s->tail = (s->tail + 1) % 16;
        }
    }
    if (!path[0]) { studio::lab::sleep_ms(10); return; }
    s->last.store(net::http_request("POST", s->ip, kPort, path, nullptr, 0, 1500));
    s->sent.fetch_add(1);
}

int hot(char ch)
{
    switch (tolower((unsigned char)ch)) {
        case 'p': return irdb::Power;
        case 'm': return irdb::Mute;
        case '=': case '+': return irdb::VolUp;
        case '-': case '_': return irdb::VolDn;
        case ']': return irdb::ChUp;
        case '[': return irdb::ChDn;
        case 'h': return irdb::Home;
        case 'b': return irdb::Back;
        case 'i': return irdb::Info;
        case ' ': return irdb::Play;
        default: return -1;
    }
}

const uint16_t kGrid[18] = {irdb::Power, irdb::Home, irdb::Up, irdb::Back, irdb::VolUp, irdb::ChUp,
                            irdb::Mute, irdb::Left, irdb::Ok, irdb::Right, irdb::VolDn, irdb::ChDn,
                            irdb::Rewind, irdb::Play, irdb::Down, irdb::FastFwd, irdb::Prev, irdb::Info};
const char *label(int k)
{
    switch (k) {
        case irdb::Play: return "Play/Pause";
        case irdb::Prev: return "Replay";
        case irdb::Info: return "Options";
        default: return irdb::key_name(k);
    }
}

class RokuPad : public Screen {
public:
    explicit RokuPad(const Roku &r) : r_(r)
    {
        snprintf(s_.ip, sizeof s_.ip, "%s", r.ip);
        loop_ = studio::lab::loop_start(send_step, &s_, "roku", 4096);
        msg_[0] = 0;
        settings::set_s("rk_ip", r.ip);
        settings::set_s("rk_name", r.name);
    }
    ~RokuPad() override { studio::lab::loop_stop(loop_); }
    const char *title() const override { return "Roku"; }
    bool animating() const override { return flash_ > 0; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const bool down = e.flags & KF_DOWN, rep = (e.flags & KF_REPEAT) && !down;
        if (!down && !rep) return false;
        if (tvnav_) {
            if (e.key == K_ESC || e.key == '`') { if (down) { tvnav_ = false; msg_[0] = 0; } return true; }
            int k = -1;
            switch (e.key) {
                case K_UP: case ';': k = irdb::Up; break;
                case K_DOWN: case '.': k = irdb::Down; break;
                case K_LEFT: case ',': k = irdb::Left; break;
                case K_RIGHT: case '/': k = irdb::Right; break;
                case K_ENTER: k = irdb::Ok; break;
                case K_BACKSPACE: k = irdb::Back; break;
                default: break;
            }
            if (k >= 0) { press(k); return true; }
        }
        if (e.ch && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) {
            const char ch = (char)tolower((unsigned char)e.ch);
            if (down && ch == 'n') { tvnav_ = !tvnav_; snprintf(msg_, sizeof msg_, tvnav_ ? "Arrows to the Roku (ESC to stop)" : "Arrows off"); return true; }
            if (down && ch == 't') { type(); return true; }
            const int k = hot(e.ch);
            if (k >= 0) { press(k); return true; }
        }
        if (e.key == K_ENTER && rep) { press(kGrid[cell_]); return true; }
        switch (nav_rep(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Up: if (cell_ >= 6) cell_ -= 6; invalidate(); return true;
            case Nav::Down: if (cell_ < 12) cell_ += 6; invalidate(); return true;
            case Nav::Left: if (cell_ % 6) cell_--; invalidate(); return true;
            case Nav::Right: if (cell_ % 6 < 5) cell_++; invalidate(); return true;
            case Nav::Ok: press(kGrid[cell_]); return true;
            default: return rep;
        }
    }

    void update(uint32_t dt) override
    {
        if (flash_ > 0) { flash_ -= (int)dt; invalidate(); }
        const int done = s_.sent.load();
        if (done != seen_) {
            seen_ = done;
            const int st = s_.last.load();
            err_ = st < 200 || st >= 300;
            if (err_) snprintf(msg_, sizeof msg_, st < 0 ? "No answer: is \"Control by mobile apps\" on?" : "Roku said %d", st);
            invalidate();
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        c.textClip(*th.f_bold, a.x + 4, a.y, a.w - 90, r_.name[0] ? r_.name : "Roku", th.text);
        c.text(*th.f_small, a.x + a.w - 4, a.y + 2, r_.ip, th.text_dim, Align::Right);
        const int cw = 38, ch = 22, gx = a.x + (a.w - (6 * cw + 5 * 2)) / 2;
        for (int i = 0; i < 18; i++) {
            const int x = gx + (i % 6) * (cw + 2), y = a.y + 17 + (i / 6) * (ch + 2);
            const bool sel = i == cell_ && !tvnav_;
            cell(c, x, y, cw, ch, label(kGrid[i]), sel, sel && flash_ > 0, false);
        }
        const int my = a.y + 90;
        if (msg_[0]) c.textClip(*th.f_small, a.x + 4, my, a.w - 8, msg_, err_ ? th.danger : th.ok, Align::Center);
        else c.textClip(*th.f_small, a.x + 4, my, a.w - 8, "N: arrows to the Roku   P M = - [ ] H B", th.text_dim, Align::Center);
        static const KeyHint h[] = {{"ENTER", "send"}, {"T", "type text"}, {"ESC", "back"}};
        static const KeyHint hn[] = {{"arrows", "to Roku"}, {"ENTER", "OK"}, {"ESC", "stop"}};
        draw_key_hints(c, a, a.y + kFootY, tvnav_ ? hn : h, 3);
    }

private:
    bool queue(const char *path)
    {
        std::lock_guard<std::mutex> g(s_.mu);
        const int nx = (s_.head + 1) % 16;
        if (nx == s_.tail) return false;  // full: drop (keys held faster than the network)
        snprintf(s_.q[s_.head], sizeof s_.q[0], "%s", path);
        s_.head = nx;
        return true;
    }

    void press(int k)
    {
        const char *n = jx::lab::roku::ecp_key(k);
        if (!n) return;
        char path[48];
        snprintf(path, sizeof path, "/keypress/%s", n);
        if (queue(path)) {
            for (int i = 0; i < 18; i++)
                if (kGrid[i] == k && !tvnav_) cell_ = i;
            snprintf(msg_, sizeof msg_, "Sent %s", n);
            err_ = false;
            flash_ = 160;
        }
        invalidate();
    }

    void type()
    {
        push(new TextInputScreen("Text for the Roku search box", "", 40,
                                 [](void *ctx, const char *t) {
                                     RokuPad *p = (RokuPad *)ctx;
                                     int n = 0;
                                     char path[48];
                                     for (const char *s = t; *s;) {
                                         const int l = jx::lab::roku::lit_path(s, path, sizeof path);
                                         if (!l) break;
                                         s += l;
                                         if (p->queue(path)) n++;
                                     }
                                     snprintf(p->msg_, sizeof p->msg_, "Typing %d characters", n);
                                     p->err_ = false;
                                     p->invalidate();
                                 },
                                 nullptr, this));
    }

    Roku r_;
    Sender s_;
    studio::lab::Loop *loop_ = nullptr;
    int cell_ = 8, flash_ = 0, seen_ = 0;
    bool err_ = false, tvnav_ = false;
    char msg_[64];
};

// ---------------- the finder ----------------
class Find : public Screen {
public:
    Find()
    {
        job_ = new FindJob();
        last_.port = kPort;
        start();
    }
    ~Find() override
    {
        int exp = 1;
        if (!job_->st.compare_exchange_strong(exp, 3)) {  // not searching: Wi-Fi off and free now
            wifi::stop();
            delete job_;
        }
    }
    const char *title() const override { return "Roku (Wi-Fi)"; }
    void enter() override  // back from a Roku: it is now the last used one
    {
        settings::get_s("rk_ip", last_.ip, sizeof last_.ip, "");
        settings::get_s("rk_name", last_.name, sizeof last_.name, "");
        invalidate();
    }
    bool animating() const override { return job_->st.load() == 1; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        if (!(e.flags & KF_DOWN)) return (e.flags & KF_REPEAT) != 0;
        const int rows = n_ + 2;  // found Rokus, last used, "type an IP"
        if (tolower((unsigned char)e.ch) == 'r') { start(); return true; }
        switch (nav_of(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Up: if (sel_ > 0) sel_--; invalidate(); return true;
            case Nav::Down: if (sel_ < rows - 1) sel_++; invalidate(); return true;
            case Nav::Ok: open(sel_); return true;
            default: return false;
        }
    }

    void update(uint32_t dt) override
    {
        t_ += dt;
        if (job_->st.load() == 2) {
            n_ = job_->n;
            memcpy(found_, job_->r, sizeof found_);
            err_ = job_->err;
            job_->st.store(0);
            invalidate();
        }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool busy = job_->st.load() == 1;
        int y = a.y + 2;
        if (busy) {
            draw_spinner(c, (float)(a.x + 14), (float)(y + 7), 5, (float)t_ / 1000.0f);
            c.text(*th.f_small, a.x + 26, y + 1, "Connecting and looking for Rokus...", th.text_dim);
        } else if (err_) {
            c.textClip(*th.f_small, a.x + 6, y + 1, a.w - 12, err_, th.danger);
        } else {
            char b[48];
            snprintf(b, sizeof b, n_ ? "%d found on this network" : "No Roku answered (R: search again)", n_);
            c.textClip(*th.f_small, a.x + 6, y + 1, a.w - 12, b, n_ ? th.ok : th.text_dim);
        }
        y += 17;
        for (int i = 0; i < n_ + 2 && i < 5; i++) {
            const bool s = i == sel_;
            char b[64];
            if (i < n_) snprintf(b, sizeof b, "%s  %s", found_[i].name[0] ? found_[i].name : "Roku", found_[i].ip);
            else if (i == n_) snprintf(b, sizeof b, last_.ip[0] ? "Last used: %s %s" : "Last used: none", last_.name, last_.ip);
            else snprintf(b, sizeof b, "Type an IP address");
            c.fillRoundRect(a.x + 4, y, a.w - 8, 16, th.radius, s ? th.accent : th.surface);
            c.textClip(*th.f_small, a.x + 10, y + 2, a.w - 20, b, s ? th.on_accent : th.text);
            y += 18;
        }
        static const KeyHint h[] = {{"ENTER", "open"}, {"R", "search"}, {"ESC", "back"}};
        draw_key_hints(c, a, a.y + kFootY, h, 3);
    }

private:
    void start()
    {
        if (job_->st.load() != 0) return;
        job_->st.store(1);
        studio::lab::spawn(find_fn, job_, "rokufind", 6144);
        invalidate();
    }

    void open(int i)
    {
        if (job_->st.load() == 1) { toast("Still searching"); return; }
        if (i < n_) { push(new RokuPad(found_[i])); return; }
        if (i == n_) {
            if (!last_.ip[0]) { toast("No Roku used yet"); return; }
            if (!wifi_ok()) return;
            push(new RokuPad(last_));
            return;
        }
        push(new TextInputScreen("Roku IP address (Roku: Settings > Network > About)", last_.ip, 15,
                                 [](void *ctx, const char *t) {
                                     Find *f = (Find *)ctx;
                                     if (!net::is_ipv4(t)) { toast("Not an IP address like 192.168.1.20"); return; }
                                     if (!f->wifi_ok()) return;
                                     Roku r = {};
                                     snprintf(r.ip, sizeof r.ip, "%s", t);
                                     r.port = kPort;
                                     push(new RokuPad(r));
                                 },
                                 nullptr, this));
    }

    bool wifi_ok()
    {
        if (wifi::state() == wifi::State::Connected) return true;
        toast(err_ ? err_ : "Not connected to Wi-Fi yet", 2500);
        return false;
    }

    FindJob *job_;
    Roku found_[kMaxRoku] = {}, last_ = {};
    int n_ = 0, sel_ = 0;
    uint32_t t_ = 0;
    const char *err_ = nullptr;
};

}  // namespace

Screen *make_roku() { return new Find(); }

}  // namespace studio::remote
