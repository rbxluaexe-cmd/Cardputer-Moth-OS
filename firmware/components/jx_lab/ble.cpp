// Bluetooth LE scanner (NimBLE, observer role only). Started and fully torn down on demand: the controller and host
// take ~45 KB of RAM while on, and none of it stays allocated after ble_stop().
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "jx_lab.h"
#include "jx_hal.h"
#include "jx_core.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#if CONFIG_BT_NIMBLE_ENABLED
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#endif

namespace jx::lab {

const char *ble_company_name(uint16_t c)
{
    switch (c) {
        case 0x004C: return "Apple";
        case 0x0006: return "Microsoft";
        case 0x0075: return "Samsung";
        case 0x00E0: return "Google";
        case 0x0087: return "Garmin";
        case 0x0059: return "Nordic";
        case 0x02E5: return "Espressif";
        case 0x012D: return "Sony";
        case 0x027D: return "Huawei";
        case 0x038F: return "Xiaomi";
        default: return nullptr;
    }
}

#if CONFIG_BT_NIMBLE_ENABLED
namespace {

const char *TAG = "lab.ble";
constexpr int kMax = 48;
constexpr uint32_t kForgetMs = 30000;
BleDev *s_dev;  // kMax entries, allocated by ble_start() and freed by ble_stop(): 2.5 KB only while scanning
int s_n;
SemaphoreHandle_t s_lock;
volatile BleState s_state = BleState::Off;
volatile bool s_host_running;
uint8_t s_own_addr_type;

void lock() { xSemaphoreTake(s_lock, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_lock); }

void note(const ble_gap_disc_desc &d)
{
    ble_hs_adv_fields f;
    bool parsed = ble_hs_adv_parse_fields(&f, d.data, d.length_data) == 0;
    uint8_t mac[6];
    for (int i = 0; i < 6; i++) mac[i] = d.addr.val[5 - i];  // NimBLE keeps it little-endian
    uint32_t now = hal::millis();
    lock();
    if (!s_dev) { unlock(); return; }
    int k = -1;
    for (int i = 0; i < s_n; i++)
        if (!memcmp(s_dev[i].mac, mac, 6)) { k = i; break; }
    if (k < 0) {
        if (s_n < kMax) k = s_n++;
        else {  // full: replace the one heard least recently
            k = 0;
            for (int i = 1; i < s_n; i++)
                if (s_dev[i].last_ms < s_dev[k].last_ms) k = i;
        }
        BleDev &n = s_dev[k];
        memset(&n, 0, sizeof n);
        memcpy(n.mac, mac, 6);
        n.company = 0xFFFF;
        n.first_ms = now;
        n.rssi_max = -128;
    }
    BleDev &v = s_dev[k];
    v.rssi = d.rssi;
    if (d.rssi > v.rssi_max) v.rssi_max = d.rssi;
    v.last_ms = now;
    if (v.seen < 0xFFFF) v.seen++;
    v.addr_random = d.addr.type != BLE_ADDR_PUBLIC;
    if (d.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND || d.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND)
        v.connectable = 1;
    if (parsed) {
        if (f.name && f.name_len) {
            size_t n = f.name_len < sizeof v.name - 1 ? f.name_len : sizeof v.name - 1;
            memcpy(v.name, f.name, n);
            v.name[n] = 0;
            for (size_t i = 0; i < n; i++)
                if ((uint8_t)v.name[i] < 0x20) v.name[i] = '?';
        }
        if (f.mfg_data && f.mfg_data_len >= 2) v.company = (uint16_t)(f.mfg_data[0] | (f.mfg_data[1] << 8));
        if (f.appearance_is_present) v.appearance = f.appearance;
    }
    unlock();
}

int gap_event(ble_gap_event *ev, void *)
{
    if (ev->type == BLE_GAP_EVENT_DISC) note(ev->disc);
    else if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE && s_state == BleState::Scanning) s_state = BleState::Error;
    return 0;
}

void on_sync()
{
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &s_own_addr_type) != 0) {
        s_state = BleState::Error;
        return;
    }
    ble_gap_disc_params p = {};
    p.passive = 0;            // active: ask for scan responses, which is where most names are
    p.filter_duplicates = 0;  // every advert, so the RSSI stays live
    p.itvl = 0x50;            // 50 ms
    p.window = 0x30;          // 30 ms (leaves the radio some idle time: less heat, less current)
    int rc = ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &p, gap_event, nullptr);
    s_state = rc == 0 ? BleState::Scanning : BleState::Error;
    if (rc) ESP_LOGE(TAG, "ble_gap_disc: %d", rc);
}

void on_reset(int reason) { ESP_LOGW(TAG, "host reset %d", reason); }

void free_devices()
{
    lock();
    free(s_dev);
    s_dev = nullptr;
    s_n = 0;
    unlock();
}

void host_task(void *)
{
    s_host_running = true;
    nimble_port_run();  // returns after nimble_port_stop()
    s_host_running = false;
    nimble_port_freertos_deinit();
}

}  // namespace

esp_err_t ble_start()
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (s_state == BleState::Scanning || s_state == BleState::Starting) return ESP_OK;
    if (s_state == BleState::Error) ble_stop();
    if (wifi::active()) return ESP_ERR_INVALID_STATE;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 70000 ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 24000)
        return ESP_ERR_NO_MEM;
    BleDev *dev = (BleDev *)calloc(kMax, sizeof(BleDev));
    if (!dev) return ESP_ERR_NO_MEM;
    lock();
    s_dev = dev;
    s_n = 0;
    unlock();
    s_state = BleState::Starting;
    esp_err_t e = nimble_port_init();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(e));
        s_state = BleState::Off;
        free_devices();
        return e;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "started, heap %u", (unsigned)esp_get_free_heap_size());
    return ESP_OK;
}

void ble_stop()
{
    if (s_state == BleState::Off) return;
    if (s_state == BleState::Scanning) ble_gap_disc_cancel();
    if (nimble_port_stop() == 0) {
        for (int i = 0; i < 100 && s_host_running; i++) vTaskDelay(pdMS_TO_TICKS(10));
        nimble_port_deinit();
    }
    s_state = BleState::Off;
    free_devices();
    ESP_LOGI(TAG, "stopped, heap %u", (unsigned)esp_get_free_heap_size());
}

BleState ble_state() { return s_state; }

int ble_results(BleDev *out, int max)
{
    if (!s_lock || !out || max <= 0) return 0;
    uint32_t now = hal::millis();
    lock();
    if (!s_dev) { unlock(); return 0; }
    for (int i = 0; i < s_n;) {  // forget the silent ones
        if (now - s_dev[i].last_ms > kForgetMs) s_dev[i] = s_dev[--s_n];
        else i++;
    }
    int n = s_n < max ? s_n : max;
    // copy the strongest n (selection: s_n is at most 48)
    bool used[kMax] = {};
    for (int k = 0; k < n; k++) {
        int best = -1;
        for (int i = 0; i < s_n; i++)
            if (!used[i] && (best < 0 || s_dev[i].rssi > s_dev[best].rssi)) best = i;
        used[best] = true;
        out[k] = s_dev[best];
    }
    unlock();
    return n;
}

void ble_clear()
{
    if (!s_lock) return;
    lock();
    s_n = 0;
    unlock();
}

#else  // Bluetooth not enabled in this app's sdkconfig (SCHOOL, MENU)

esp_err_t ble_start() { return ESP_ERR_NOT_SUPPORTED; }
void ble_stop() {}
BleState ble_state() { return BleState::Off; }
int ble_results(BleDev *, int) { return 0; }
void ble_clear() {}

#endif

}  // namespace jx::lab
