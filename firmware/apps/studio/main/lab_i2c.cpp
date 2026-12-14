// STUDIO Lab: I2C scan on the Grove port (G2 = SDA, G1 = SCL, 100 kHz).
#include <string.h>
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

struct Chip { uint8_t addr; const char *name; };
const Chip kChips[] = {
    {0x10, "VEML7700 light"}, {0x23, "BH1750 light"}, {0x29, "VL53L0X distance"}, {0x38, "AHT20 humidity"},
    {0x3C, "SSD1306 OLED"}, {0x3D, "SSD1306 OLED"}, {0x40, "INA219 or HTU21D"}, {0x44, "SHT3x humidity"},
    {0x45, "SHT3x humidity"}, {0x48, "ADS1115 or TMP102"}, {0x53, "ADXL345 accel"}, {0x57, "MAX30102 pulse"},
    {0x5A, "MLX90614 IR temp"}, {0x62, "SCD40 CO2"}, {0x68, "MPU6050 or DS3231"}, {0x70, "TCA9548A mux"},
    {0x76, "BME280 / BMP280"}, {0x77, "BME280 / BMP280"},
};
constexpr int kMaxFound = 32, kPitch = 16;

class I2cScreen : public Exp {
public:
    I2cScreen() : Exp("I2C scan") {}
    ~I2cScreen() override { jx::lab::grove_release(); }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        switch (nav_rep(e)) {
            case Nav::Back: pop(); return true;
            case Nav::Ok: if (ph_ != Ph::Scanning) { ph_ = Ph::Scanning; settle_ = 1; invalidate(); } return true;
            case Nav::Up: move(-1); return true;
            case Nav::Down: move(1); return true;
            default: return (e.flags & KF_REPEAT) != 0;
        }
    }

    bool animating() const override { return ph_ == Ph::Scanning; }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        t_ += dt;
        if (ph_ != Ph::Scanning) return;
        if (settle_-- > 0) { invalidate(); return; }
        n_ = jx::lab::grove_i2c_scan(found_, kMaxFound);
        jx::lab::grove_release();
        if (n_ > kMaxFound) n_ = kMaxFound;
        sel_ = scr_ = 0;
        ph_ = n_ < 0 ? Ph::Error : Ph::Done;
        char b[28];
        snprintf(b, sizeof b, n_ > 0 ? "I2C scan (%d)" : "I2C scan", n_);
        set_title(b);
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        static const KeyHint h[] = {{"ENTER", "scan"}, {"ESC", "back"}};
        if (ph_ == Ph::Scanning) {
            draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, (float)t_ / 1000.0f);
            c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Scanning...", th.text_dim, Align::Center);
            return;
        }
        if (ph_ == Ph::Idle) {
            card(c, a, IconId::Microbit, "Scan the Grove port", "SDA is G2 (yellow), SCL is G1 (white). Press ENTER to scan.", th.text);
        } else if (ph_ == Ph::Error) {
            card(c, a, IconId::Microbit, "I2C bus error", "The Grove pins could not be used for I2C.", th.danger);
        } else if (n_ == 0) {
            card(c, a, IconId::Microbit, "Nothing found", "That is normal with nothing plugged in. Check the cable and that the chip runs at 3.3 V.", th.text);
        } else {
            const int vh = kFootY - 2;
            c.pushClip({a.x, a.y, a.w, (int16_t)vh});
            for (int i = 0; i < n_; i++) {
                const int y = a.y + 2 + i * kPitch - scr_;
                const bool s = i == sel_;
                const Color fill = s ? th.accent : th.surface;
                c.fillRect(a.x + 4, y, a.w - 12, kPitch - 2, fill);
                char b[8];
                snprintf(b, sizeof b, "0x%02X", found_[i]);
                c.text(*th.f_small, a.x + 10, y + 0, b, s ? th.on_accent : th.accent2);
                const char *nm = "unknown chip";
                for (const Chip &k : kChips) if (k.addr == found_[i]) nm = k.name;
                if (s) draw_marquee(c, *th.f_small, a.x + 52, y + 0, a.w - 52 - 14, nm, th.on_accent);
                else c.textClip(*th.f_small, a.x + 52, y + 0, a.w - 52 - 14, nm, th.text);
            }
            c.popClip();
            scrollbar(c, a, vh, n_ * kPitch + 4, scr_);
        }
        foot(c, a, h, 2);
    }

private:
    enum class Ph : uint8_t { Idle, Scanning, Done, Error };
    void move(int d)
    {
        int t = sel_ + d;
        if (ph_ != Ph::Done || t < 0 || t >= n_) return;
        sel_ = t;
        scroll_to(sel_, kPitch, kFootY - 2, n_ * kPitch + 4, &scr_);
        invalidate();
    }

    Ph ph_ = Ph::Idle;
    uint8_t found_[kMaxFound];
    int n_ = 0, sel_ = 0, scr_ = 0, settle_ = 0;
    uint32_t t_ = 0;
};

}  // namespace

Screen *make_i2c() { return new I2cScreen(); }

}  // namespace studio::lab
