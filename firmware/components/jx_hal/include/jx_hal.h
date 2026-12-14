// JANUS hardware layer for the M5Stack Cardputer ADV.
// Pins verified 2026-12-12 against docs.m5stack.com/en/core/Cardputer-Adv and M5Unified/M5GFX sources.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "jx_keys.h"

namespace jx::hal {

// ---------------- pins ----------------
namespace pin {
constexpr int LCD_MOSI = 35, LCD_SCK = 36, LCD_DC = 34, LCD_CS = 37, LCD_RST = 33, LCD_BL = 38;
constexpr int SD_SCK = 40, SD_MISO = 39, SD_MOSI = 14, SD_CS = 12;
constexpr int I2C_SDA = 8, I2C_SCL = 9;
constexpr int KBD_INT = 11;
constexpr int I2S_BCK = 41, I2S_WS = 43, I2S_DOUT = 42, I2S_DIN = 46;
constexpr int IR_TX = 44, LED = 21, BAT_ADC = 10, BTN_G0 = 0;
constexpr int GROVE_A = 2, GROVE_B = 1;
}  // namespace pin
namespace i2c_addr {
constexpr uint8_t TCA8418 = 0x34, ES8311 = 0x18, BMI270 = 0x69;
}

// ---------------- board ----------------
struct BoardInfo {
    bool kbd_ok, codec_ok, imu_ok;
    char variant[24];  // "Cardputer ADV"
};
esp_err_t board_init();              // I2C bus + probes. Call once, first.
const BoardInfo &board_info();
// Raw access to the internal I2C bus (400 kHz). Thread-safe.
esp_err_t i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
esp_err_t i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *out, size_t n);
esp_err_t i2c_write_regs(uint8_t addr, uint8_t reg, const uint8_t *data, size_t n);  // burst write (n up to 8 KB)

// ---------------- display ----------------
constexpr int W = 240, H = 135;
esp_err_t display_init();            // panel on, black, backlight still off
// The single framebuffer (byte-swapped RGB565, DMA-capable internal RAM).
uint16_t *framebuffer();
// Push rows [y0, y1) of the framebuffer. Returns as soon as the DMA is queued.
void display_push_rows(int y0, int y1);
void display_wait();                 // wait until pushes are done (call before drawing again)
// Push only the rows in [y0, y1) whose pixels changed since the last push (a per-row hash, 540 bytes of RAM).
// A list move or the clock tick then sends a few rows instead of the whole 13.5 ms frame. Any other push
// (display_push_rows / display_push_buf) forgets the hashes, so the next call pushes everything again.
// Returns the number of rows sent.
int display_push_changed(int y0, int y1);
// Push rows [y0, y1) of the panel from any DMA-capable internal buffer (pixel (x, y) at rows[(y - y0) * W + x],
// byte-swapped like the framebuffer). Phase 6 game runtime: it renders the screen in bands into a small ping-pong
// buffer. Note (esp_lcd): queuing a push first waits for the previous one to finish, so when this returns, the
// buffer of the PREVIOUS push is free again. Same task rules as display_push_rows / display_wait.
void display_push_buf(int y0, int y1, const uint16_t *rows);
void display_sleep(bool sleep);      // panel sleep in/out (also turns backlight off/on)
// Backlight 0..255 (0 = off). Fades over fade_ms.
void backlight_set(uint8_t level, uint32_t fade_ms = 0);
uint8_t backlight_get();
uint32_t display_frames();           // frames pushed since boot (for fps stats)

// ---------------- keyboard ----------------
// Key codes and KeyEvent live in jx_keys.h (shared with the UI and the PC simulator).
using jx::Key; using jx::KeyEvent;
using jx::K_NONE; using jx::K_BACKSPACE; using jx::K_TAB; using jx::K_ENTER; using jx::K_FN; using jx::K_SHIFT;
using jx::K_CTRL; using jx::K_OPT; using jx::K_ALT; using jx::K_ESC; using jx::K_DEL; using jx::K_UP;
using jx::K_DOWN; using jx::K_LEFT; using jx::K_RIGHT; using jx::K_G0;
using jx::K_F1; using jx::K_F2; using jx::K_F3; using jx::K_F4; using jx::K_F5; using jx::K_F6;
using jx::K_F7; using jx::K_F8; using jx::K_F9; using jx::K_F10; using jx::K_F11; using jx::K_F12;
using jx::MOD_SHIFT; using jx::MOD_FN; using jx::MOD_CTRL; using jx::MOD_ALT; using jx::MOD_OPT;
using jx::KF_DOWN; using jx::KF_UP; using jx::KF_REPEAT; using jx::KF_INJECTED; using jx::KF_LONG;
esp_err_t keyboard_init();           // TCA8418 + INT task + G0 button + autorepeat
bool key_get(KeyEvent *out, TickType_t wait);
void key_inject(uint16_t key, uint8_t mods, bool down_and_up = true, uint8_t extra_flags = 0);  // tests / console; KF_LONG = long press
uint8_t key_mods();                  // currently held modifiers
uint32_t key_last_activity_ms();     // last physical or injected key time (idle timers)
bool key_is_down(uint16_t base);
const char *key_name(uint16_t key);  // "ENTER", "a", "F1" ...
uint16_t key_from_name(const char *name);  // inverse of key_name, K_NONE if unknown
// Prepare the keyboard to wake the chip from deep sleep (flush FIFO, keep INT armed).
void keyboard_prepare_sleep();

