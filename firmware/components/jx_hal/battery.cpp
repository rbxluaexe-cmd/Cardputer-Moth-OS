// Battery voltage on G10 (ADC1) through a 1:2 divider. No charge-status pin on this board.
#include "jx_hal.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"
#include "esp_log.h"

namespace jx::hal {

static const char *TAG = "battery";
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static volatile uint16_t s_mv;
static float s_filt;
static esp_timer_handle_t s_timer;

static uint16_t sample_mv()
{
    int sum = 0, n = 0;
    for (int i = 0; i < 16; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_9, &raw) != ESP_OK) continue;
        if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) sum += mv;
        else sum += raw * 3100 / 4095;
        n++;
    }
    return n ? (uint16_t)(sum / n * 2) : 0;
}

// Diagnostics (console `usb`): how often the PC link dropped (no USB start-of-frame), e.g. Windows suspending
// an idle port. The idle policy deep-sleeps when it thinks the PC is gone, so this has to be understood.
volatile uint32_t g_usb_drops, g_usb_drop_at_s, g_usb_drop_len_s;
static bool s_prev_usb = true;
static uint32_t s_drop_t;

static void tick(void *)
{
    uint32_t up_s = (uint32_t)(esp_timer_get_time() / 1000000);
    bool u = usb_serial_jtag_is_connected();
    if (!u && s_prev_usb) { g_usb_drops++; g_usb_drop_at_s = s_drop_t = up_s; g_usb_drop_len_s = 0; }
    if (u && !s_prev_usb) g_usb_drop_len_s = up_s - s_drop_t;
    s_prev_usb = u;
    uint16_t mv = sample_mv();
    if (mv == 0) return;
    s_filt = (s_filt == 0) ? mv : s_filt * 0.8f + mv * 0.2f;
    s_mv = (uint16_t)s_filt;
}

void *adc1_unit() { return s_adc; }
void *adc1_cali() { return s_cali; }

esp_err_t battery_init()
{
    if (s_adc) return ESP_OK;
    adc_oneshot_unit_init_cfg_t uc = {};
    uc.unit_id = ADC_UNIT_1;
    esp_err_t err = adc_oneshot_new_unit(&uc, &s_adc);
    if (err != ESP_OK) return err;
    adc_oneshot_chan_cfg_t cc = {};
    cc.atten = ADC_ATTEN_DB_12;
    cc.bitwidth = ADC_BITWIDTH_12;
    adc_oneshot_config_channel(s_adc, ADC_CHANNEL_9, &cc);  // GPIO10
    adc_cali_curve_fitting_config_t cf = {};
    cf.unit_id = ADC_UNIT_1;
    cf.chan = ADC_CHANNEL_9;
    cf.atten = ADC_ATTEN_DB_12;
    cf.bitwidth = ADC_BITWIDTH_12;
    if (adc_cali_create_scheme_curve_fitting(&cf, &s_cali) != ESP_OK) {
        ESP_LOGW(TAG, "no ADC calibration in eFuse, using raw estimate");
        s_cali = nullptr;
    }
    tick(nullptr);
    esp_timer_create_args_t ta = {};
    ta.callback = tick;
    ta.name = "bat";
    esp_timer_create(&ta, &s_timer);
    esp_timer_start_periodic(s_timer, 2000 * 1000);
    return ESP_OK;
}

static uint8_t mv_to_percent(uint16_t mv)
{
    // Typical 1-cell Li-ion/LiPo resting curve (mV -> %), interpolated.
    static const uint16_t pts[][2] = {{4180, 100}, {4100, 92}, {4000, 81}, {3920, 70}, {3850, 60}, {3800, 50},
                                      {3760, 40}, {3720, 30}, {3680, 20}, {3620, 10}, {3500, 4}, {3300, 0}};
    if (mv >= pts[0][0]) return 100;
    for (size_t i = 1; i < sizeof(pts) / sizeof(pts[0]); i++) {
        if (mv >= pts[i][0]) {
            uint16_t v0 = pts[i][0], v1 = pts[i - 1][0], p0 = pts[i][1], p1 = pts[i - 1][1];
            return (uint8_t)(p0 + (p1 - p0) * (mv - v0) / (v1 - v0));
        }
    }
    return 0;
}

Battery battery_read()
{
    Battery b = {};
    b.mv = s_mv;
    b.percent = mv_to_percent(b.mv);
    b.usb = usb_serial_jtag_is_connected();
    b.charging = b.usb && b.mv < 4150;
    return b;
}

}  // namespace jx::hal
