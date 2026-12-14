// Calculator help overlay (see calc_help.h): three pages, Fn+arrows move, Enter inserts, Esc closes.
#include "calc_help.h"

#include <string.h>
#include "jx_widgets.h"

namespace school {
using namespace jx;
using namespace jx::ui;

namespace {

struct Row {
    const char *label;
    const char *desc;
    const char *ins;  // text inserted into the calculator; nullptr = information only
};

const Row kKeys[] = {
    {"Enter", "calculate", nullptr},
    {"Tab", "switch DEG / RAD", nullptr},
    {"Fn + < >", "move the cursor", nullptr},
    {"Fn + ^ v", "pick from the tape", nullptr},
    {"Enter", "on a pick: copy the sum", nullptr},
    {"Shift+Enter", "on a pick: copy result", nullptr},
    {"Backspace", "delete a character", nullptr},
    {"Fn + Del", "clear the line", nullptr},
    {"Fn + Del", "on a pick: remove it", nullptr},
    {"x=5", "keep a number in x", nullptr},
    {"* / ^ first", "continues from ans", nullptr},
    {"F1 or ?", "this help", nullptr},
    {"Esc or `", "leave", nullptr},
};
const Row kFuncs[] = {
    {"sin(x)", "sine", "sin("},           {"cos(x)", "cosine", "cos("},
    {"tan(x)", "tangent", "tan("},        {"asin(x)", "inverse sine", "asin("},
    {"acos(x)", "inverse cosine", "acos("}, {"atan(x)", "inverse tangent", "atan("},
    {"sinh(x)", "hyperbolic sine", "sinh("}, {"cosh(x)", "hyperbolic cosine", "cosh("},
    {"tanh(x)", "hyperbolic tangent", "tanh("}, {"sqrt(x)", "square root", "sqrt("},
    {"cbrt(x)", "cube root", "cbrt("},    {"root(x,n)", "n-th root", "root("},
    {"ln(x)", "natural log", "ln("},      {"log(x)", "log base 10", "log("},
    {"log2(x)", "log base 2", "log2("},   {"exp(x)", "e to the x", "exp("},
    {"abs(x)", "absolute value", "abs("}, {"round(x)", "round, round(x,2)", "round("},
    {"floor(x)", "round down", "floor("}, {"ceil(x)", "round up", "ceil("},
    {"nCr(n,r)", "combinations", "nCr("}, {"nPr(n,r)", "permutations", "nPr("},
    {"mod(a,b)", "remainder", "mod("},
};
const Row kSyms[] = {
    {"pi", "3.14159", "pi"},      {"e", "2.71828", "e"},
    {"ans", "last result", "ans"},   {"x = 5", "keep x (a-z, not e)", "x="},
    {"^", "power", "^"},             {"!", "factorial", "!"},
    {"%", "percent (/100)", "%"},    {"( )", "brackets", "("},
    {",", "separates arguments", ","}, {"2pi, 3(4+5)", "no * needed", nullptr},
};

struct Page {
    const char *name;
    const Row *rows;
    int n;
};
const Page kPages[] = {
    {"Keys", kKeys, (int)(sizeof kKeys / sizeof kKeys[0])},
    {"Functions", kFuncs, (int)(sizeof kFuncs / sizeof kFuncs[0])},
    {"Symbols", kSyms, (int)(sizeof kSyms / sizeof kSyms[0])},
};
constexpr int kNumPages = 3;

class HelpScreen : public Screen {
public:
    HelpScreen(void *ctx, CalcInsertFn fn) : ctx_(ctx), fn_(fn) {}

    const char *title() const override { return "Calculator help"; }