// ---------------- audio (ES8311 + NS4150B speaker / 3.5 mm jack) ----------------
esp_err_t audio_init();              // I2S1 TX + codec, starts powered down
esp_err_t audio_power(bool on, uint32_t sample_rate = 44100);
uint32_t audio_rate();
void audio_set_volume(uint8_t vol_0_100);  // codec DAC volume
uint8_t audio_volume();
void audio_set_cap(uint8_t max_vol);  // test aid: no sound louder than this until reboot (100 = no cap)
// Write interleaved stereo int16 frames; blocks until queued (timeout in ticks). Returns frames written.
size_t audio_write(const int16_t *stereo, size_t frames, TickType_t timeout);
bool audio_is_on();
// Microphone (ES8311 ADC -> I2S1 RX on GPIO 46). Shares the codec and clocks with the speaker, so it only starts
// while the speaker is off (ESP_ERR_INVALID_STATE otherwise). audio_power(true) takes the codec back and stops
// the mic (an alarm must ring): mic_is_on() turns false and mic_read() returns 0.
esp_err_t mic_start(uint32_t sample_rate);
size_t mic_read(int16_t *mono, size_t max_samples, TickType_t timeout);
void mic_stop();
bool mic_is_on();
void mic_set_gain(int db);  // 0..30 dB PGA, 3 dB steps
// Diagnostics: with the mic running, plays a sine at tone_hz through the speaker at volume vol (1..100) and records
// both I2S slots (interleaved L,R) into lr[2 * frames]. Returns frames recorded. Device tests only.
size_t mic_selftest(int16_t *lr, size_t frames, uint32_t tone_hz, uint8_t vol);

// ---------------- battery ----------------
struct Battery {
    uint16_t mv;        // filtered battery voltage
    uint8_t percent;    // 0..100 estimate from a Li-ion discharge curve
    bool usb;           // USB host connected (data link); a charger-only supply cannot be detected
    bool charging;      // best guess: usb && voltage below full
};
esp_err_t battery_init();
Battery battery_read();              // cheap (cached, updated by a 2 s timer)
// ADC1 is claimed once, by the battery monitor; others (Grove analog) share it. 12 dB attenuation, 12 bit.
void *adc1_unit();                   // adc_oneshot_unit_handle_t (nullptr before battery_init)
void *adc1_cali();                   // adc_cali_handle_t for 12 dB (nullptr if the chip has no calibration)

// ---------------- microSD ----------------
enum class SdState : uint8_t { Unmounted, Mounted, NoCard, Error };
SdState sd_mount();                  // mounts at /sd, safe to call repeatedly, never formats
void sd_unmount();
SdState sd_state();
const char *sd_state_text();         // human-readable status for the UI
bool sd_space(uint64_t *total, uint64_t *free_bytes);
void *sd_card_handle();              // sdmmc_card_t* (for USB drive mode)

// ---------------- RGB LED (WS2812 on G21) ----------------
esp_err_t led_init();
void led_set(uint8_t r, uint8_t g, uint8_t b);

// ---------------- power primitives ----------------
uint32_t millis();
enum class Wake : uint8_t { PowerOn, Timer, Key, Button, Other };
Wake wake_cause();                   // why this boot happened (deep sleep wake source)
// Enter deep sleep. Wakes on: timer (if wake_in_s > 0), any key (TCA8418 INT), G0.
// Turns off the panel, backlight, codec, SD, LED. Never returns.
void deep_sleep(uint32_t wake_in_s) __attribute__((noreturn));

}  // namespace jx::hal
