// Simulator stand-ins for the hardware the Settings app touches (SIM_APPS=settings). Values are fixed and fake:
// the simulator only checks how the screens look and move.
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "jx_boot.h"
#include "jx_hal.h"
#include "jx_sysapps.h"
#include "jx_widgets.h"

const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t d = {"sim", "moth"};
    return &d;
}
size_t heap_caps_get_free_size(uint32_t) { return 90 * 1024; }
esp_err_t esp_read_mac(uint8_t *mac, esp_mac_type_t)
{
    static const uint8_t m[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    memcpy(mac, m, 6);
    return ESP_OK;
}

static jx_mailbox_t g_mb = {JX_MB_MAGIC, JX_APP_NONE, JX_APP_MOTH};
extern "C" jx_mailbox_t *jx_boot_mailbox(void) { return &g_mb; }
extern "C" const char *jx_app_name(jx_app_t a)
{
    switch (a) {
        case JX_APP_MENU: return "MENU";
        case JX_APP_SCHOOL: return "SCHOOL";
        case JX_APP_STUDIO: return "STUDIO";
        case JX_APP_MOTH: return "MOTH";
        default: return "?";
    }
}

namespace jx::hal {
void backlight_set(uint8_t, uint32_t) {}
void audio_set_volume(uint8_t) {}
Battery battery_read() { return Battery{3950, 76, false, false}; }
const char *sd_state_text() { return "Mounted"; }
}  // namespace jx::hal

namespace jx::sysapps {
// Wi-Fi needs the busy-screen worker task: the simulator shows a plain stand-in screen instead.
namespace {
class WifiStandIn : public ui::ListScreen {
public:
    WifiStandIn() : ui::ListScreen("Wi-Fi", 2) { add("(Wi-Fi is not simulated)", ui::ItemKind::Action, ui::IconId::Wifi); }
};
}  // namespace
ui::Screen *make_wifi() { return new WifiStandIn(); }
}  // namespace jx::sysapps
