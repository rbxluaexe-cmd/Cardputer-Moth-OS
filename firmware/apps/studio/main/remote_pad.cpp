// Remote app: the remote itself. Four pages (TAB): Main (power, volume, channels, arrows), Numbers, Media, and
// All (every button of the remote by its own name, for projectors, soundbars or any card file).
// Keyboard shortcuts send at once: P power, I input, M mute, = / - volume, ] / [ channel, H home, B back,
// U menu, G guide, X exit, 0-9. N turns "TV arrows" on: then the arrow keys, ENTER and Backspace go to the TV.
// Holding a key or ENTER keeps sending (a held button: volume goes on changing).
#include <ctype.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "lab_common.h"
#include "remote_common.h"

namespace studio::remote {
using namespace jx;
using namespace jx::ui;
namespace irdb = jx::lab::irdb;

namespace {

constexpr int kCols = 6, kRows = 3, kPages = 4, kAll = 3;
const char *const kPageName[kPages] = {"Main", "123", "Media", "All"};
const uint16_t kGrid[3][kRows * kCols] = {
    {irdb::Power, irdb::Input, irdb::Up, irdb::Menu, irdb::VolUp, irdb::ChUp,
     irdb::Mute, irdb::Left, irdb::Ok, irdb::Right, irdb::VolDn, irdb::ChDn,
     irdb::Home, irdb::Back, irdb::Down, irdb::Exit, irdb::Info, irdb::Guide},
    {irdb::D1, irdb::D2, irdb::D3, irdb::D4, irdb::D5, irdb::LastCh,
     irdb::D6, irdb::D7, irdb::D8, irdb::D9, irdb::D0, irdb::Text,
     irdb::Red, irdb::Green, irdb::Yellow, irdb::Blue, irdb::Subtitles, irdb::Settings},
    {irdb::Play, irdb::Pause, irdb::PlayPause, irdb::Stop, irdb::Record, irdb::Sleep,
     irdb::Rewind, irdb::FastFwd, irdb::Prev, irdb::Next, irdb::Aspect, irdb::Apps,
     irdb::Netflix, irdb::YouTube, irdb::Prime, irdb::PowerOn, irdb::PowerOff, irdb::Guide},
};

int hotkey(char ch)
{
    switch (tolower((unsigned char)ch)) {
        case 'p': return irdb::Power;
        case 'i': return irdb::Input;
        case 'm': return irdb::Mute;
        case '=': case '+': return irdb::VolUp;
        case '-': case '_': return irdb::VolDn;
        case ']': return irdb::ChUp;
        case '[': return irdb::ChDn;
        case 'h': return irdb::Home;
        case 'b': return irdb::Back;
        case 'u': return irdb::Menu;
        case 'g': return irdb::Guide;
        case 'x': return irdb::Exit;
        default: break;
    }
    if (ch >= '0' && ch <= '9') return irdb::D0 + (ch - '0');
    return -1;
}

class Pad : public Screen {
public:
    Pad(Source *s, Recorder *rec) : src_(s), rec_(rec) { msg_[0] = 0; }
    ~Pad() override { delete src_; release(); }
    const char *title() const override { return "Remote"; }
    bool animating() const override { return flash_ > 0; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const bool down = e.flags & KF_DOWN, rep = (e.flags & KF_REPEAT) && !down;
        if (!down && !rep) return false;
        // TV arrows: the navigation keys go to the TV; ESC leaves the mode
        if (tvnav_) {
            if (e.key == K_ESC || e.key == '`') { if (down) { tvnav_ = false; msg_[0] = 0; invalidate(); } return true; }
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
            if (k >= 0) { fire_key(k, rep); return true; }
        }
        if (e.ch && !(e.mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) {
            if (down && (e.ch == 'n' || e.ch == 'N')) {
                tvnav_ = !tvnav_;
                snprintf(msg_, sizeof msg_, tvnav_ ? "TV arrows on (ESC to stop)" : "TV arrows off");
                err_ = false;
                invalidate();
                return true;
            }
            if (down && (e.ch == 's' || e.ch == 'S')) { save(); return true; }
            const int k = hotkey(e.ch);
            if (k >= 0) { fire_key(k, rep); return true; }
        }
        if (e.key == K_ENTER && rep) {  // ENTER held on a cell: keep sending
            if (page_ == kAll) fire_index(sel_all_, true);
            else fire_key(kGrid[page_][cell_], true);
            return true;
        }
        switch (nav_rep(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Tab: page_ = (page_ + 1) % kPages; msg_[0] = 0; invalidate(); return true;
            case Nav::Up:
                if (page_ == kAll) move_all(-1);
                else if (cell_ >= kCols) cell_ -= kCols;
                invalidate();
                return true;
            case Nav::Down:
                if (page_ == kAll) move_all(1);
                else if (cell_ < kCols * (kRows - 1)) cell_ += kCols;
                invalidate();
                return true;
            case Nav::Left: if (page_ != kAll && cell_ % kCols) cell_--; invalidate(); return true;
            case Nav::Right: if (page_ != kAll && cell_ % kCols < kCols - 1) cell_++; invalidate(); return true;
            case Nav::Ok:
                if (page_ == kAll) fire_index(sel_all_, false);
                else fire_key(kGrid[page_][cell_], false);
                return true;
            default: return rep;
        }
    }

    void update(uint32_t dt) override
    {
        if (flash_ > 0) { flash_ -= (int)dt; invalidate(); }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        // header: remote name, page tabs
        int tx = a.x + a.w - 4;
        for (int p = kPages - 1; p >= 0; p--) {
            const int w = Canvas::textWidth(*th.f_small, kPageName[p]) + 6;
            tx -= w;
            if (p == page_) c.fillRoundRect(tx, a.y + 1, w, 13, th.radius, th.accent);
            c.text(*th.f_small, tx + 3, a.y + 1, kPageName[p], p == page_ ? th.on_accent : th.text_dim);
            tx -= 2;
        }
        int lx = a.x + 4;
        if (rec_) {  // recording a macro
            char r[12];
            snprintf(r, sizeof r, "REC %d", rec_->count());
            const int w = Canvas::textWidth(*th.f_small, r) + 8;
            c.fillRoundRect(lx, a.y + 1, w, 13, th.radius, th.danger);
            c.text(*th.f_small, lx + 4, a.y + 1, r, th.on_accent);
            lx += w + 4;
        }
        c.textClip(*th.f_bold, lx, a.y, tx - lx - 4, src_->title, th.text);
        if (page_ == kAll) draw_all(c, a);
        else {
            const int cw = 38, ch = 22, gx = a.x + (a.w - (kCols * cw + (kCols - 1) * 2)) / 2;
            for (int i = 0; i < kRows * kCols; i++) {
                const int k = kGrid[page_][i];
                const int x = gx + (i % kCols) * (cw + 2), y = a.y + 17 + (i / kCols) * (ch + 2);
                const bool sel = i == cell_ && !tvnav_;
                cell(c, x, y, cw, ch, irdb::key_name(k), sel, sel && flash_ > 0, src_->find(k) < 0);
            }
        }
        const int my = a.y + 90;
        if (msg_[0]) c.textClip(*th.f_small, a.x + 4, my, a.w - 8, msg_, err_ ? th.danger : th.ok, Align::Center);
        else c.textClip(*th.f_small, a.x + 4, my, a.w - 8, "N: arrow keys to the TV   P M = - [ ] 0-9", th.text_dim, Align::Center);
        static const KeyHint h[] = {{"ENTER", "send"}, {"TAB", "page"}, {"S", "save"}};
        static const KeyHint hn[] = {{"arrows", "to TV"}, {"ENTER", "OK"}, {"ESC", "stop"}};
        if (tvnav_) draw_key_hints(c, a, a.y + kFootY, hn, 3);
        else draw_key_hints(c, a, a.y + kFootY, h, 3);
    }

private:
    void draw_all(Canvas &c, Rect a)
    {
        const Theme &th = theme();
        const int n = src_->count(), rows = 4, rh = 17, top = a.y + 17;
        if (sel_all_ < scr_) scr_ = sel_all_;
        if (sel_all_ >= scr_ + rows * 2) scr_ = (sel_all_ / 2 - rows + 1) * 2;
        for (int r = 0; r < rows; r++)
            for (int col = 0; col < 2; col++) {
                const int i = scr_ + r * 2 + col;
                if (i >= n) break;
                const int x = a.x + 4 + col * ((a.w - 14) / 2 + 2), w = (a.w - 14) / 2;
                const bool sel = i == sel_all_;
                cell(c, x, top + r * (rh + 1), w, rh, src_->name(i), sel, sel && flash_ > 0, false);
            }
        if (n > rows * 2) {  // where we are in a long list: a thin bar on the right
            const int track = rows * (rh + 1) - 1, th_h = track * rows * 2 / n < 6 ? 6 : track * rows * 2 / n;
            c.fillRect(a.x + a.w - 3, top + (track - th_h) * scr_ / (n - rows * 2 > 0 ? n - rows * 2 : 1), 2, th_h, th.text_dim);
        }
    }

    void move_all(int d)
    {
        const int n = src_->count();
        int t = sel_all_ + d * 2;
        if (t < 0) t = 0;
        if (t >= n) t = n - 1;
        sel_all_ = t < 0 ? 0 : t;
    }

    void fire_key(int k, bool held)
    {
        const int i = src_->find(k);
        if (i < 0) {
            if (!held) {
                snprintf(msg_, sizeof msg_, "This remote has no %s button", irdb::key_name(k));
                err_ = true;
                invalidate();
            }
            return;
        }
        if (page_ != kAll && !tvnav_)
            for (int j = 0; j < kRows * kCols; j++)
                if (kGrid[page_][j] == k) { cell_ = j; break; }
        fire_index(i, held);
    }

    void fire_index(int i, bool held)
    {
        jx::lab::IrSignal s;
        if (!src_->at(i, &s)) return;
        if (held && studio::lab::ms() - last_ < 100) return;  // a held key: about 10 sends a second
        err_ = !send(s, src_->name(i), held, msg_, sizeof msg_);
        if (rec_ && !held && !err_ && !rec_->add(src_->saved, src_->name(i))) {
            snprintf(msg_, sizeof msg_, "The macro is full");
            err_ = true;
        }
        last_ = studio::lab::ms();
        if (page_ == kAll) sel_all_ = i;
        flash_ = 160;
        invalidate();
    }

    void save()
    {
        if (saved_add(src_->saved)) snprintf(msg_, sizeof msg_, "Saved to My remotes");
        else snprintf(msg_, sizeof msg_, "My remotes is full (%d): remove one first", kSaved);
        err_ = false;
        invalidate();
    }

    Source *src_;
    Recorder *rec_;
    int page_ = 0, cell_ = 0, sel_all_ = 0, scr_ = 0, flash_ = 0;
    uint32_t last_ = 0;
    bool err_ = false, tvnav_ = false;
    char msg_[64];
};

}  // namespace

Screen *make_pad(Source *src, Recorder *rec) { return new Pad(src, rec); }

}  // namespace studio::remote
