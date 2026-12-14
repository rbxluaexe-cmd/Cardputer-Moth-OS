#include "jx_hal.h"
#include <string.h>
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "freertos/semphr.h"

namespace jx::hal {

static const char *TAG = "display";
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static uint16_t *s_fb;
static SemaphoreHandle_t s_done;   // counting: one give per finished color transfer
static int s_inflight;  // only touched by the drawing task
static uint32_t s_frames;
static uint8_t s_bl;

static constexpr int kRowsPerChunk = 34;  // 240*34*2 = 16320 bytes per DMA transaction

// display_push_changed(): a hash per framebuffer row of what the panel shows now.
static uint32_t s_row_hash[H];
static bool s_hash_ok;
static uint32_t s_hash_full_ms;  // last time every row was sent (a periodic full push heals any hash collision)

static bool IRAM_ATTR on_trans_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *)
{
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &hp);
    return hp == pdTRUE;
}

// Backlight: LEDC at 1 kHz, 12-bit. The RGB LED (G21) takes its power from this pin on the Cardputer ADV: at
// M5Stack's 256 Hz the off-gaps are long enough that the LED loses its colour; at 1 kHz (as Bruce does) it keeps
// it at any brightness above the floor below. Tested on the device. With the screen off the LED is unpowered.
static int s_bl_bits = 12;
static void bl_timer(uint32_t hz)
{
    s_bl_bits = hz <= 1000 ? 12 : hz <= 20000 ? 10 : 8;
    ledc_timer_config_t t = {};
    t.speed_mode = LEDC_LOW_SPEED_MODE;
    t.duty_resolution = (ledc_timer_bit_t)s_bl_bits;
    t.timer_num = LEDC_TIMER_3;
    t.freq_hz = hz;
    t.clk_cfg = LEDC_USE_APB_CLK;   // the same source at every frequency (LEDC timers cannot mix sources)
    esp_err_t e = ledc_timer_config(&t);
    if (e != ESP_OK) ESP_LOGW("display", "backlight %u Hz: %s", (unsigned)hz, esp_err_to_name(e));
}
static void bl_init()
{
    bl_timer(1000);   // 1 kHz like Bruce: short enough off-times that the RGB LED (powered from this pin) keeps its colour
    ledc_channel_config_t c = {};
    c.gpio_num = pin::LCD_BL;
    c.speed_mode = LEDC_LOW_SPEED_MODE;
    c.channel = LEDC_CHANNEL_7;
    c.timer_sel = LEDC_TIMER_3;
    c.duty = 0;
    ledc_channel_config(&c);
    ledc_fade_func_install(0);
}

static uint32_t bl_duty(uint8_t level)
{
    if (level == 0) return 0;
    // Perceptual curve; the panel's LED driver needs ~6% duty to light at all (M5: offset 16/255).
    float x = level / 255.0f;
    // At 1 kHz the panel's backlight driver needs about 30% duty to start each pulse (measured: below that the screen
    // stays black), the same floor Bruce uses on this board (pwm_min 75 of 255).
    float d = 0.30f + 0.70f * x * x;
    if (level == 255) return 1u << s_bl_bits;   // full duty: the pin stays high (the RGB LED's power, too)
    return (uint32_t)(d * (float)((1u << s_bl_bits) - 1));
}

void backlight_set(uint8_t level, uint32_t fade_ms)
{
    s_bl = level;
    uint32_t duty = bl_duty(level);
    if (fade_ms == 0) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
    } else {
        ledc_set_fade_with_time(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, duty, fade_ms);
        ledc_fade_start(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, LEDC_FADE_NO_WAIT);
    }
}

uint8_t backlight_get() { return s_bl; }


