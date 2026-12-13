// Wi-Fi station + SNTP. Lazy: nothing is allocated until start(); stop() gives all RAM back.
#include "jx_core.h"
#include <string.h>
#include "jx_util.h"
#include <stdlib.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_sntp.h"
#include "jx_hal.h"

static const char *TAG = "jx.wifi";

namespace jx::wifi {

static constexpr int kMaxSaved = 5;
struct Saved { char ssid[33]; char pass[64]; };
struct SavedBlob { uint8_t version; uint8_t n; Saved nets[kMaxSaved]; };

enum : uint32_t { B_GOT_IP = 1, B_FAIL = 2, B_SCAN = 4 };

static SemaphoreHandle_t s_mtx;
static EventGroupHandle_t s_ev;
static esp_netif_t *s_netif;
static bool s_started;
static volatile State s_state = State::Off;
static volatile int s_reason;       // last disconnect reason
static volatile bool s_connecting;
static int s_retries;
static char s_text[48] = "Not connected";
static char s_cur_ssid[33];
static esp_event_handler_instance_t s_h_wifi, s_h_ip;

static void set_text(const char *t) { snprintf(s_text, sizeof s_text, "%s", t); }

static const char *reason_text(int r)
{
    switch (r) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "Network not found";
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_AUTH_EXPIRE:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE:
        case WIFI_REASON_802_1X_AUTH_FAILED:
        case WIFI_REASON_GROUP_KEY_UPDATE_TIMEOUT: return "Wrong password";
        case WIFI_REASON_ASSOC_FAIL:
        case WIFI_REASON_ASSOC_TOOMANY: return "Router refused the connection";
        case WIFI_REASON_BEACON_TIMEOUT: return "Signal lost";
        case WIFI_REASON_CONNECTION_FAIL: return "Connection failed";
        case WIFI_REASON_AP_INITIATED:
        case WIFI_REASON_AUTH_LEAVE:
        case WIFI_REASON_ASSOC_LEAVE: return "Disconnected by router";
        default: return "Could not connect";
    }
}

static bool is_final_reason(int r)
{
    switch (r) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
        case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE: return true;
        default: return false;
    }
}

static void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_SCAN_DONE) {
            xEventGroupSetBits(s_ev, B_SCAN);
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            int r = ((wifi_event_sta_disconnected_t *)data)->reason;
            s_reason = r;
            if (s_connecting) {
                if (is_final_reason(r) || ++s_retries > 2) {
                    s_state = State::Failed;
                    set_text(reason_text(r));
                    xEventGroupSetBits(s_ev, B_FAIL);
                } else {
                    esp_wifi_connect();
                }
            } else if (s_state == State::Connected) {
                s_state = State::Failed;
                set_text("Connection lost");
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_state = State::Connected;
        snprintf(s_text, sizeof s_text, "Connected to %.30s", s_cur_ssid);
        xEventGroupSetBits(s_ev, B_GOT_IP);
    }
}

static void lock()
{
    if (!s_mtx) s_mtx = xSemaphoreCreateRecursiveMutex();
    xSemaphoreTakeRecursive(s_mtx, portMAX_DELAY);
}
static void unlock() { xSemaphoreGiveRecursive(s_mtx); }

struct Lock { Lock() { lock(); } ~Lock() { unlock(); } };

static void teardown();

// The network stack and the default event loop are never torn down. Creating them at boot puts their
// allocations at the start of the heap instead of in the middle of it later (fragmentation).
void preinit()
{
    Lock l;
    if (!s_ev) s_ev = xEventGroupCreate();
    esp_netif_init();
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) ESP_LOGW(TAG, "event loop: %s", esp_err_to_name(e));
}

