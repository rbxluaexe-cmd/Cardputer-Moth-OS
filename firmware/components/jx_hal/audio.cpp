// ES8311 codec on I2S1. No MCLK pin: the codec derives its master clock from BCLK x8
// (16-bit stereo => BCLK = 32 fs => 256 fs internally). Register values from M5Unified.
#include <math.h>
#include "jx_hal.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/semphr.h"

namespace jx::hal {

static const char *TAG = "audio";
static i2s_chan_handle_t s_tx, s_rx;  // one I2S unit, full duplex: shared BCLK/WS
static bool s_on, s_mic;
static int s_mic_gain_db = 21;
static uint32_t s_rate = 44100;
static uint8_t s_vol = 70;
static uint8_t s_cap = 100;  // audio_set_cap(): test runs at night
static SemaphoreHandle_t s_lock;

static void codec_write(uint8_t r, uint8_t v)
{
    if (i2c_write_reg(i2c_addr::ES8311, r, v) != ESP_OK) ESP_LOGW(TAG, "es8311 write %02x failed", r);
}

static uint8_t vol_reg(uint8_t v)
{
    if (v > s_cap) v = s_cap;
    if (v == 0) return 0;
    if (v > 100) v = 100;
    // 0.5 dB steps; map 1..100 to about -48 dB .. 0 dB (0xBF), perceptually even.
    int steps_below_0db = (100 - v) * 96 / 100;
    return (uint8_t)(0xBF - steps_below_0db);
}

// Pops: the speaker amp (NS4150B) has no enable line the firmware can reach, so it is always listening to the
// codec's output. Its loudest click is the output stage's DC level moving when the codec's analog side powers
// up or down. So: references up and settled before the DAC and the output stage connect; on the way down the
// reverse (output muted and disconnected first, then the DAC, then the references). The sound task only calls
// audio_power(false) after the I2S DMA has played silence, and keeps the codec on for a few seconds after the
// last sound, so this happens once after a pause, not after every key click.
static void codec_on()
{
    codec_write(0x00, 0x80);  // CSM power on
    codec_write(0x01, 0xB5);  // clock manager: MCLK = BCLK
    codec_write(0x02, 0x18);  // MULT_PRE = x8
    codec_write(0x32, 0x00);  // DAC volume: muted until everything is up
    codec_write(0x0D, 0x01);  // power up analog
    vTaskDelay(pdMS_TO_TICKS(10));  // references settle before the output connects
    codec_write(0x12, 0x00);  // power up DAC
    codec_write(0x37, 0x08);  // bypass DAC EQ
    codec_write(0x13, 0x10);  // enable output to HP drive
    codec_write(0x32, vol_reg(s_vol));
}

static void codec_off()
{
    codec_write(0x32, 0x00);  // mute first
    codec_write(0x13, 0x00);  // output stage off while the DAC and references still hold it at mid-level
    codec_write(0x12, 0x02);  // DAC power down
    vTaskDelay(pdMS_TO_TICKS(5));
    codec_write(0x0D, 0xFC);  // analog power down
    codec_write(0x00, 0x00);  // CSM off
}

// TX alone normally; TX+RX (full duplex, shared clocks) only while the mic runs: the RX DMA buffers cost ~6 KB.
// Call with s_lock held (or before anyone else can use the channels).
// duplex=false: TX only (speaker). duplex=true: the mic mode - RX only, as master (full duplex made the RX a
// slave and the ES8311's data came in misframed: 0/-1 most of the time, bit-shifted garbage sometimes).
// JANUS_MIC_DUPLEX=1 keeps TX+RX for the speaker->mic self test.
#ifndef JANUS_MIC_DUPLEX
#define JANUS_MIC_DUPLEX 0
#endif
static esp_err_t make_channels(bool duplex)
{
    if (s_rx) { i2s_del_channel(s_rx); s_rx = nullptr; }
    if (s_tx) { i2s_del_channel(s_tx); s_tx = nullptr; }
#if !JANUS_MIC_DUPLEX
    if (duplex) {
        i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
        cc.dma_desc_num = 4;
        cc.dma_frame_num = 256;
        esp_err_t err = i2s_new_channel(&cc, nullptr, &s_rx);
        if (err != ESP_OK) return err;
        i2s_std_config_t sc = {};
        sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(s_rate);
        sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
        sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
        sc.gpio_cfg.bclk = (gpio_num_t)pin::I2S_BCK;
        sc.gpio_cfg.ws = (gpio_num_t)pin::I2S_WS;
        sc.gpio_cfg.dout = I2S_GPIO_UNUSED;
        sc.gpio_cfg.din = (gpio_num_t)pin::I2S_DIN;
        return i2s_channel_init_std_mode(s_rx, &sc);
    }
#endif
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    cc.dma_desc_num = 6;
    cc.dma_frame_num = 256;
    cc.auto_clear = true;  // underrun -> silence, not a buzz
    esp_err_t err = i2s_new_channel(&cc, &s_tx, duplex ? &s_rx : nullptr);
    if (err != ESP_OK) return err;
    i2s_std_config_t sc = {};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(s_rate);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    sc.gpio_cfg.bclk = (gpio_num_t)pin::I2S_BCK;
    sc.gpio_cfg.ws = (gpio_num_t)pin::I2S_WS;
    sc.gpio_cfg.dout = (gpio_num_t)pin::I2S_DOUT;
    sc.gpio_cfg.din = duplex ? (gpio_num_t)pin::I2S_DIN : I2S_GPIO_UNUSED;
    err = i2s_channel_init_std_mode(s_tx, &sc);
    if (err == ESP_OK && duplex) err = i2s_channel_init_std_mode(s_rx, &sc);
    return err;
}

esp_err_t audio_init()
{
    if (s_tx) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    esp_err_t err = make_channels(false);
    if (err != ESP_OK) return err;
    if (board_info().codec_ok) codec_off();
    return ESP_OK;
}

static void mic_end_locked()  // RX off, back to TX only
{
    if (!s_mic) return;
    i2s_channel_disable(s_rx);
    if (s_tx) i2s_channel_disable(s_tx);
    s_mic = false;
    make_channels(false);
}

esp_err_t audio_power(bool on, uint32_t rate)
{
    if (!s_lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (on && s_mic) {  // the speaker wins (an alarm must ring): the mic stops, mic_read() returns 0 from now on
        codec_off();
        mic_end_locked();  // also brings the TX channel back
    }
    if (!s_tx) { xSemaphoreGive(s_lock); return ESP_ERR_INVALID_STATE; }
    if (on) {
        if (s_on && rate != s_rate) { i2s_channel_disable(s_tx); s_on = false; }
        if (!s_on) {
            if (rate != s_rate) {
                i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
                i2s_channel_reconfig_std_clock(s_tx, &clk);
                s_rate = rate;
            }
            err = i2s_channel_enable(s_tx);  // BCLK must run before the codec locks to it
            codec_on();
            s_on = true;
        }
    } else if (s_on) {
        codec_off();
        i2s_channel_disable(s_tx);
        s_on = false;
    }
    xSemaphoreGive(s_lock);
    return err;
}

uint32_t audio_rate() { return s_rate; }
bool audio_is_on() { return s_on; }

void audio_set_volume(uint8_t v)
{
    s_vol = v > 100 ? 100 : v;
    if (s_on) codec_write(0x32, vol_reg(s_vol));
}

uint8_t audio_volume() { return s_vol; }

void audio_set_cap(uint8_t max_vol)
{
    s_cap = max_vol > 100 ? 100 : max_vol;
    if (s_on) codec_write(0x32, vol_reg(s_vol));
}

size_t audio_write(const int16_t *stereo, size_t frames, TickType_t timeout)
{
    if (!s_on) return 0;
    size_t written = 0;
    i2s_channel_write(s_tx, stereo, frames * 4, &written, timeout);
    return written / 4;
}

// ---------------- microphone ----------------
// Codec settings from M5Unified's Cardputer ADV mic callback (MIT), PGA gain added.

static uint8_t pga_reg(int db)
{
    if (db < 0) db = 0;
    if (db > 30) db = 30;
    return (uint8_t)(0x10 | (db / 3));  // bits 5:4 = 01 (MIC1P/N), bits 3:0 = PGA gain, 3 dB steps (ES8311 REG14)
}

esp_err_t mic_start(uint32_t rate)
{
    if (!s_tx) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_on) { xSemaphoreGive(s_lock); return ESP_ERR_INVALID_STATE; }  // speaker busy
    esp_err_t err = ESP_OK;
    if (!s_mic) {
        s_rate = rate;
        err = make_channels(true);
        // Both directions run: in full duplex the clocks come up with TX. TX sends zeros (auto_clear, nobody
        // writes while s_on is false) and the DAC stays powered down, so nothing is heard.
        if (err == ESP_OK && s_tx) err = i2s_channel_enable(s_tx);
        if (err == ESP_OK) err = i2s_channel_enable(s_rx);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "mic start: %s", esp_err_to_name(err));
            if (s_rx) i2s_channel_disable(s_rx);
            if (s_tx) i2s_channel_disable(s_tx);
            make_channels(false);
        }  // RX as master drives BCLK/WS, which the codec locks to
        if (err == ESP_OK) {
#ifndef JANUS_MIC_INIT_FULL
#define JANUS_MIC_INIT_FULL 0
#endif
#if JANUS_MIC_INIT_FULL
            // Sequence after Espressif's esp-codec-dev ES8311 driver: reset, analog references up, ADC path on.
            codec_write(0x00, 0x1F);  // reset all
            vTaskDelay(pdMS_TO_TICKS(2));
            codec_write(0x00, 0x00);
            codec_write(0x00, 0x80);  // CSM power on, slave
            codec_write(0x01, 0xBF);  // MCLK = BCLK, all clocks on
            codec_write(0x02, 0x18);  // MULT_PRE x8 (BCLK = 32 fs -> 256 fs)
            codec_write(0x0A, 0x0C);  // ADC serial out: I2S, 16-bit words
            codec_write(0x0B, 0x00);
            codec_write(0x0C, 0x00);
            codec_write(0x10, 0x1F);  // analog references / bias up
            codec_write(0x11, 0x7F);
            codec_write(0x0D, 0x01);  // power up analog
            codec_write(0x0E, 0x02);  // PGA + ADC modulator on
            codec_write(0x0F, 0x44);
            codec_write(0x12, 0x02);  // DAC stays down
            codec_write(0x13, 0x00);
            codec_write(0x14, pga_reg(s_mic_gain_db));
            codec_write(0x15, 0x40);  // ADC ramp
            codec_write(0x16, 0x04);  // ADC scale (power-on value, as read back)
            codec_write(0x17, 0xBF);  // ADC volume 0 dB
            codec_write(0x1B, 0x0A);  // ADC HPF
            codec_write(0x1C, 0x6A);  // ADC EQ bypass, DC cancel
            codec_write(0x37, 0x08);
            codec_write(0x45, 0x00);
#else
            // M5Unified's Cardputer ADV mic set (MIT), unchanged
            codec_write(0x00, 0x80);  // CSM power on
            codec_write(0x01, 0xBA);  // MCLK = BCLK
            codec_write(0x02, 0x18);  // MULT_PRE
            codec_write(0x0D, 0x01);  // power up analog
            codec_write(0x0E, 0x02);  // enable PGA + ADC modulator
            codec_write(0x14, pga_reg(s_mic_gain_db));
            codec_write(0x17, 0xBF);  // ADC volume 0 dB
            codec_write(0x1C, 0x6A);  // ADC EQ bypass, DC cancel
#endif
            s_mic = true;
        }
    }
    xSemaphoreGive(s_lock);
    return err;
}

