// ListScreen: titled list with a gliding highlight, smooth scrolling, toggles and values.
#include "widget_util.h"

namespace jx::ui {
using namespace wu;

ListScreen::ListScreen(const char *title, int capacity)
{
    copy(title_, sizeof title_, title);
    cap_ = clampi(capacity, 1, 96);
    items_ = new Item[cap_];
    hl_.snap(0);
    scr_.snap(0);
}

ListScreen::~ListScreen() { delete[] items_; }

int ListScreen::add(const char *label, ItemKind kind, IconId icon, const char *value)
{
    if (n_ >= cap_) return -1;
    Item &it = items_[n_];
    it.label = label ? label : "";
    copy(it.value, sizeof it.value, value);
    it.icon = icon;
    it.kind = kind;
    it.on = false;
    it.sw = 0;
    it.swatch = -1;
    invalidate();
    return n_++;
}
int ListScreen::add_toggle(const char *label, bool on, IconId icon)
{
    int i = add(label, ItemKind::Toggle, icon);
    if (i >= 0) { items_[i].on = on; items_[i].sw = on ? 1.0f : 0.0f; }
    return i;
}
int ListScreen::add_value(const char *label, const char *value, IconId icon) { return add(label, ItemKind::Value, icon, value); }
int ListScreen::add_submenu(const char *label, IconId icon, const char *value) { return add(label, ItemKind::Submenu, icon, value); }

void ListScreen::clear()
{
    n_ = 0;
    sel_ = 0;
    hl_.snap(0);
    scr_.snap(0);
    invalidate();
}

void ListScreen::set_callbacks(void *ctx, SelectFn on_select, ToggleFn on_toggle, AdjustFn on_adjust)
{
    ctx_ = ctx;
    on_select_ = on_select;
    on_toggle_ = on_toggle;
    on_adjust_ = on_adjust;
}

void ListScreen::set_value(int i, const char *v)
{
    if (i < 0 || i >= n_) return;
    if (strncmp(items_[i].value, v ? v : "", sizeof items_[i].value) == 0) return;
    copy(items_[i].value, sizeof items_[i].value, v);
    invalidate();
}
void ListScreen::set_swatch(int i, int32_t rgb)
{
    if (i < 0 || i >= n_ || items_[i].swatch == rgb) return;
    items_[i].swatch = rgb < 0 ? -1 : (rgb & 0xFFFFFF);
    invalidate();
}
void ListScreen::set_label(int i, const char *l)
{
    if (i < 0 || i >= n_) return;
    items_[i].label = l ? l : "";
    invalidate();
}
void ListScreen::set_toggle(int i, bool on, bool animate)
{
    if (i < 0 || i >= n_) return;
    items_[i].on = on;
    if (!animate) items_[i].sw = on ? 1.0f : 0.0f;
    invalidate();
}
bool ListScreen::get_toggle(int i) const { return i >= 0 && i < n_ && items_[i].on; }

int ListScreen::row_h() const { return bold(theme()) ? 22 : 24; }
int ListScreen::view_h() const { return 135 - theme().status_h - 3; }

void ListScreen::ensure_visible(bool animate)
{
    const Theme &th = theme();
    int rh = row_h();
    float vh = (float)view_h();
    float top = (float)sel_ * rh, bot = top + rh;
    float peek = rh * 0.5f;
    float ns = scr_.to;
    float lo = sel_ > 0 ? peek : 0.0f, hi = sel_ < n_ - 1 ? peek : 0.0f;
    if (top < ns + lo) ns = top - lo;
    if (bot > ns + vh - hi) ns = bot - vh + hi;
    float mx = (float)n_ * rh - vh;
    ns = clampf(ns, 0, mx > 0 ? mx : 0);
    if (ns == scr_.to) return;
    if (animate) scr_.start(ns, (uint16_t)(th.anim_ms * 3 / 4), th.ease);
    else scr_.snap(ns);
    invalidate();
}

void ListScreen::move_to(int idx)
{
    if (n_ == 0) return;
    const Theme &th = theme();
    sel_ = clampi(idx, 0, n_ - 1);
    hl_.start((float)sel_ * row_h(), (uint16_t)(th.anim_ms * 3 / 4), th.ease_pop);
    ensure_visible(true);
    anim_ = true;
    invalidate();
}
void ListScreen::jump(int idx) { move_to(idx); }

void ListScreen::set_selected(int idx, bool animate)
{
    if (n_ == 0) return;
    sel_ = clampi(idx, 0, n_ - 1);
    if (animate) { move_to(sel_); return; }
    hl_.snap((float)sel_ * row_h());
    scr_.snap(scr_.to);
    ensure_visible(false);
    invalidate();
}

void ListScreen::toggle(int idx)
{
    Item &it = items_[idx];
    it.on = !it.on;
    anim_ = true;
    invalidate();
    if (on_toggle_) on_toggle_(ctx_, idx, it.on);
}

void ListScreen::do_back()
{
    if (back_ && back_(ctx_)) return;
    pop();  // `this` may be deleted: nothing after this
}

bool ListScreen::key(const KeyEvent &e)
{
    Nav nv = nav_rep(e, false);
    bool page = (e.mods & MOD_SHIFT) != 0;  // Shift+arrow pages; Fn+arrow is a plain arrow (many hold Fn for the arrows)
    int pg = view_h() / row_h() - 1;
    if (pg < 1) pg = 1;
    switch (nv) {
        case Nav::Up:
            if (n_ == 0) return true;
            if (page) move_to(sel_ - pg < 0 ? 0 : sel_ - pg);
            else move_to(sel_ == 0 ? n_ - 1 : sel_ - 1);
            return true;
        case Nav::Down:
            if (n_ == 0) return true;
            if (page) move_to(sel_ + pg > n_ - 1 ? n_ - 1 : sel_ + pg);
            else move_to(sel_ == n_ - 1 ? 0 : sel_ + 1);
            return true;
        case Nav::Left:
        case Nav::Right: {
            if (n_ == 0) return true;
            int dir = nv == Nav::Left ? -1 : 1;
            Item &it = items_[sel_];
            if (it.kind == ItemKind::Toggle) {
                if (it.on != (dir > 0)) toggle(sel_);
            } else if (it.kind == ItemKind::Value && on_adjust_) {
                on_adjust_(ctx_, sel_, dir);
            }
            return true;
        }
        case Nav::Ok:
            if (n_ == 0) return true;
            if (items_[sel_].kind == ItemKind::Toggle) toggle(sel_);
            else if (on_select_) on_select_(ctx_, sel_);
            return true;
        case Nav::Back:
            do_back();
            return true;
        default: break;
    }
    // first-letter jump
    if ((e.flags & KF_DOWN) && e.ch && !(e.mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT)) && n_ > 1) {
        char ch = e.ch;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
            for (int k = 1; k <= n_; k++) {
                int i = (sel_ + k) % n_;
                char f = items_[i].label[0];
                if (f >= 'A' && f <= 'Z') f = (char)(f + 32);
                if (f == ch) {
                    move_to(i);
                    return true;
                }
            }
            return true;
        }
    }
    return false;
}