esp_err_t start()
{
    Lock l;
    if (s_started) return ESP_OK;
    // The driver takes ~50 KB. Without this check a scan while music played left 8.7 KB free (stress test
    // 2026-12-13): refuse instead of starving everything else.
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 64000 ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 16000) {
        set_text("Not enough memory for Wi-Fi");
        s_state = State::Failed;
        return ESP_ERR_NO_MEM;
    }
    if (!s_ev) s_ev = xEventGroupCreate();
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    s_netif = esp_netif_create_default_wifi_sta();
    if (!s_netif) { set_text("Wi-Fi unavailable"); return ESP_FAIL; }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    // Trim buffers: this is a light client (NTP, sync), not a throughput link. Saves ~15 KB.
    cfg.static_rx_buf_num = 6;
    cfg.dynamic_rx_buf_num = 12;
    cfg.dynamic_tx_buf_num = 12;
    cfg.ampdu_rx_enable = 0;
    cfg.ampdu_tx_enable = 0;
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init: %s", esp_err_to_name(err));
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = nullptr;
        set_text(err == ESP_ERR_NO_MEM ? "Not enough memory for Wi-Fi" : "Wi-Fi unavailable");
        s_state = State::Failed;
        return err;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &s_h_wifi);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr, &s_h_ip);
    esp_wifi_set_mode(WIFI_MODE_STA);
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start: %s", esp_err_to_name(err));
        teardown();
        set_text("Wi-Fi unavailable");
        s_state = State::Failed;
        return err;
    }
    s_started = true;
    s_state = State::Off;
    s_cur_ssid[0] = 0;
    set_text("Not connected");
    ESP_LOGI(TAG, "started, free heap %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

static void teardown()
{
    if (esp_sntp_enabled()) esp_sntp_stop();
    s_connecting = false;
    if (s_h_wifi) { esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_h_wifi); s_h_wifi = nullptr; }
    if (s_h_ip) { esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_h_ip); s_h_ip = nullptr; }
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();
    if (s_netif) { esp_netif_destroy_default_wifi(s_netif); s_netif = nullptr; }
    s_started = false;
    s_state = State::Off;
    s_cur_ssid[0] = 0;
}

