#include "jx_hal.h"
#include "driver/rmt_tx.h"
#include "driver/rtc_io.h"
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/task.h"

namespace jx::hal {

static const char *TAG = "power";

// ---------------- WS2812 on G21 ----------------
static rmt_channel_handle_t s_led_ch;
static rmt_encoder_handle_t s_led_enc;

esp_err_t led_init()
{
    if (s_led_ch) return ESP_OK;
    rmt_tx_channel_config_t cc = {};
    cc.gpio_num = (gpio_num_t)pin::LED;
    cc.clk_src = RMT_CLK_SRC_DEFAULT;
    cc.resolution_hz = 10 * 1000 * 1000;  // 0.1 us ticks
    cc.mem_block_symbols = 48;
    cc.trans_queue_depth = 2;
    // s_led_ch is published only when the channel can send: led_set() checks it, and a half-made channel (no
    // encoder yet, not enabled) made the first writes fail.
    rmt_channel_handle_t ch = nullptr;
    esp_err_t err = rmt_new_tx_channel(&cc, &ch);
    if (err != ESP_OK) return err;
    rmt_bytes_encoder_config_t ec = {};
    ec.bit0 = {{4, 1, 9, 0}};   // 0.4 us high, 0.9 us low
    ec.bit1 = {{8, 1, 5, 0}};   // 0.8 us high, 0.5 us low
    ec.flags.msb_first = 1;
    err = rmt_new_bytes_encoder(&ec, &s_led_enc);
    if (err == ESP_OK) err = rmt_enable(ch);
    if (err != ESP_OK) {
        rmt_del_channel(ch);
        return err;
    }
    // The pin was an input until now: hold it low for longer than the WS2812 reset time (> 280 us) before the
    // first frame, so the LED does not take a stray edge as the start of a frame.
    esp_rom_delay_us(300);
    s_led_ch = ch;
    led_set(0, 0, 0);
    return ESP_OK;
}

void led_set(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_led_ch) return;
    static uint8_t grb[3];
    rmt_tx_wait_all_done(s_led_ch, 20);
    grb[0] = g; grb[1] = r; grb[2] = b;
    rmt_transmit_config_t tc = {};
    rmt_transmit(s_led_ch, s_led_enc, grb, 3, &tc);
}

// ---------------- sleep ----------------
Wake wake_cause()
{
    switch (esp_sleep_get_wakeup_cause()) {
        case ESP_SLEEP_WAKEUP_TIMER: return Wake::Timer;
        case ESP_SLEEP_WAKEUP_EXT1: {
            uint64_t m = esp_sleep_get_ext1_wakeup_status();
            if (m & (1ULL << pin::KBD_INT)) return Wake::Key;
            if (m & (1ULL << pin::BTN_G0)) return Wake::Button;
            return Wake::Other;
        }
        case ESP_SLEEP_WAKEUP_UNDEFINED: return Wake::PowerOn;
        default: return Wake::Other;
    }
}

void deep_sleep(uint32_t wake_in_s)
{
    ESP_LOGI(TAG, "deep sleep (timer %lu s)", (unsigned long)wake_in_s);
    led_set(0, 0, 0);
    audio_power(false);
    sd_unmount();
    display_sleep(true);
    // Hold the backlight pin low through deep sleep (it is not an RTC pin; S3 can hold digital pads).
    gpio_set_level((gpio_num_t)pin::LCD_BL, 0);
    gpio_hold_en((gpio_num_t)pin::LCD_BL);
    gpio_deep_sleep_hold_en();

    // Wait for G0 and all keys to be released, or we would wake immediately.
    for (int i = 0; i < 300 && gpio_get_level((gpio_num_t)pin::BTN_G0) == 0; i++) vTaskDelay(pdMS_TO_TICKS(10));
    vTaskDelay(pdMS_TO_TICKS(60));
    keyboard_prepare_sleep();

    const uint64_t mask = (1ULL << pin::KBD_INT) | (1ULL << pin::BTN_G0);
    static const int kWakePins[] = {pin::KBD_INT, pin::BTN_G0};
    for (int p : kWakePins) {
        rtc_gpio_init((gpio_num_t)p);
        rtc_gpio_set_direction((gpio_num_t)p, RTC_GPIO_MODE_INPUT_ONLY);
        rtc_gpio_pullup_en((gpio_num_t)p);
        rtc_gpio_pulldown_dis((gpio_num_t)p);
    }
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // keep the pull-ups alive
    esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
    if (wake_in_s) esp_sleep_enable_timer_wakeup((uint64_t)wake_in_s * 1000000ULL);
    esp_deep_sleep_start();
}

}  // namespace jx::hal
