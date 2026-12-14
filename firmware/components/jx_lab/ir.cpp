// IR transmitter on GPIO 44 (RMT TX + carrier). Send only: the Cardputer ADV has no IR receiver.
// The frames themselves come from ir_encode.cpp (platform-free); this file only drives the RMT peripheral.
#include <stdlib.h>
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
bool s_toggle;  // RC5 / RC6 toggle bit: flips on every new press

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

// Timings -> RMT symbols (1 us ticks). An RMT duration holds 15 bits, so long pauses are split. The copy encoder
// streams any length through the 64-symbol channel memory (ping-pong), so a whole raw recording goes in one call.
esp_err_t send_train(const uint16_t *us, size_t n, uint32_t carrier)
{
    if (!n) return ESP_ERR_INVALID_ARG;
    led::pulse(led::Event::Ir);  // status light: an IR code is going out
    esp_err_t e = ensure(carrier);
    if (e != ESP_OK) return e;
    const size_t cap = n + 8;
    rmt_symbol_word_t *sym = (rmt_symbol_word_t *)malloc(cap * sizeof(rmt_symbol_word_t));
    if (!sym) return ESP_ERR_NO_MEM;
    size_t ns = 0;
    bool half = false;  // level0 of sym[ns] filled, level1 still free
    auto put = [&](bool level, uint32_t d) {
        while (d) {
            uint32_t part = d > 32767 ? 32767 : d;
            d -= part;
            if (!half) {
                if (ns >= cap) return;
                sym[ns] = {};
                sym[ns].level0 = level;
                sym[ns].duration0 = part;
                half = true;
            } else {
                sym[ns].level1 = level;
                sym[ns].duration1 = part;
                ns++;
                half = false;
            }
        }
    };
    for (size_t i = 0; i < n; i++) put((i & 1) == 0, us[i]);
    if (half) put(false, 100);  // ends on a mark: LED off afterwards
    if (ns >= cap) { free(sym); return ESP_ERR_INVALID_SIZE; }
    sym[ns] = {};  // end marker
    rmt_transmit_config_t tc = {};
    e = rmt_transmit(s_ch, s_copy, sym, (ns + 1) * sizeof sym[0], &tc);
    if (e == ESP_OK) e = rmt_tx_wait_all_done(s_ch, 1000);
    free(sym);
    return e;
}

uint32_t train_us(const uint16_t *us, size_t n)
{
    uint32_t t = 0;
    for (size_t i = 0; i < n; i++) t += us[i];
    return t;
}

void wait_us(uint32_t us)
{
    if (us >= 1000) vTaskDelay(pdMS_TO_TICKS((us + 999) / 1000));
}

esp_err_t send_coded(IrProto p, uint32_t addr, uint32_t cmd, int repeats, bool new_press)
{
    if (repeats < 0) repeats = 0;
    if (repeats > 20) repeats = 20;
    if (new_press) s_toggle = !s_toggle;
    uint16_t t[200];
    IrFrameInfo fi;
    size_t n = ir_encode(p, addr, cmd, s_toggle, t, sizeof t / sizeof t[0], &fi);
    if (!n) return ESP_ERR_INVALID_ARG;
    const uint32_t len = train_us(t, n);
    const uint32_t gap = fi.period_us > len ? fi.period_us - len : (fi.gap_us ? fi.gap_us : 20000);
    int frames = 1 + repeats;
    if (frames < fi.min_frames) frames = fi.min_frames;
    esp_err_t e = send_train(t, n, fi.carrier_hz);
    for (int f = 1; f < frames && e == ESP_OK; f++) {
        wait_us(gap);
        if (fi.nec_repeat) {  // held NEC button: the short repeat burst every 110 ms
            static const uint16_t rep[] = {9000, 2250, 560};
            e = send_train(rep, 3, fi.carrier_hz);
        } else {
            e = send_train(t, n, fi.carrier_hz);
        }
    }
    if (e != ESP_OK) ESP_LOGW(TAG, "send %s failed: %s", ir_proto_name(p), esp_err_to_name(e));
    return e;
}

}  // namespace

esp_err_t ir_send(IrProto p, uint32_t addr, uint32_t cmd, int repeats)
{
    return send_coded(p, addr, cmd, repeats, true);
}

esp_err_t ir_send_raw(const uint16_t *us, size_t n, uint32_t carrier_hz)
{
    if (!us || n == 0 || n > 2048) return ESP_ERR_INVALID_ARG;
    return send_train(us, n, carrier_hz ? carrier_hz : 38000);
}

esp_err_t ir_send_signal(const IrSignal &s, int repeats, bool held)
{
    if (s.proto != IrProto::Raw) return send_coded(s.proto, s.a, s.b, repeats, !held);
    if (repeats < 0) repeats = 0;
    if (repeats > 5) repeats = 5;
    esp_err_t e = ESP_OK;
    for (int f = 0; f <= repeats && e == ESP_OK; f++) {
        if (f) wait_us(40000);
        e = ir_send_raw(s.raw, s.n, s.b);
    }
    return e;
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