esp_err_t display_init()
{
    if (s_panel) return ESP_OK;
    s_done = xSemaphoreCreateCounting(16, 0);
    s_fb = (uint16_t *)heap_caps_calloc(W * H, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_fb) return ESP_ERR_NO_MEM;
    gpio_hold_dis((gpio_num_t)pin::LCD_BL);  // was held low through deep sleep
    bl_init();

    spi_bus_config_t bus = {};
    bus.mosi_io_num = pin::LCD_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = pin::LCD_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = W * kRowsPerChunk * 2;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io = {};
    io.cs_gpio_num = pin::LCD_CS;
    io.dc_gpio_num = pin::LCD_DC;
    io.spi_mode = 0;
    io.pclk_hz = 40 * 1000 * 1000;
    io.trans_queue_depth = 8;
    io.on_color_trans_done = on_trans_done;
    io.lcd_cmd_bits = 8;
    io.lcd_param_bits = 8;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &io, &s_io));

    esp_lcd_panel_dev_config_t pc = {};
    pc.reset_gpio_num = pin::LCD_RST;
    pc.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    pc.bits_per_pixel = 16;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(s_io, &pc, &s_panel));
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_invert_color(s_panel, true);
    // Landscape: 135x240 portrait panel at (52,40) in 240x320 ST7789 RAM -> MV|MX with gap (40,53).
    esp_lcd_panel_swap_xy(s_panel, true);
    esp_lcd_panel_mirror(s_panel, true, false);
    esp_lcd_panel_set_gap(s_panel, 40, 53);
    // Clear panel RAM before turning it on so no garbage flashes.
    memset(s_fb, 0, W * H * 2);
    display_push_rows(0, H);
    display_wait();
    esp_lcd_panel_disp_on_off(s_panel, true);
    ESP_LOGI(TAG, "ST7789 240x135 @40MHz ready");
    return ESP_OK;
}

uint16_t *framebuffer() { return s_fb; }

static void push_fb_rows(int y0, int y1)
{
    for (int y = y0; y < y1; y += kRowsPerChunk) {
        int ye = y + kRowsPerChunk < y1 ? y + kRowsPerChunk : y1;
        s_inflight++;
        esp_lcd_panel_draw_bitmap(s_panel, 0, y, W, ye, s_fb + y * W);
    }
}

void display_push_rows(int y0, int y1)
{
    if (!s_panel) return;
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    s_hash_ok = false;  // the caller may have drawn anything (a game, the 3D console)
    push_fb_rows(y0, y1);
    s_frames++;
}

static inline uint32_t row_hash(const uint16_t *row)
{
    const uint32_t *p = (const uint32_t *)row;  // the framebuffer is 4-byte aligned and W is even
    uint32_t h = 2166136261u;
    for (int i = 0; i < W / 2; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

int display_push_changed(int y0, int y1)
{
    if (!s_panel) return 0;
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    bool all = !s_hash_ok || now - s_hash_full_ms > 2000;
    if (all) { y0 = 0; y1 = H; s_hash_full_ms = now; }
    int sent = 0, run0 = -1, gap = 0;
    for (int y = y0; y < y1; y++) {
        uint32_t h = row_hash(s_fb + y * W);
        bool changed = all || h != s_row_hash[y];
        s_row_hash[y] = h;
        if (changed) {
            if (run0 < 0) run0 = y;
            gap = 0;
        } else if (run0 >= 0 && ++gap > 3) {  // short gaps are cheaper to send than a new transaction
            push_fb_rows(run0, y - gap + 1);
            sent += y - gap + 1 - run0;
            run0 = -1;
        }
    }
    if (run0 >= 0) {
        int ye = y1 - gap;
        push_fb_rows(run0, ye);
        sent += ye - run0;
    }
    s_hash_ok = true;
    if (sent) s_frames++;
    return sent;
}

void display_push_buf(int y0, int y1, const uint16_t *rows)
{
    if (!s_panel || !rows) return;
    s_hash_ok = false;
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    // Count finished pushes now (without waiting): a game pushes 10 bands a frame and calls display_wait() only at
    // the end, so the done-semaphore (max 16) would overflow and the count would drift.
    while (s_inflight > 0 && xSemaphoreTake(s_done, 0) == pdTRUE) s_inflight--;
    for (int y = y0; y < y1; y += kRowsPerChunk) {
        int ye = y + kRowsPerChunk < y1 ? y + kRowsPerChunk : y1;
        s_inflight++;
        esp_lcd_panel_draw_bitmap(s_panel, 0, y, W, ye, rows + (size_t)(y - y0) * W);
    }
    if (y1 >= H) s_frames++;  // the bottom band ends a frame (display_frames() keeps counting during a game)
}

void display_wait()
{
    while (s_inflight > 0) {
        if (xSemaphoreTake(s_done, pdMS_TO_TICKS(100)) == pdTRUE) s_inflight--;
        else { ESP_LOGW(TAG, "push timeout"); s_inflight = 0; }
    }
}

void display_sleep(bool sleep)
{
    if (!s_panel) return;
    display_wait();
    if (sleep) {
        backlight_set(0);
        esp_lcd_panel_disp_on_off(s_panel, false);
        esp_lcd_panel_disp_sleep(s_panel, true);
    } else {
        esp_lcd_panel_disp_sleep(s_panel, false);
        esp_lcd_panel_disp_on_off(s_panel, true);
    }
}

uint32_t display_frames() { return s_frames; }

}  // namespace jx::hal