void ListScreen::update(uint32_t dt)
{
    bool moving = hl_.step(dt);
    moving |= scr_.step(dt);
    for (int i = 0; i < n_; i++) {
        Item &it = items_[i];
        if (it.kind != ItemKind::Toggle) continue;
        float target = it.on ? 1.0f : 0.0f;
        if (it.sw != target) {
            float d = dt / 130.0f;
            it.sw = it.sw < target ? (it.sw + d > target ? target : it.sw + d) : (it.sw - d < target ? target : it.sw - d);
            moving = true;
        }
    }
    if (moving || anim_) invalidate();  // one extra frame so the final position is drawn
    anim_ = moving;
}

void ListScreen::draw(Canvas &c, Rect area)
{
    const Theme &th = theme();
    const bool bd = bold(th);
    const int rh = row_h();
    const int top = area.y + 3;
    const int scr = iround(scr_.value);
    const Font &fl = *th.f_body;
    const Font &fv = *th.f_small;

    if (n_ == 0) {
        c.text(fv, area.x + area.w / 2, area.y + area.h / 2 - fv.line_height / 2, "Empty", th.text_dim, Align::Center);
        return;
    }

    // geometry of the row "card"
    const int cx0 = bd ? area.x + 4 : area.x + 18;
    const int cw = bd ? area.w - 4 - 12 : area.w - 36;
    const int hy = top + iround(hl_.value) - scr;  // highlight top (row coordinates)

    // ---- highlight ----
    if (bd) {
        const float x = (float)cx0, y = (float)hy, w = (float)cw, h = (float)rh;
        chamfer(c, x, y + 1, w, h - 2, 5, th.accent);
        c.fillRect(cx0, hy + 4, 3, rh - 9, th.accent2);
    } else {
        const int h = rh - 2, y = hy + 1;
        c.fillRoundRect(cx0, y + 2, cw, h, th.radius, mixf(th.bg, th.line, 0.55f));  // soft shadow edge
        c.fillRoundRect(cx0, y, cw, h, th.radius, th.surface);
        c.roundRect(cx0, y, cw, h, th.radius, th.line, 1);
        c.fillRoundRect(cx0 + 6, y + 5, 3, h - 10, 1, th.accent);
    }

    // ---- rows ----
    for (int i = 0; i < n_; i++) {
        int ry = top + i * rh - scr;
        if (ry + rh < area.y || ry > area.y + area.h) continue;
        const Item &it = items_[i];
        float sel = 1.0f - clampf(fabsf((float)(top + i * rh - scr - hy)) / rh, 0, 1);
        Color ink = bd ? mixf(th.text, th.on_accent, sel) : th.text;
        Color dim = bd ? mixf(th.text_dim, th.on_accent, sel * 0.85f) : th.text_dim;
        Color icn = bd ? mixf(th.text_dim, th.on_accent, sel) : mixf(th.text_dim, th.accent, sel);
        Color under = bd ? mixf(th.bg, th.accent, sel) : mixf(th.bg, th.surface, sel);
        const bool focus = i == sel_ && sel > 0.5f;

        int right = cx0 + cw - (bd ? 9 : 11);
        int ty = ry + (rh - fl.line_height) / 2;
        // right-hand adornments
        if (it.kind == ItemKind::Submenu) {
            draw_chevron(c, (float)right - 2.0f, ry + rh * 0.5f, 3.6f, dim, 0, bd ? 2.0f : 1.5f);
            right -= 11;
        } else if (it.kind == ItemKind::Toggle) {
            draw_switch(c, right - kSwitchW + 1, ry + (rh - kSwitchH) / 2, it.on, it.sw, bd && sel > 0.5f);
            right -= kSwitchW + 8;
        } else if (it.kind == ItemKind::Value) {
            right -= (int)(10 * sel + 0.5f);  // room for the arrows, only on the focused row
        }
        if (it.value[0]) {
            int vw = Canvas::textWidth(fv, it.value);
            int maxv = (cx0 + cw) / 2;  // never take more than ~half the row
            // and leave the label whole when it is short (a long value scrolls / fades instead)
            int lab_end = cx0 + (it.icon != IconId::None ? (bd ? 34 : 33) : (bd ? 14 : 15)) + Canvas::textWidth(fl, it.label) +
                          (it.kind == ItemKind::Value ? 16 : 10);
            if (right - lab_end < maxv) maxv = right - lab_end > maxv / 2 ? right - lab_end : maxv / 2;
            if (vw > maxv) vw = maxv;
            // too long: the focused row scrolls it (marquee), the others fade its end
            if (focus) draw_marquee(c, fv, right - vw, ry + (rh - fv.line_height) / 2, vw, it.value, dim, Align::Right);
            else c.textClip(fv, right - vw, ry + (rh - fv.line_height) / 2, vw, it.value, dim, Align::Right);
            if (it.kind == ItemKind::Value && sel > 0.5f) {
                draw_chevron(c, (float)right - vw - 7.0f, ry + rh * 0.5f, 3.0f, dim, 1, 1.5f);
                draw_chevron(c, (float)right + 5.0f, ry + rh * 0.5f, 3.0f, dim, 0, 1.5f);
            }
            right -= vw + 8;
        }
        if (it.swatch >= 0) {  // colour chip: rounded, with an edge so black and colours close to the row show
            const int sw = 16, sh = 10, sx = right - sw + 2, sy = ry + (rh - sh) / 2;
            c.fillRoundRect(sx, sy, sw, sh, 3, hex((uint32_t)it.swatch));
            c.roundRect(sx, sy, sw, sh, 3, bd ? mixf(th.line, th.on_accent, sel) : th.line, 1);
            right -= sw + 6;
        }
        // icon + label
        int lx;
        if (it.icon != IconId::None) {
            icon(c, it.icon, (float)(cx0 + (bd ? 20 : 19)), ry + rh * 0.5f, 14.0f, icn, th.icons, 0, under);
            lx = cx0 + (bd ? 34 : 33);
        } else {
            lx = cx0 + (bd ? 14 : 15);
        }
        if (focus) draw_marquee(c, fl, lx, ty, right - lx, it.label, ink);
        else c.textClip(fl, lx, ty, right - lx, it.label, ink);
    }

    // ---- scroll indicator ----
    int total = n_ * rh, vis = view_h();
    if (total > vis) {
        int trk_y = area.y + 5, trk_h = area.h - 10;
        int th_h = trk_h * vis / total;
        if (th_h < 10) th_h = 10;
        float f = scr_.value / (float)(total - vis);
        int ty = trk_y + iround((trk_h - th_h) * clampf(f, 0, 1));
        int x = area.x + area.w - (bd ? 6 : 8);
        if (bd) {
            c.fillRect(x, ty, 3, th_h, th.accent2);
        } else {
            c.vline(x + 1, trk_y, trk_h, th.line);
            c.fillRoundRect(x, ty, 3, th_h, 1, th.accent);
        }
    }
}

}  // namespace jx::ui