    bool key(const KeyEvent &e) override
    {
        if (!(e.flags & (KF_DOWN | KF_REPEAT))) return false;
        Nav nv = nav_rep(e, true);
        const Page &pg = kPages[page_];
        switch (nv) {
            case Nav::Back: pop(); return true;
            case Nav::Up: move(-1); return true;
            case Nav::Down: move(1); return true;
            case Nav::Left: turn(-1); return true;
            case Nav::Right: turn(1); return true;
            case Nav::Tab: turn(1); return true;
            case Nav::Ok: {
                if (!(e.flags & KF_DOWN)) return true;
                const Row &r = pg.rows[sel_[page_]];
                if (r.ins) {
                    CalcInsertFn f = fn_;
                    void *c = ctx_;
                    pop();
                    if (f) f(c, r.ins);
                }
                return true;
            }
            default: break;
        }
        if (e.key == K_BACKSPACE || (e.key == '`' && e.ch == '`') || e.key == K_F1 || e.ch == '?') {
            if (e.flags & KF_DOWN) pop();
            return true;
        }
        // the printed arrows also scroll here (there is nothing to type)
        Nav pn = nav_rep(e, false);
        if (pn == Nav::Up) move(-1);
        else if (pn == Nav::Down) move(1);
        else if (pn == Nav::Left) turn(-1);
        else if (pn == Nav::Right) turn(1);
        return true;
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool bd = th.icons == IconStyle::Solid;
        const Font &fs = *th.f_small, &fb = *th.f_bold;
        const Page &pg = kPages[page_];

        // page tabs
        int x = a.x + 10;
        for (int i = 0; i < kNumPages; i++) {
            int w = Canvas::textWidth(fs, kPages[i].name) + 14;
            if (i == page_) {
                c.fillRoundRect(x, a.y + 3, w, 16, bd ? 2 : 8, th.accent);
                c.text(fs, x + w / 2, a.y + 5, kPages[i].name, th.on_accent, Align::Center);
            } else {
                c.text(fs, x + w / 2, a.y + 5, kPages[i].name, th.text_dim, Align::Center);
            }
            x += w + 2;
        }
        draw_chevron(c, (float)(a.x + a.w - 16), (float)(a.y + 11), 3.5f, th.text_dim, 0);
        draw_chevron(c, (float)(a.x + a.w - 26), (float)(a.y + 11), 3.5f, th.text_dim, 1);

        // rows
        const int top = a.y + 22, rh = 18;
        const int vis = (a.h - 22 - 2) / rh;
        int first = first_[page_];
        if (sel_[page_] < first) first = sel_[page_];
        if (sel_[page_] >= first + vis) first = sel_[page_] - vis + 1;
        first_[page_] = first;
        if (bd) {
            c.fillRect(a.x + 5, top - 2, a.w - 10, vis * rh + 4, th.surface);
            c.rect(a.x + 5, top - 2, a.w - 10, vis * rh + 4, th.line, 1);
        } else {
            c.fillRoundRect(a.x + 5, top - 2, a.w - 10, vis * rh + 4, th.radius, th.surface);
            c.roundRect(a.x + 5, top - 2, a.w - 10, vis * rh + 4, th.radius, th.line, 1);
        }
        const int rx = a.x + 8, rw = a.w - 16 - (pg.n > vis ? 5 : 0);
        const bool pickable = page_ != 0;
        c.pushClip({(int16_t)a.x, (int16_t)top, (int16_t)a.w, (int16_t)(vis * rh)});
        for (int i = 0; i < vis && first + i < pg.n; i++) {
            const Row &r = pg.rows[first + i];
            const int ry = top + i * rh;
            const bool sel = (first + i == sel_[page_]);
            Color lc = th.text, dc = th.text_dim;
            if (sel && !pickable) {
                c.fillRoundRect(rx, ry, rw, rh - 1, bd ? 2 : 6, th.surface2);
            } else if (sel) {
                if (bd) c.fillRect(rx, ry, rw, rh - 1, th.accent);
                else c.fillRoundRect(rx, ry, rw, rh - 1, 6, th.accent);
                lc = th.on_accent;
                dc = mix(th.accent, th.on_accent, 200);
            }
            int lw = Canvas::textWidth(fb, r.label);
            c.text(fb, rx + 8, ry + 14 - fb.ascent + 1, r.label, lc);
            int dx = rx + 8 + lw + 8;
            if (sel) draw_marquee(c, fs, dx, ry + 13 - fs.ascent + 1, rx + rw - 8 - dx, r.desc, dc, Align::Right);
            else c.textClip(fs, dx, ry + 13 - fs.ascent + 1, rx + rw - 8 - dx, r.desc, dc, Align::Right);
        }
        c.popClip();
        if (pg.n > vis) {
            const int bh = vis * rh;
            c.fillRoundRect(a.x + a.w - 11, top, 2, bh, 1, th.line);
            int th_h = bh * vis / pg.n;
            if (th_h < 6) th_h = 6;
            int ty = top + (bh - th_h) * first / (pg.n - vis);
            c.fillRoundRect(a.x + a.w - 11, ty, 2, th_h, 1, th.accent);
        }
    }

private:
    void move(int d)
    {
        int n = kPages[page_].n;
        int s = sel_[page_] + d;
        if (s < 0) s = 0;
        if (s >= n) s = n - 1;
        sel_[page_] = s;
        invalidate();
    }
    void turn(int d)
    {
        page_ = (page_ + d + kNumPages) % kNumPages;
        invalidate();
    }

    void *ctx_;
    CalcInsertFn fn_;
    int page_ = 0;
    int sel_[kNumPages] = {0, 0, 0};
    int first_[kNumPages] = {0, 0, 0};
};

}  // namespace

Screen *make_calc_help(void *ctx, CalcInsertFn insert) { return new HelpScreen(ctx, insert); }

}  // namespace school
