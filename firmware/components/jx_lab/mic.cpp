// Microphone: thin wrapper over the HAL (the I2S unit and the codec are shared with the speaker, so the HAL owns them).
#include "jx_lab.h"
#include "jx_hal.h"
#include "jx_core.h"

namespace jx::lab {
esp_err_t mic_start(uint32_t rate)
{
    sound::release_codec(300);  // the speaker keeps the codec a few seconds after a key click; take it back
    return hal::mic_start(rate);
}
size_t mic_read(int16_t *mono, size_t n, uint32_t timeout_ms) { return hal::mic_read(mono, n, pdMS_TO_TICKS(timeout_ms)); }
void mic_stop() { hal::mic_stop(); }
bool mic_active() { return hal::mic_is_on(); }
void mic_set_gain(int db) { hal::mic_set_gain(db); }
}  // namespace jx::lab
