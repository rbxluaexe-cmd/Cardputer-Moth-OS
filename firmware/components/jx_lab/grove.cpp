// Grove port: G1 = GPIO1 (ADC1 ch0), G2 = GPIO2 (ADC1 ch1). 3.3 V logic only.
#include "jx_lab.h"
#include "jx_hal.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

namespace jx::lab {
namespace {

const char *TAG = "lab.grove";
PinMode s_mode[3];  // index 1, 2
adc_oneshot_unit_handle_t s_adc;
adc_cali_handle_t s_cali;

int idx(int pin) { return pin == 1 || pin == 2 ? pin : 0; }
gpio_num_t gp(int pin) { return pin == 1 ? GPIO_NUM_1 : GPIO_NUM_2; }
adc_channel_t ch(int pin) { return pin == 1 ? ADC_CHANNEL_0 : ADC_CHANNEL_1; }
ledc_channel_t lch(int pin) { return pin == 1 ? LEDC_CHANNEL_4 : LEDC_CHANNEL_5; }  // ch 7 / timer 3 = backlight
ledc_timer_t ltm(int pin) { return pin == 1 ? LEDC_TIMER_1 : LEDC_TIMER_2; }

void undo(int pin)
{
    PinMode m = s_mode[pin];
    if (m == PinMode::Pwm) ledc_stop(LEDC_LOW_SPEED_MODE, lch(pin), 0);
    s_mode[pin] = PinMode::Off;
    gpio_reset_pin(gp(pin));
    gpio_set_direction(gp(pin), GPIO_MODE_INPUT);
    gpio_set_pull_mode(gp(pin), GPIO_FLOATING);
}

esp_err_t adc_ready(int pin)
{
    // ADC1 belongs to the battery monitor (hal); share its unit and calibration
    s_adc = (adc_oneshot_unit_handle_t)hal::adc1_unit();
    s_cali = (adc_cali_handle_t)hal::adc1_cali();
    if (!s_adc) return ESP_ERR_INVALID_STATE;
    adc_oneshot_chan_cfg_t c = {};
    c.atten = ADC_ATTEN_DB_12;  // 0..~3.1 V
    c.bitwidth = ADC_BITWIDTH_12;
    return adc_oneshot_config_channel(s_adc, ch(pin), &c);
}

}  // namespace

esp_err_t grove_mode(int pin, PinMode m, uint32_t pwm_hz)
{
    pin = idx(pin);
    if (!pin) return ESP_ERR_INVALID_ARG;
    undo(pin);
    esp_err_t e = ESP_OK;
    gpio_num_t g = gp(pin);
    switch (m) {
        case PinMode::Off: break;
        case PinMode::Input:
        case PinMode::InputPullUp:
        case PinMode::InputPullDown:
            gpio_set_direction(g, GPIO_MODE_INPUT);
            gpio_set_pull_mode(g, m == PinMode::InputPullUp     ? GPIO_PULLUP_ONLY
                                  : m == PinMode::InputPullDown ? GPIO_PULLDOWN_ONLY
                                                                : GPIO_FLOATING);
            break;
        case PinMode::Output:
            gpio_set_level(g, 0);
            gpio_set_direction(g, GPIO_MODE_INPUT_OUTPUT);  // output, still readable
            break;
        case PinMode::Analog: e = adc_ready(pin); break;
        case PinMode::Pwm: {
            if (pwm_hz < 1) pwm_hz = 1;
            if (pwm_hz > 40000) pwm_hz = 40000;
            ledc_timer_config_t t = {};
            t.speed_mode = LEDC_LOW_SPEED_MODE;
            t.timer_num = ltm(pin);
            t.duty_resolution = LEDC_TIMER_10_BIT;
            t.freq_hz = pwm_hz;
            t.clk_cfg = LEDC_AUTO_CLK;
            e = ledc_timer_config(&t);
            if (e != ESP_OK) break;
            ledc_channel_config_t c = {};
            c.gpio_num = g;
            c.speed_mode = LEDC_LOW_SPEED_MODE;
            c.channel = lch(pin);
            c.timer_sel = ltm(pin);
            c.duty = 0;
            e = ledc_channel_config(&c);
            break;
        }
    }
    if (e == ESP_OK) s_mode[pin] = m;
    else ESP_LOGW(TAG, "G%d mode %d: %s", pin, (int)m, esp_err_to_name(e));
    return e;
}

PinMode grove_get_mode(int pin) { return idx(pin) ? s_mode[idx(pin)] : PinMode::Off; }

int grove_read(int pin)
{
    pin = idx(pin);
    if (!pin) return -1;
    switch (s_mode[pin]) {
        case PinMode::Input:
        case PinMode::InputPullUp:
        case PinMode::InputPullDown:
        case PinMode::Output: return gpio_get_level(gp(pin));
        case PinMode::Analog: {
            int raw = 0, sum = 0;
            for (int i = 0; i < 8; i++) {  // average 8: the ADC is noisy
                if (adc_oneshot_read(s_adc, ch(pin), &raw) != ESP_OK) return -1;
                sum += raw;
            }
            raw = sum / 8;
            int mv = 0;
            if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) return mv;
            return raw * 3100 / 4095;
        }
        default: return -1;
    }
}

esp_err_t grove_write(int pin, int value)
{
    pin = idx(pin);
    if (!pin) return ESP_ERR_INVALID_ARG;
    if (s_mode[pin] == PinMode::Output) return gpio_set_level(gp(pin), value ? 1 : 0);
    if (s_mode[pin] == PinMode::Pwm) {
        if (value < 0) value = 0;
        if (value > 1000) value = 1000;
        ledc_set_duty(LEDC_LOW_SPEED_MODE, lch(pin), (uint32_t)value * 1023 / 1000);
        return ledc_update_duty(LEDC_LOW_SPEED_MODE, lch(pin));
    }
    return ESP_ERR_INVALID_STATE;
}

int grove_i2c_scan(uint8_t *found, int max)
{
    undo(1);
    undo(2);
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_1;  // the internal bus (keyboard, codec, IMU) is I2C_NUM_0
    bc.sda_io_num = GPIO_NUM_2;
    bc.scl_io_num = GPIO_NUM_1;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = 1;  // weak (~45k): fine for a short Grove cable at 100 kHz
    i2c_master_bus_handle_t bus = nullptr;
    if (i2c_new_master_bus(&bc, &bus) != ESP_OK) return -1;
    int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (i2c_master_probe(bus, a, 10) == ESP_OK) {
            if (found && n < max) found[n] = a;
            n++;
        }
    }
    i2c_del_master_bus(bus);
    undo(1);
    undo(2);
    return n;
}

void grove_release()
{
    undo(1);
    undo(2);
}

}  // namespace jx::lab
