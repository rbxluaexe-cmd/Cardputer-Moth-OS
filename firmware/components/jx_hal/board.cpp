#include "jx_hal.h"
#include <string.h>
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"

namespace jx::hal {

static const char *TAG = "board";
static i2c_master_bus_handle_t s_bus;
static BoardInfo s_info;

struct Dev { uint8_t addr; i2c_master_dev_handle_t h; };
static Dev s_devs[4];
static int s_ndevs;

static i2c_master_dev_handle_t dev_for(uint8_t addr)
{
    for (int i = 0; i < s_ndevs; i++)
        if (s_devs[i].addr == addr) return s_devs[i].h;
    if (s_ndevs >= 4 || !s_bus) return nullptr;
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = addr;
    dc.scl_speed_hz = 400000;
    i2c_master_dev_handle_t h = nullptr;
    if (i2c_master_bus_add_device(s_bus, &dc, &h) != ESP_OK) return nullptr;
    s_devs[s_ndevs++] = {addr, h};
    return h;
}

esp_err_t i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    auto h = dev_for(addr);
    if (!h) return ESP_ERR_INVALID_STATE;
    uint8_t b[2] = {reg, val};
    return i2c_master_transmit(h, b, 2, 50);
}

esp_err_t i2c_write_regs(uint8_t addr, uint8_t reg, const uint8_t *data, size_t n)
{
    auto h = dev_for(addr);
    if (!h) return ESP_ERR_INVALID_STATE;
    i2c_master_transmit_multi_buffer_info_t parts[2] = {{&reg, 1}, {data, n}};
    return i2c_master_multi_buffer_transmit(h, parts, 2, 100 + (int)(n / 32));  // ~25 us per byte at 400 kHz
}

esp_err_t i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *out, size_t n)
{
    auto h = dev_for(addr);
    if (!h) return ESP_ERR_INVALID_STATE;
    return i2c_master_transmit_receive(h, &reg, 1, out, n, 50);
}

esp_err_t board_init()
{
    if (s_bus) return ESP_OK;
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = (gpio_num_t)pin::I2C_SDA;
    bc.scl_io_num = (gpio_num_t)pin::I2C_SCL;
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    esp_err_t err = i2c_new_master_bus(&bc, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    s_info.kbd_ok = i2c_master_probe(s_bus, i2c_addr::TCA8418, 20) == ESP_OK;
    s_info.codec_ok = i2c_master_probe(s_bus, i2c_addr::ES8311, 20) == ESP_OK;
    s_info.imu_ok = i2c_master_probe(s_bus, i2c_addr::BMI270, 20) == ESP_OK;
    strcpy(s_info.variant, s_info.kbd_ok ? "Cardputer ADV" : "unknown (no TCA8418)");
    ESP_LOGI(TAG, "%s: kbd=%d codec=%d imu=%d", s_info.variant, s_info.kbd_ok, s_info.codec_ok, s_info.imu_ok);
    return ESP_OK;
}

const BoardInfo &board_info() { return s_info; }

uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }

}  // namespace jx::hal