size_t mic_read(int16_t *mono, size_t max_samples, TickType_t timeout)
{
    if (!s_mic) return 0;
    // The slot is stereo (shared with the DAC); the codec sends the ADC on both halves. Read in small blocks.
    int16_t buf[128];
    size_t got = 0;
    TickType_t t0 = xTaskGetTickCount();
    while (got < max_samples) {
        size_t want = max_samples - got;
        if (want > 64) want = 64;
        size_t n = 0;
        TickType_t left = timeout - (xTaskGetTickCount() - t0);
        if ((int32_t)left <= 0) break;
        // Hold the lock per block: the speaker may tear the RX channel down at any moment (an alarm).
        // One block is 64 frames (4 ms at 16 kHz), so audio_power() never waits long.
        if (xSemaphoreTake(s_lock, left) != pdTRUE) break;
        if (!s_mic) { xSemaphoreGive(s_lock); break; }
        esp_err_t e = i2s_channel_read(s_rx, buf, want * 4, &n, pdMS_TO_TICKS(20));
        xSemaphoreGive(s_lock);
        for (size_t i = 0; i < n / 4; i++) mono[got++] = buf[i * 2];
        if (e != ESP_OK && e != ESP_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "mic read: %s", esp_err_to_name(e));
            break;
        }
        if (n == 0) vTaskDelay(1);  // DMA not ready yet: let the speaker task in
    }
    return got;
}

