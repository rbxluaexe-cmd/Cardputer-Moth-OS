// IR transmitter on GPIO 44 (RMT TX + carrier). Send only: the Cardputer ADV has no IR receiver.
#include <string.h>
#include "jx_lab.h"
#include "jx_hal.h"
#include "jx_led.h"
#include "driver/rmt_tx.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace jx::lab {
namespace {

const char *TAG = "lab.ir";
rmt_channel_handle_t s_ch;
rmt_encoder_handle_t s_copy;
uint32_t s_carrier;
bool s_rc5_toggle;

// A pulse train: alternating mark/space, starting with a mark, durations in us.
struct Train {
    uint16_t us[160];
    size_t n = 0;
    bool mark_next = true;
    void add(bool mark, uint32_t d)
    {
        if (!d) return;
        if (n && mark != mark_next) {  // same level as the previous entry: merge
            us[n - 1] = (uint16_t)(us[n - 1] + d);
            return;
        }
        if (n == 0 && !mark) return;  // a train never starts with a space
        if (n < sizeof us / sizeof us[0]) us[n++] = (uint16_t)d;
        mark_next = !mark;
    }
    void m(uint32_t d) { add(true, d); }
    void s(uint32_t d) { add(false, d); }
};

esp_err_t ensure(uint32_t carrier)
{
    if (!s_ch) {
        rmt_tx_channel_config_t cfg = {};
        cfg.gpio_num = (gpio_num_t)hal::pin::IR_TX;
        cfg.clk_src = RMT_CLK_SRC_DEFAULT;
        cfg.resolution_hz = 1000000;  // 1 us ticks
        cfg.mem_block_symbols = 64;
        cfg.trans_queue_depth = 2;
        esp_err_t e = rmt_new_tx_channel(&cfg, &s_ch);
        if (e != ESP_OK) return e;
        rmt_copy_encoder_config_t cc = {};
        e = rmt_new_copy_encoder(&cc, &s_copy);
        if (e != ESP_OK) { rmt_del_channel(s_ch); s_ch = nullptr; return e; }
        e = rmt_enable(s_ch);
        if (e != ESP_OK) return e;
        s_carrier = 0;
    }
    if (carrier != s_carrier) {
        rmt_carrier_config_t c = {};
        c.frequency_hz = carrier;
        c.duty_cycle = 0.33f;
        rmt_disable(s_ch);
        esp_err_t e = rmt_apply_carrier(s_ch, &c);
        rmt_enable(s_ch);
        if (e != ESP_OK) return e;
        s_carrier = carrier;
    }
    return ESP_OK;
}

esp_err_t send_train(const uint16_t *us, size_t n, uint32_t carrier)
{
    if (!n) return ESP_ERR_INVALID_ARG;
    led::pulse(led::Event::Ir);  // status light: an IR code is going out
    esp_err_t e = ensure(carrier);
    if (e != ESP_OK) return e;
    rmt_symbol_word_t sym[81];
    size_t ns = 0;
    for (size_t i = 0; i < n && ns < 81; i += 2) {
        rmt_symbol_word_t w = {};
        w.level0 = 1;
        w.duration0 = us[i] > 32767 ? 32767 : us[i];
        w.level1 = 0;
        w.duration1 = (i + 1 < n) ? (us[i + 1] > 32767 ? 32767 : us[i + 1]) : 100;  // trailing space: LED off
        sym[ns++] = w;
    }
    rmt_transmit_config_t tc = {};
    e = rmt_transmit(s_ch, s_copy, sym, ns * sizeof sym[0], &tc);
    if (e != ESP_OK) return e;
    return rmt_tx_wait_all_done(s_ch, 500);
}

void bits_lsb(Train &t, uint32_t v, int nbits, uint32_t mark, uint32_t zero_space, uint32_t one_space)
{
    for (int i = 0; i < nbits; i++) {
        t.m(mark);
        t.s((v >> i) & 1 ? one_space : zero_space);
    }
}

}  // namespace

const char *ir_proto_name(IrProto p)
{
    switch (p) {
        case IrProto::NEC: return "NEC";
        case IrProto::Samsung: return "Samsung";
        case IrProto::Sony12: return "Sony 12";
        case IrProto::Sony15: return "Sony 15";
        case IrProto::Sony20: return "Sony 20";
        case IrProto::RC5: return "RC5";
    }
    return "?";
}