void stop()
{
    Lock l;
    if (!s_started) { s_state = State::Off; set_text("Not connected"); return; }
    teardown();
    set_text("Not connected");
    ESP_LOGI(TAG, "stopped, free heap %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

bool active() { return s_started; }
State state() { return s_state; }
const char *state_text() { return s_text; }
int last_reason() { return s_reason; }

// ---------------- saved networks ----------------
static bool load_saved(SavedBlob *b)
{
    memset(b, 0, sizeof *b);
    if (settings::get_blob("wifi_nets", b, sizeof *b) && b->version == 1 && b->n <= kMaxSaved) return true;
    memset(b, 0, sizeof *b);
    b->version = 1;
    return false;
}

static void store_saved(const char *ssid, const char *pass)
{
    SavedBlob *b = (SavedBlob *)calloc(1, sizeof *b);
    if (!b) return;
    load_saved(b);
    int idx = -1;
    for (int i = 0; i < b->n; i++)
        if (!strcmp(b->nets[i].ssid, ssid)) { idx = i; break; }
    if (idx < 0) idx = b->n < kMaxSaved ? b->n++ : kMaxSaved - 1;  // drop the oldest when full
    for (int i = idx; i > 0; i--) b->nets[i] = b->nets[i - 1];     // most recent first
    memset(&b->nets[0], 0, sizeof(Saved));
    jx_cpy(b->nets[0].ssid, 33, ssid);
    jx_cpy(b->nets[0].pass, 64, pass);
    settings::set_blob("wifi_nets", b, sizeof *b);
    free(b);
}

int saved(char (*ssids)[33], int max)
{
    SavedBlob *b = (SavedBlob *)calloc(1, sizeof *b);
    if (!b) return 0;
    load_saved(b);
    int n = 0;
    for (int i = 0; i < b->n && n < max; i++) { memcpy(ssids[n], b->nets[i].ssid, 33); n++; }
    free(b);
    return n;
}

void forget(const char *ssid)
{
    SavedBlob *b = (SavedBlob *)calloc(1, sizeof *b);
    if (!b) return;
    load_saved(b);
    for (int i = 0; i < b->n; i++) {
        if (strcmp(b->nets[i].ssid, ssid)) continue;
        for (int k = i; k < b->n - 1; k++) b->nets[k] = b->nets[k + 1];
        memset(&b->nets[--b->n], 0, sizeof(Saved));
        settings::set_blob("wifi_nets", b, sizeof *b);
        break;
    }
    free(b);
}

// ---------------- scan ----------------
int scan(Ap *out, int max, uint32_t timeout_ms)
{
    Lock l;
    if (!out || max <= 0) return 0;
    if (start() != ESP_OK) return 0;
    State prev = s_state;
    char keep[sizeof s_text];
    strcpy(keep, s_text);
    s_state = State::Scanning;
    set_text("Scanning...");
    xEventGroupClearBits(s_ev, B_SCAN);
    wifi_scan_config_t sc = {};
    sc.show_hidden = false;
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    sc.scan_time.active.min = 80;
    sc.scan_time.active.max = 160;
    int count = 0;
    if (esp_wifi_scan_start(&sc, false) == ESP_OK) {
        EventBits_t bits = xEventGroupWaitBits(s_ev, B_SCAN, pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
        if (!(bits & B_SCAN)) esp_wifi_scan_stop();
        uint16_t n = 0;
        esp_wifi_scan_get_ap_num(&n);
        if (n > 32) n = 32;
        wifi_ap_record_t *recs = n ? (wifi_ap_record_t *)calloc(n, sizeof(wifi_ap_record_t)) : nullptr;
        if (recs) {
            esp_wifi_scan_get_ap_records(&n, recs);
            SavedBlob *sb = (SavedBlob *)calloc(1, sizeof *sb);
            if (sb) load_saved(sb);
            for (int i = 0; i < n; i++) {
                const char *ssid = (const char *)recs[i].ssid;
                if (!ssid[0]) continue;
                int dup = -1;
                for (int k = 0; k < count; k++)
                    if (!strcmp(out[k].ssid, ssid)) { dup = k; break; }
                if (dup >= 0) {
                    if (recs[i].rssi > out[dup].rssi) {
                        out[dup].rssi = recs[i].rssi;
                        out[dup].auth = recs[i].authmode;
                        out[dup].channel = recs[i].primary;
                    }
                    continue;
                }
                if (count >= max) continue;
                Ap &a = out[count++];
                memset(&a, 0, sizeof a);
                jx_cpy(a.ssid, 33, ssid);
                a.rssi = recs[i].rssi;
                a.auth = recs[i].authmode;
                a.channel = recs[i].primary;
                if (sb)
                    for (int k = 0; k < sb->n; k++)
                        if (!strcmp(sb->nets[k].ssid, ssid)) { a.saved = true; break; }
            }
            free(sb);
            free(recs);
            for (int i = 1; i < count; i++) {  // insertion sort, strongest first
                Ap t = out[i];
                int k = i - 1;
                while (k >= 0 && out[k].rssi < t.rssi) { out[k + 1] = out[k]; k--; }
                out[k + 1] = t;
            }
        }
    } else {
        ESP_LOGW(TAG, "scan_start failed");
    }
    s_state = prev;
    set_text(keep);
    return count;
}

// ---------------- connect ----------------
static esp_err_t connect_once(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    wifi_config_t wc = {};
    jx_cpy((char *)wc.sta.ssid, sizeof wc.sta.ssid, ssid);
    jx_cpy((char *)wc.sta.password, sizeof wc.sta.password, pass);
    wc.sta.threshold.authmode = (pass && pass[0]) ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    s_connecting = false;
    esp_wifi_disconnect();
    xEventGroupClearBits(s_ev, B_GOT_IP | B_FAIL);
    s_reason = 0;
    s_retries = 0;
    jx_cpy(s_cur_ssid, sizeof s_cur_ssid, ssid);
    s_state = State::Connecting;
    snprintf(s_text, sizeof s_text, "Connecting to %.28s...", ssid);
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err == ESP_OK) {
        s_connecting = true;
        err = esp_wifi_connect();
    }
    if (err != ESP_OK) {
        s_connecting = false;
        s_state = State::Failed;
        set_text("Could not connect");
        return err;
    }
    EventBits_t bits = xEventGroupWaitBits(s_ev, B_GOT_IP | B_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    s_connecting = false;
    if (bits & B_GOT_IP) return ESP_OK;
    esp_wifi_disconnect();
    if (!(bits & B_FAIL)) {  // plain timeout
        s_state = State::Failed;
        if (s_reason) set_text(reason_text(s_reason));
        else set_text("Timed out");
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t connect(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    Lock l;
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    esp_err_t err = start();
    if (err != ESP_OK) return err;
    err = connect_once(ssid, pass, timeout_ms);
    if (err == ESP_OK) store_saved(ssid, pass);
    return err;
}

esp_err_t connect_saved(uint32_t timeout_ms)
{
    Lock l;
    esp_err_t err = start();
    if (err != ESP_OK) return err;
    if (s_state == State::Connected) return ESP_OK;
    SavedBlob *sb = (SavedBlob *)calloc(1, sizeof *sb);
    if (!sb) return ESP_ERR_NO_MEM;
    load_saved(sb);
    if (!sb->n) {
        free(sb);
        s_state = State::Failed;
        set_text("No saved networks");
        return ESP_ERR_NOT_FOUND;
    }
    // Order: those seen in a scan, strongest first. If the scan sees none, report "not found" quickly.
    int order[kMaxSaved], nord = 0;
    int8_t rssi[kMaxSaved];
    Ap *aps = (Ap *)malloc(sizeof(Ap) * 20);
    uint32_t t0 = jx::hal::millis();
    if (aps) {
        int n = scan(aps, 20, 5000);
        for (int i = 0; i < sb->n; i++) {
            for (int k = 0; k < n; k++) {
                if (strcmp(aps[k].ssid, sb->nets[i].ssid)) continue;
                int p = nord++;
                while (p > 0 && rssi[p - 1] < aps[k].rssi) { order[p] = order[p - 1]; rssi[p] = rssi[p - 1]; p--; }
                order[p] = i;
                rssi[p] = aps[k].rssi;
                break;
            }
        }
        free(aps);
    } else {  // no memory for the scan list: try everything in saved order
        for (int i = 0; i < sb->n; i++) order[nord++] = i;
    }
    if (!nord) {
        free(sb);
        s_state = State::Failed;
        set_text("Network not found");
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err2 = ESP_ERR_TIMEOUT;
    for (int i = 0; i < nord; i++) {
        uint32_t el = jx::hal::millis() - t0;
        if (el + 2000 > timeout_ms && i > 0) break;
        uint32_t left = el < timeout_ms ? timeout_ms - el : 2000;
        err2 = connect_once(sb->nets[order[i]].ssid, sb->nets[order[i]].pass, left < 2000 ? 2000 : left);
        if (err2 == ESP_OK) {
            Saved top = sb->nets[order[i]];
            store_saved(top.ssid, top.pass);  // move to front
            break;
        }
    }
    free(sb);
    return err2;
}

// ---------------- SNTP ----------------
static bool sntp_wait(const char *server, uint32_t ms)
{
    if (esp_sntp_enabled()) esp_sntp_stop();
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, server);
    sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
    esp_sntp_init();
    uint32_t t0 = jx::hal::millis();
    bool ok = false;
    while (jx::hal::millis() - t0 < ms) {
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) { ok = true; break; }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    esp_sntp_stop();
    return ok;
}

esp_err_t sync_time(uint32_t timeout_ms)
{
    Lock l;
    uint32_t t0 = jx::hal::millis();
    bool own_start = !s_started;
    bool own_conn = false;
    esp_err_t err = start();
    if (err != ESP_OK) return err;
    if (s_state != State::Connected) {
        uint32_t cto = timeout_ms > 8000 ? (timeout_ms * 6) / 10 : timeout_ms / 2;
        err = connect_saved(cto);
        own_conn = true;
    } else {
        err = ESP_OK;
    }
    if (err == ESP_OK) {
        uint32_t used = jx::hal::millis() - t0;
        uint32_t left = used < timeout_ms ? timeout_ms - used : 0;
        bool ok = left > 1000 && sntp_wait("pool.ntp.org", left / 2);
        if (!ok) {
            used = jx::hal::millis() - t0;
            left = used < timeout_ms ? timeout_ms - used : 0;
            ok = left > 500 && sntp_wait("time.google.com", left);
        }
        if (ok) {
            clock::set(time(nullptr), "wifi");
            set_text("Time synced");
            err = ESP_OK;
        } else {
            set_text("Time server not reachable");
            s_state = State::Failed;
            err = ESP_ERR_TIMEOUT;
        }
    }
    char keep[sizeof s_text];
    strcpy(keep, s_text);
    State keep_state = s_state;
    if (own_start) {
        stop();
    } else if (own_conn) {
        s_connecting = false;
        esp_wifi_disconnect();
    }
    if (own_start || own_conn) { set_text(keep); s_state = keep_state == State::Connected ? State::Off : keep_state; }
    return err;
}

}  // namespace jx::wifi
