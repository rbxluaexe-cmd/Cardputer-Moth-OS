// STUDIO Lab: IR remote (send only). Nothing is ever sent without a key press. ir_release() on leave.
// The full remote (every brand, Find my TV, card files) is the Remote app; this stays the raw protocol playground.
#include <stdlib.h>
#include <string.h>
#include "jx_core.h"
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

using jx::lab::IrProto;

struct Preset { const char *name; IrProto proto; uint8_t addr; uint8_t cmd[6]; };  // power vol+ vol- mute ch+ ch-
const Preset kPresets[] = {
    {"Samsung TV", IrProto::Samsung, 0x07, {0x02, 0x07, 0x0B, 0x0F, 0x12, 0x10}},
    {"LG TV", IrProto::NEC, 0x04, {0x08, 0x02, 0x03, 0x09, 0x00, 0x01}},
    {"Sony TV", IrProto::Sony12, 1, {21, 18, 19, 20, 16, 17}},
};
constexpr int kPresetN = 3, kCustom = 3, kProtoN = (int)IrProto::Count;
const char *const kBtn[6] = {"Power", "Vol +", "Vol -", "Mute", "Ch +", "Ch -"};
const uint8_t kCell[6] = {0, 1, 4, 3, 2, 5};  // grid cell (row-major, 3 columns) -> button

// largest address / command per protocol
uint32_t max_addr(IrProto p)
{
    switch (p) {
        case IrProto::NEC: return 0xFFFF;
        case IrProto::Samsung: return 0xFF;
        case IrProto::Sony12: return 0x1F;
        case IrProto::Sony15: return 0xFF;
        case IrProto::Sony20: return 0x1FFF;
        case IrProto::NECext: return 0xFFFF;
        case IrProto::NEC42: return 0x1FFF;
        case IrProto::NEC42ext: return 0x3FFFFFF;
        case IrProto::RC6: return 0xFF;
        case IrProto::Kaseikyo: return 0x3FFFFFF;
        case IrProto::RCA: return 0xF;
        case IrProto::Pioneer: return 0xFF;
        default: return 0x1F;  // RC5, RC5X
    }
}
uint32_t max_cmd(IrProto p)
{
    switch (p) {
        case IrProto::NEC: case IrProto::Samsung: case IrProto::NEC42: case IrProto::RC6: case IrProto::RCA:
        case IrProto::Pioneer: return 0xFF;
        case IrProto::NECext: case IrProto::NEC42ext: return 0xFFFF;
        case IrProto::Kaseikyo: return 0x3FF;
        case IrProto::RC5X: return 0x3F;
        default: return 0x7F;  // RC5 (with the field bit), Sony
    }
}

class IrScreen : public Exp {
public:
    IrScreen() : Exp("IR remote")
    {
        int p = settings::get_i("ir_cp", 0);
        cproto_ = (uint8_t)(p < 0 || p >= kProtoN ? 0 : p);
        caddr_ = (uint32_t)settings::get_i("ir_ca", 0);
        ccmd_ = (uint32_t)settings::get_i("ir_cc", 0);
        msg_[0] = 0;
    }
    ~IrScreen() override { jx::lab::ir_release(); }

