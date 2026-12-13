// Settings: thin wrapper over NVS namespace "janus".
#include "jx_core.h"
#include <string.h>
#include "jx_util.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "jx.settings";

namespace jx::settings {

static nvs_handle_t s_h;
static bool s_open;

esp_err_t init()
{
    if (s_open) return ESP_OK;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        // The partition still holds another firmware's data (or an unknown format): start clean.
        ESP_LOGW(TAG, "NVS needs erase (%s)", esp_err_to_name(err));
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_open("janus", NVS_READWRITE, &s_h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }
    s_open = true;
    return ESP_OK;
}

static bool ready()
{
    if (!s_open) init();
    return s_open;
}

int32_t get_i(const char *key, int32_t def)
{
    int32_t v;
    if (!ready() || strlen(key) > 15 || nvs_get_i32(s_h, key, &v) != ESP_OK) return def;
    return v;
}

void set_i(const char *key, int32_t v)
{
    if (!ready() || strlen(key) > 15) return;
    int32_t cur;
    if (nvs_get_i32(s_h, key, &cur) == ESP_OK && cur == v) return;  // spare the flash
    if (nvs_set_i32(s_h, key, v) == ESP_OK) nvs_commit(s_h);
}

size_t get_s(const char *key, char *out, size_t cap, const char *def)
{
    if (!out || !cap) return 0;
    size_t len = cap;
    if (ready() && strlen(key) <= 15 && nvs_get_str(s_h, key, out, &len) == ESP_OK) return len ? len - 1 : 0;
    if (!def) def = "";
    jx_cpy(out, cap, def);
    return strlen(out);
}

void set_s(const char *key, const char *v)
{
    if (!ready() || strlen(key) > 15 || !v) return;
    size_t len = 0;
    if (nvs_get_str(s_h, key, nullptr, &len) == ESP_OK && len == strlen(v) + 1) {
        char *cur = (char *)malloc(len);
        if (cur) {
            bool same = nvs_get_str(s_h, key, cur, &len) == ESP_OK && !strcmp(cur, v);
            free(cur);
            if (same) return;
        }
    }
    if (nvs_set_str(s_h, key, v) == ESP_OK) nvs_commit(s_h);
}

bool get_blob(const char *key, void *out, size_t len)
{
    if (!ready() || strlen(key) > 15) return false;
    size_t n = 0;
    if (nvs_get_blob(s_h, key, nullptr, &n) != ESP_OK || n != len) return false;
    return nvs_get_blob(s_h, key, out, &n) == ESP_OK;
}

void set_blob(const char *key, const void *data, size_t len)
{
    if (!ready() || strlen(key) > 15) return;
    if (nvs_set_blob(s_h, key, data, len) == ESP_OK) nvs_commit(s_h);
}

}  // namespace jx::settings