void mic_stop()
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_mic) {
        codec_write(0x0D, 0xFC);  // analog power down
        codec_write(0x0E, 0x6A);
        codec_write(0x00, 0x00);  // CSM off
        mic_end_locked();
    }
    xSemaphoreGive(s_lock);
}

bool mic_is_on() { return s_mic; }

void mic_set_gain(int db)
{
    s_mic_gain_db = db < 0 ? 0 : db > 30 ? 30 : db;
    if (s_mic) codec_write(0x14, pga_reg(s_mic_gain_db));
}

size_t mic_selftest(int16_t *lr, size_t frames, uint32_t tone_hz, uint8_t vol)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_mic || !s_tx) { xSemaphoreGive(s_lock); return 0; }  // needs the JANUS_MIC_DUPLEX=1 build
    codec_write(0x01, 0xBF);  // DAC + ADC clocks
    codec_write(0x12, 0x00);  // DAC on
    codec_write(0x13, 0x10);  // HP drive
    codec_write(0x37, 0x08);
    codec_write(0x32, vol_reg(vol));
    int16_t out[128], in[128];
    float ph = 0, dph = 2.0f * 3.14159265f * tone_hz / s_rate;
    size_t got = 0;
    while (got < frames) {
        for (int i = 0; i < 64; i++) {
            int16_t v = (int16_t)(sinf(ph) * 12000);
            ph += dph;
            if (ph > 6.2831853f) ph -= 6.2831853f;
            out[i * 2] = out[i * 2 + 1] = v;
        }
        size_t w = 0, n = 0;
        i2s_channel_write(s_tx, out, sizeof out, &w, pdMS_TO_TICKS(50));
        i2s_channel_read(s_rx, in, sizeof in, &n, pdMS_TO_TICKS(50));
        for (size_t i = 0; i < n / 4 && got < frames; i++, got++) {
            lr[got * 2] = in[i * 2];
            lr[got * 2 + 1] = in[i * 2 + 1];
        }
    }
    codec_write(0x32, 0x00);
    codec_write(0x12, 0x02);
    codec_write(0x13, 0x00);
    codec_write(0x01, 0xBA);
    xSemaphoreGive(s_lock);
    return got;
}

}  // namespace jx::hal