esp_err_t ir_send(IrProto p, uint32_t addr, uint32_t cmd, int repeats)
{
    if (repeats < 0) repeats = 0;
    if (repeats > 20) repeats = 20;
    Train t;
    uint32_t carrier = 38000, period_ms = 108;
    int frames = 1 + repeats;
    switch (p) {
        case IrProto::NEC: {
            uint32_t a = addr > 0xFF ? (addr & 0xFFFF) : ((addr & 0xFF) | ((~addr & 0xFF) << 8));
            uint32_t v = a | ((cmd & 0xFF) << 16) | ((~cmd & 0xFF) << 24);
            t.m(9000); t.s(4500);
            bits_lsb(t, v, 32, 562, 562, 1687);
            t.m(562);
            esp_err_t e = send_train(t.us, t.n, carrier);
            for (int r = 0; e == ESP_OK && r < repeats; r++) {  // NEC repeat code every 108 ms
                vTaskDelay(pdMS_TO_TICKS(108 - 68));
                static const uint16_t rep[] = {9000, 2250, 562};
                e = send_train(rep, 3, carrier);
                vTaskDelay(pdMS_TO_TICKS(108 - 12 - 40));
            }
            return e;
        }
        case IrProto::Samsung: {
            uint32_t v = (addr & 0xFF) | ((addr & 0xFF) << 8) | ((cmd & 0xFF) << 16) | ((~cmd & 0xFF) << 24);
            t.m(4500); t.s(4500);
            bits_lsb(t, v, 32, 560, 560, 1690);
            t.m(560);
            break;
        }
        case IrProto::Sony12:
        case IrProto::Sony15:
        case IrProto::Sony20: {
            carrier = 40000;
            period_ms = 45;
            if (frames < 3) frames = 3;  // receivers want 3 identical frames
            int abits = p == IrProto::Sony12 ? 5 : p == IrProto::Sony15 ? 8 : 13;
            uint32_t v = (cmd & 0x7F) | ((addr & ((1u << abits) - 1)) << 7);
            t.m(2400);
            for (int i = 0; i < 7 + abits; i++) {
                t.s(600);
                t.m((v >> i) & 1 ? 1200 : 600);
            }
            break;
        }
        case IrProto::RC5: {
            carrier = 36000;
            period_ms = 114;
            // 14 bits MSB first: start 1, field (= NOT cmd bit 6), toggle, 5 address bits, 6 command bits.
            uint32_t v = (1u << 13) | ((cmd & 0x40) ? 0 : (1u << 12)) | ((s_rc5_toggle ? 1u : 0u) << 11) |
                         ((addr & 0x1F) << 6) | (cmd & 0x3F);
            s_rc5_toggle = !s_rc5_toggle;
            for (int i = 13; i >= 0; i--) {
                if ((v >> i) & 1) { t.s(889); t.m(889); }  // '1' = space then mark (Manchester)
                else { t.m(889); t.s(889); }
            }
            break;
        }
    }
    uint32_t frame_ms = 0;
    for (size_t i = 0; i < t.n; i++) frame_ms += t.us[i];
    frame_ms /= 1000;
    esp_err_t e = ESP_OK;
    for (int f = 0; f < frames && e == ESP_OK; f++) {
        if (f) vTaskDelay(pdMS_TO_TICKS(period_ms > frame_ms ? period_ms - frame_ms : 10));
        e = send_train(t.us, t.n, carrier);
    }
    if (e != ESP_OK) ESP_LOGW(TAG, "send failed: %s", esp_err_to_name(e));
    return e;
}

esp_err_t ir_send_raw(const uint16_t *us, size_t n, uint32_t carrier_hz)
{
    if (!us || n == 0 || n > 160) return ESP_ERR_INVALID_ARG;
    return send_train(us, n, carrier_hz ? carrier_hz : 38000);
}

void ir_release()
{
    if (!s_ch) return;
    rmt_disable(s_ch);
    rmt_del_encoder(s_copy);
    rmt_del_channel(s_ch);
    s_ch = nullptr;
    s_copy = nullptr;
    s_carrier = 0;
    gpio_reset_pin((gpio_num_t)hal::pin::IR_TX);
}

}  // namespace jx::lab
