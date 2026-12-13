// STUDIO Lab: motion (BMI270). Live numbers, bubble level, scrolling graph. imu_stop() on leave.
#include <math.h>
#include <string.h>
#include "jx_lab.h"
#include "lab_common.h"

namespace studio::lab {
using namespace jx;
using namespace jx::ui;

namespace {

constexpr int kHist = 114, kSampleMs = 40;

class MotionScreen : public Exp {
public:
    MotionScreen() : Exp("Motion") {}
    ~MotionScreen() override { if (on_) jx::lab::imu_stop(); }

    bool animating() const override { return on_; }

    bool key(const KeyEvent &e) override
    {
        if (e.key == K_G0) return false;
        const Nav n = nav_rep(e);
        if (n == Nav::Back) { pop(); return true; }
        if (n == Nav::Tab && on_) { gyro_ = !gyro_; invalidate(); return true; }
        return n != Nav::None;
    }

    void update(uint32_t dt) override
    {
        Exp::update(dt);
        if (!started_) {
            if (settle_-- > 0) { invalidate(); return; }  // draw once, then the 250 ms start
            started_ = true;
            esp_err_t e = jx::lab::imu_start();
            if (e == ESP_OK) on_ = true;
            else snprintf(err_, sizeof err_, e == ESP_ERR_NOT_FOUND ? "No motion sensor on this board" : "The motion sensor did not start");
            invalidate();
            return;
        }
        if (!on_) return;
        if (jx::lab::imu_read(&s_)) bad_ = 0;
        else if (++bad_ == 30) { snprintf(err_, sizeof err_, "The motion sensor stopped answering"); jx::lab::imu_stop(); on_ = false; invalidate(); return; }
        acc_ += (int)dt;
        while (acc_ >= kSampleMs) {
            acc_ -= kSampleMs;
            const float sc = gyro_ ? 500.0f : 2.0f;
            const float v[3] = {gyro_ ? s_.gx : s_.ax, gyro_ ? s_.gy : s_.ay, gyro_ ? s_.gz : s_.az};
            head_ = (head_ + 1) % kHist;
            for (int k = 0; k < 3; k++) {
                float f = v[k] / sc;
                f = f > 1 ? 1 : f < -1 ? -1 : f;
                hist_[k][head_] = (int8_t)(f * 100);
            }
        }
        invalidate();
    }

    void draw(Canvas &c, Rect a) override
    {
        const Theme &th = theme();
        if (!on_) {
            if (started_) card(c, a, IconId::Sensor, "Motion unavailable", err_, th.danger);
            else {
                draw_spinner(c, (float)(a.x + a.w / 2), (float)(a.y + 44), 12, 0);
                c.text(*th.f_small, a.x + a.w / 2, a.y + 66, "Starting sensor...", th.text_dim, Align::Center);
            }
            static const KeyHint h[] = {{"ESC", "back"}};
            foot(c, a, h, 1);
            return;
        }
        // numbers
        c.text(*th.f_small, a.x + 88, a.y + 1, "g", th.text_dim, Align::Right);
        c.text(*th.f_small, a.x + 150, a.y + 1, "dps", th.text_dim, Align::Right);
        static const char *const ax[3] = {"X", "Y", "Z"};
        const float acc[3] = {s_.ax, s_.ay, s_.az}, gy[3] = {s_.gx, s_.gy, s_.gz};
        static const Color cols[3] = {0, 0, 0};
        (void)cols;
        const Color lc[3] = {th.accent, th.accent2, th.warn};
        for (int k = 0; k < 3; k++) {
            const int y = a.y + 15 + k * 14;
            char b[16];
            c.text(*th.f_bold, a.x + 8, y - 2, ax[k], lc[k]);
            snprintf(b, sizeof b, "%+.2f", acc[k]);
            c.text(*th.f_small, a.x + 88, y, b, th.text, Align::Right);
            snprintf(b, sizeof b, "%+.0f", gy[k]);
            c.text(*th.f_small, a.x + 150, y, b, th.text, Align::Right);
        }
        // bubble level: the bubble moves toward the high side
        const float cx = (float)(a.x + 196), cy = (float)(a.y + 28), R = 26;
        const float mag = sqrtf(s_.ax * s_.ax + s_.ay * s_.ay + s_.az * s_.az);
        const float tilt = mag > 0.2f ? acosf(fminf(1.0f, fabsf(s_.az) / mag)) * 57.2958f : 0;
        const bool level = tilt < 1.5f;
        c.ring(cx, cy, R, 2, level ? th.ok : th.line);
        c.line(cx - R + 3, cy, cx + R - 3, cy, th.line, 1);
        c.line(cx, cy - R + 3, cx, cy + R - 3, th.line, 1);
        c.ring(cx, cy, 5, 1, th.text_dim);
        float bx = s_.ax / 0.5f, by = -s_.ay / 0.5f;
        const float bl = sqrtf(bx * bx + by * by);
        if (bl > 1) { bx /= bl; by /= bl; }
        c.fillCircle(cx + bx * (R - 7), cy + by * (R - 7), 6, level ? th.ok : th.accent);
        char b[24];
        snprintf(b, sizeof b, "%.1f\xC2\xB0", tilt);
        c.text(*th.f_small, a.x + 8, a.y + 58, b, th.text_dim);
        snprintf(b, sizeof b, "%.1f C", s_.temp_c);
        c.text(*th.f_small, a.x + 150, a.y + 58, b, th.text_dim, Align::Right);
        // graph
        const int gx = a.x + 6, gy0 = a.y + 74, gh = 29;
        c.fillRect(gx, gy0, kHist * 2, gh, th.surface);
        c.hline(gx, gy0 + gh / 2, kHist * 2, th.line);
        for (int k = 0; k < 3; k++) {
            int py = 0;
            for (int i = 0; i < kHist; i++) {
                const int v = hist_[k][(head_ + 1 + i) % kHist];
                const int y = gy0 + gh / 2 - v * (gh / 2 - 1) / 100;
                if (i) c.line((float)(gx + (i - 1) * 2), (float)py, (float)(gx + i * 2), (float)y, lc[k], 1);
                py = y;
            }
        }
        c.text(*th.f_small, a.x + a.w - 6, a.y + 58, gyro_ ? "gyro +-500 dps" : "accel +-2 g", th.accent2, Align::Right);
        static const KeyHint h[] = {{"TAB", gyro_ ? "show accel" : "show gyro"}, {"ESC", "back"}};
        foot(c, a, h, 2);
    }

private:
    jx::lab::Imu s_ = {};
    int8_t hist_[3][kHist] = {};
    int head_ = 0, acc_ = 0, bad_ = 0, settle_ = 1;
    bool on_ = false, started_ = false, gyro_ = false;
    char err_[48] = "";
};

}  // namespace

Screen *make_motion() { return new MotionScreen(); }

}  // namespace studio::lab
