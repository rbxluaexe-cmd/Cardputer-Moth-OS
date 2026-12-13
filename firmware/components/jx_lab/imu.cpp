// BMI270 accelerometer + gyroscope. Init sequence after Bosch's SensorAPI / M5Unified's BMI270_Class (MIT).
#include "jx_lab.h"
#include "jx_hal.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace jx::lab {
namespace {
#include "bmi270_config.inc"

const char *TAG = "lab.imu";
constexpr uint8_t A = hal::i2c_addr::BMI270;
enum : uint8_t {
    CHIP_ID = 0x00, ACC_X = 0x0C, INTERNAL_STATUS = 0x21, TEMP0 = 0x22, ACC_CONF = 0x40, ACC_RANGE = 0x41,
    GYR_CONF = 0x42, GYR_RANGE = 0x43, INIT_CTRL = 0x59, INIT_ADDR0 = 0x5B, INIT_DATA = 0x5E, PWR_CONF = 0x7C,
    PWR_CTRL = 0x7D, CMD = 0x7E,
};
bool s_on;

uint8_t rd8(uint8_t r)
{
    uint8_t v = 0;
    hal::i2c_read_regs(A, r, &v, 1);
    return v;
}
bool wr8(uint8_t r, uint8_t v) { return hal::i2c_write_reg(A, r, v) == ESP_OK; }
}  // namespace

esp_err_t imu_start()
{
    if (s_on) return ESP_OK;
    if (!hal::board_info().imu_ok) return ESP_ERR_NOT_FOUND;
    if (rd8(CHIP_ID) != 0x24 && rd8(CHIP_ID) != 0x24) return ESP_ERR_NOT_FOUND;
    wr8(CMD, 0xB6);  // soft reset
    vTaskDelay(pdMS_TO_TICKS(3));
    rd8(CHIP_ID);    // first access after reset switches the interface back to I2C
    wr8(PWR_CONF, 0x00);  // advanced power save off (needed for the upload)
    vTaskDelay(pdMS_TO_TICKS(1));
    wr8(INIT_CTRL, 0x00);
    // Upload in 256-byte bursts: one 8 KB transfer would hold the shared I2C bus (keyboard!) for ~200 ms.
    bool ok = true;
    for (size_t off = 0; ok && off < sizeof bmi270_config_file; off += 256) {
        uint8_t ad[2] = {(uint8_t)((off / 2) & 0x0F), (uint8_t)((off / 2) >> 4)};
        ok = hal::i2c_write_regs(A, INIT_ADDR0, ad, 2) == ESP_OK &&
             hal::i2c_write_regs(A, INIT_DATA, bmi270_config_file + off, 256) == ESP_OK;
    }
    wr8(INIT_CTRL, 0x01);
    if (!ok) { ESP_LOGE(TAG, "config upload failed"); return ESP_FAIL; }
    uint8_t st = 0;
    for (int i = 0; i < 30 && (st & 0x0F) != 0x01; i++) {  // 0x01 = init OK (Bosch: max 20 ms)
        vTaskDelay(pdMS_TO_TICKS(2));
        st = rd8(INTERNAL_STATUS);
    }
    if ((st & 0x0F) != 0x01) { ESP_LOGE(TAG, "init status 0x%02x", st); return ESP_FAIL; }
    wr8(ACC_CONF, 0xA8);   // 100 Hz, normal averaging, performance mode
    wr8(ACC_RANGE, 0x02);  // ±8 g
    wr8(GYR_CONF, 0xA9);   // 200 Hz, performance mode
    wr8(GYR_RANGE, 0x00);  // ±2000 dps
    wr8(PWR_CTRL, 0x0E);   // temperature + accel + gyro on
    vTaskDelay(pdMS_TO_TICKS(50));  // gyro start-up (Bosch: 45 ms)
    s_on = true;
    ESP_LOGI(TAG, "started");
    return ESP_OK;
}

void imu_stop()
{
    if (!s_on) return;
    wr8(PWR_CTRL, 0x00);
    wr8(PWR_CONF, 0x03);  // advanced power save: a few uA
    s_on = false;
}

bool imu_read(Imu *o)
{
    if (!s_on || !o) return false;
    int16_t v[6];
    if (hal::i2c_read_regs(A, ACC_X, (uint8_t *)v, 12) != ESP_OK) return false;  // acc xyz, gyr xyz (LE)
    o->ax = v[0] * (8.0f / 32768.0f);
    o->ay = v[1] * (8.0f / 32768.0f);
    o->az = v[2] * (8.0f / 32768.0f);
    o->gx = v[3] * (2000.0f / 32768.0f);
    o->gy = v[4] * (2000.0f / 32768.0f);
    o->gz = v[5] * (2000.0f / 32768.0f);
    int16_t t = 0;
    if (hal::i2c_read_regs(A, TEMP0, (uint8_t *)&t, 2) == ESP_OK && t != (int16_t)0x8000)
        o->temp_c = 23.0f + t / 512.0f;
    return true;
}

}  // namespace jx::lab
