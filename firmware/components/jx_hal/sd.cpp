// microSD over SPI2. Mount only: this code never formats the card (user rule).
#include "jx_hal.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"

namespace jx::hal {

static const char *TAG = "sd";
static sdmmc_card_t *s_card;
static SdState s_state = SdState::Unmounted;
static bool s_bus_ok;
static esp_err_t s_last_err;

SdState sd_mount()
{
    if (s_state == SdState::Mounted) return s_state;
    if (!s_bus_ok) {
        spi_bus_config_t bus = {};
        bus.mosi_io_num = pin::SD_MOSI;
        bus.miso_io_num = pin::SD_MISO;
        bus.sclk_io_num = pin::SD_SCK;
        bus.quadwp_io_num = -1;
        bus.quadhd_io_num = -1;
        bus.max_transfer_sz = 16 * 1024;
        esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            s_last_err = err;
            return s_state = SdState::Error;
        }
        s_bus_ok = true;
    }
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;  // 20 MHz; 25+ triggers an HS-mode check some cards fail over SPI
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = (gpio_num_t)pin::SD_CS;
    slot.host_id = SPI2_HOST;
    esp_vfs_fat_sdmmc_mount_config_t mc = {};
    mc.format_if_mount_failed = false;  // NEVER format the user's card
    mc.max_files = 4;  // each slot reserves a sector buffer in RAM
    mc.allocation_unit_size = 0;
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sd", &host, &slot, &mc, &s_card);
    s_last_err = err;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "mounted %s, %llu MB", s_card->cid.name,
                 (unsigned long long)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024));
        return s_state = SdState::Mounted;
    }
    s_card = nullptr;
    // ESP_FAIL = the card answered but has no readable FAT; timeouts = no card; anything else = card error.
    s_state = (err == ESP_ERR_TIMEOUT || err == ESP_ERR_NOT_FOUND) ? SdState::NoCard : SdState::Error;
    ESP_LOGW(TAG, "mount failed: %s", esp_err_to_name(err));
    return s_state;
}

void sd_unmount()
{
    if (s_state == SdState::Mounted && s_card) esp_vfs_fat_sdcard_unmount("/sd", s_card);
    s_card = nullptr;
    if (s_state == SdState::Mounted) s_state = SdState::Unmounted;
}

SdState sd_state() { return s_state; }

const char *sd_state_text()
{
    switch (s_state) {
        case SdState::Mounted: return "microSD ready";
        case SdState::NoCard: return "No microSD card found";
        case SdState::Error: return "microSD error: card not readable";
        default: return "microSD not mounted";
    }
}

bool sd_space(uint64_t *total, uint64_t *free_bytes)
{
    if (s_state != SdState::Mounted) return false;
    return esp_vfs_fat_info("/sd", total, free_bytes) == ESP_OK;
}

void *sd_card_handle() { return s_card; }

}  // namespace jx::hal