    void enter() override { once(2, "IR send-only: cannot learn remotes"); }
    bool animating() const override { return flash_ > 0; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const bool custom = preset_ == kCustom;
        if (e.key == K_ENTER && (e.flags & KF_REPEAT) && !(e.flags & KF_DOWN)) {  // ENTER held: keep sending
            if (!custom || field_ == 3) {
                if (lab::ms() - last_ms_ >= 90) fire(1);
            }
            return true;
        }
        const Nav n = nav_rep(e);
        switch (n) {
            case Nav::Back: pop(); return true;
            case Nav::Tab:
                preset_ = (preset_ + 1) % (kPresetN + 1);
                msg_[0] = 0;
                invalidate();
                return true;
            case Nav::Up: if (custom) field_ = field_ > 0 ? field_ - 1 : 0; else if (cell_ >= 3) cell_ -= 3; invalidate(); return true;
            case Nav::Down: if (custom) field_ = field_ < 3 ? field_ + 1 : 3; else if (cell_ < 3) cell_ += 3; invalidate(); return true;
            case Nav::Left:
                if (custom && field_ == 0) { cproto_ = (uint8_t)((cproto_ + kProtoN - 1) % kProtoN); save(); }
                else if (!custom && cell_ % 3) cell_--;
                invalidate();
                return true;
            case Nav::Right:
                if (custom && field_ == 0) { cproto_ = (uint8_t)((cproto_ + 1) % kProtoN); save(); }
                else if (!custom && cell_ % 3 < 2) cell_++;
                invalidate();
                return true;
            case Nav::Ok:
                if (!custom) fire(0);
                else if (field_ == 0) { cproto_ = (uint8_t)((cproto_ + 1) % kProtoN); save(); invalidate(); }
                else if (field_ == 3) fire(0);
                else edit(field_);
                return true;
            default: return (e.flags & KF_REPEAT) != 0;
        }
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        if (flash_ > 0) { flash_ -= (int)dt; invalidate(); }
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        const bool custom = preset_ == kCustom;
        char b[48];
        snprintf(b, sizeof b, "%s", custom ? "Custom code" : kPresets[preset_].name);
        c.text(*th.f_bold, a.x + 8, a.y + 0, b, th.text);
        snprintf(b, sizeof b, "%d/%d", preset_ + 1, kPresetN + 1);
        c.text(*th.f_small, a.x + a.w - 8, a.y + 3, b, th.text_dim, Align::Right);
        if (!custom) {
            const Preset &p = kPresets[preset_];
            for (int i = 0; i < 6; i++) {
                const int row = i / 3, col = i % 3, bt = kCell[i];
                const int x = a.x + 6 + col * 78, y = a.y + 20 + row * 32;
                const bool sel = i == cell_, hot = sel && flash_ > 0;
                const Color fill = hot ? th.accent2 : sel ? th.accent : th.surface;
                c.fillRoundRect(x, y, 72, 28, th.radius, fill);
                c.text(*th.f_bold, x + 36, y + 5, kBtn[bt], sel ? th.on_accent : th.text, Align::Center);
            }
            (void)p;
        } else {
            static const char *const lab_[3] = {"Protocol", "Address", "Command"};
            for (int i = 0; i < 4; i++) {
                const int y = a.y + 18 + i * 17;
                const bool sel = i == field_;
                const Color fill = (i == 3 && sel && flash_ > 0) ? th.accent2 : sel ? th.accent : th.surface;
                const Color ink = sel ? th.on_accent : th.text;
                c.fillRoundRect(a.x + 6, y, a.w - 16, 15, th.radius, fill);
                if (i == 3) { c.text(*th.f_small, a.x + a.w / 2, y + 1, "SEND", ink, Align::Center); continue; }
                c.text(*th.f_small, a.x + 12, y + 1, lab_[i], sel ? th.on_accent : th.text_dim);
                if (i == 0) snprintf(b, sizeof b, "< %s >", jx::lab::ir_proto_name((IrProto)cproto_));
                else snprintf(b, sizeof b, "0x%02X  (%u)", (unsigned)(i == 1 ? caddr_ : ccmd_), (unsigned)(i == 1 ? caddr_ : ccmd_));
                c.text(*th.f_small, a.x + a.w - 14, y + 1, b, ink, Align::Right);
            }
        }
        const int my = a.y + (custom ? 88 : 86);
        if (msg_[0]) draw_marquee(c, *th.f_small, a.x + 8, my, a.w - 16, msg_, err_ ? th.danger : th.ok, Align::Center);
        else draw_marquee(c, *th.f_small, a.x + 8, my, a.w - 16, "Point the top of the Cardputer at the TV", th.text_dim, Align::Center);
        static const KeyHint h[] = {{"ENTER", "send"}, {"TAB", "remote"}, {"ESC", "back"}};
        static const KeyHint hc[] = {{"ENTER", "edit/send"}, {"TAB", "remote"}, {"ESC", "back"}};
        foot(c, a, custom ? hc : h, 3);
    }

private:
    void save()
    {
        settings::set_i("ir_cp", cproto_);
        settings::set_i("ir_ca", (int32_t)caddr_);
        settings::set_i("ir_cc", (int32_t)ccmd_);
    }

    void fire(int repeats)
    {
        IrProto p;
        uint32_t ad, cm;
        if (preset_ == kCustom) {
            p = (IrProto)cproto_;
            ad = caddr_;
            cm = ccmd_;
            if (ad > max_addr(p) || cm > max_cmd(p)) {
                snprintf(msg_, sizeof msg_, "Too big: max addr 0x%X, cmd 0x%X", (unsigned)max_addr(p), (unsigned)max_cmd(p));
                err_ = true;
                invalidate();
                return;
            }
        } else {
            const Preset &ps = kPresets[preset_];
            p = ps.proto;
            ad = ps.addr;
            cm = ps.cmd[kCell[cell_]];
        }
        esp_err_t e = jx::lab::ir_send(p, ad, cm, repeats);
        last_ms_ = lab::ms();
        flash_ = 180;
        err_ = e != ESP_OK;
        if (e == ESP_OK) snprintf(msg_, sizeof msg_, "Sent %s 0x%02X/0x%02X", jx::lab::ir_proto_name(p), (unsigned)ad, (unsigned)cm);
        else snprintf(msg_, sizeof msg_, "IR transmitter failed");
        invalidate();
    }

    void edit(int field)
    {
        char init[16];
        snprintf(init, sizeof init, "0x%X", (unsigned)(field == 1 ? caddr_ : ccmd_));
        edit_field_ = field;
        push(new TextInputScreen(field == 1 ? "Address (0x.. hex or decimal)" : "Command (0x.. hex or decimal)", init, 10,
                                 [](void *ctx, const char *t) {
                                     IrScreen *s = (IrScreen *)ctx;
                                     char *end = nullptr;
                                     const bool hex = t[0] == '0' && (t[1] == 'x' || t[1] == 'X');
                                     unsigned long v = strtoul(t, &end, hex ? 16 : 10);
                                     if (end == t || *end || v > 0x3FFFFFF) { toast("Not a number"); return; }
                                     (s->edit_field_ == 1 ? s->caddr_ : s->ccmd_) = (uint32_t)v;
                                     s->save();
                                     s->msg_[0] = 0;
                                     s->invalidate();
                                 },
                                 nullptr, this));
    }

    int preset_ = 0, cell_ = 0, field_ = 0, flash_ = 0, edit_field_ = 1;
    uint8_t cproto_ = 0;
    uint32_t caddr_ = 0, ccmd_ = 0, last_ms_ = 0;
    bool err_ = false;
    char msg_[56];
};

}  // namespace

Screen *make_ir() { return new IrScreen(); }

}  // namespace studio::lab
