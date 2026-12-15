// TCA8418 keyboard (Cardputer ADV). The chip scans the 7x8 matrix in hardware and queues up to
// 10 events in a FIFO; INT (G11, open-drain, active low) tells us to read them.
#include "jx_hal.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"

namespace jx::hal {

static const char *TAG = "kbd";

namespace reg {
constexpr uint8_t CFG = 0x01, INT_STAT = 0x02, KEY_LCK_EC = 0x03, KEY_EVENT_A = 0x04;
constexpr uint8_t KP_GPIO1 = 0x1D, KP_GPIO2 = 0x1E, KP_GPIO3 = 0x1F;
}

// Layout as printed: 4 rows x 14 columns. {base, shifted}. Modifiers are Key codes.
struct KeyDef { uint16_t base; char shifted; };
static const KeyDef kMap[4][14] = {
    {{'`', '~'}, {'1', '!'}, {'2', '@'}, {'3', '#'}, {'4', '$'}, {'5', '%'}, {'6', '^'}, {'7', '&'},
     {'8', '*'}, {'9', '('}, {'0', ')'}, {'-', '_'}, {'=', '+'}, {K_BACKSPACE, 0}},
    {{K_TAB, 0}, {'q', 'Q'}, {'w', 'W'}, {'e', 'E'}, {'r', 'R'}, {'t', 'T'}, {'y', 'Y'}, {'u', 'U'},
     {'i', 'I'}, {'o', 'O'}, {'p', 'P'}, {'[', '{'}, {']', '}'}, {'\\', '|'}},
    {{K_FN, 0}, {K_SHIFT, 0}, {'a', 'A'}, {'s', 'S'}, {'d', 'D'}, {'f', 'F'}, {'g', 'G'}, {'h', 'H'},
     {'j', 'J'}, {'k', 'K'}, {'l', 'L'}, {';', ':'}, {'\'', '"'}, {K_ENTER, 0}},
    {{K_CTRL, 0}, {K_OPT, 0}, {K_ALT, 0}, {'z', 'Z'}, {'x', 'X'}, {'c', 'C'}, {'v', 'V'}, {'b', 'B'},
     {'n', 'N'}, {'m', 'M'}, {',', '<'}, {'.', '>'}, {'/', '?'}, {' ', ' '}},
};

static QueueHandle_t s_q;
static TaskHandle_t s_task;
static volatile uint8_t s_mods;
static volatile uint32_t s_last_activity;
volatile uint32_t g_key_posted, g_key_dropped;  // diagnostics (console `fps`)
static bool s_down[4][14];

// autorepeat state (only touched by the keyboard task)
static int s_rep_r = -1, s_rep_c = -1;
static uint32_t s_rep_next;
static constexpr uint32_t kRepeatDelay = 420, kRepeatRate = 45;
// Idle safety poll: recovers a missed INT edge (the TCA8418 keeps INT low until its FIFO is read).
static constexpr uint32_t kIdlePollMs = 250;

static uint8_t mod_bit(uint16_t k)
{
    switch (k) {
        case K_SHIFT: return MOD_SHIFT;
        case K_FN: return MOD_FN;
        case K_CTRL: return MOD_CTRL;
        case K_ALT: return MOD_ALT;
        case K_OPT: return MOD_OPT;
        default: return 0;
    }
}

static uint16_t fn_resolve(uint16_t base)
{
    switch (base) {
        case ';': return K_UP;
        case '.': return K_DOWN;
        case ',': return K_LEFT;
        case '/': return K_RIGHT;
        case '`': return K_ESC;
        case K_BACKSPACE: return K_DEL;
        case '1': return K_F1; case '2': return K_F2; case '3': return K_F3; case '4': return K_F4;
        case '5': return K_F5; case '6': return K_F6; case '7': return K_F7; case '8': return K_F8;
        case '9': return K_F9; case '0': return K_F10; case '-': return K_F11; case '=': return K_F12;
        default: return base;
    }
}

static KeyEvent make_event(uint16_t base, char shifted, uint8_t mods, uint8_t flags)
{
    KeyEvent e = {};
    e.base = base;
    e.mods = mods;
    e.flags = flags;
    e.t_ms = millis();
    e.key = (mods & MOD_FN) ? fn_resolve(base) : base;
    // Ctrl + the printed arrows is Ctrl+arrow (word jumps in editors) without also holding Fn
    if ((mods & MOD_CTRL) && !(mods & MOD_FN) && (base == ';' || base == '.' || base == ',' || base == '/'))
        e.key = fn_resolve(base);
    if (base < 0x100 && !(mods & (MOD_FN | MOD_CTRL | MOD_ALT | MOD_OPT))) {
        e.ch = (mods & MOD_SHIFT) ? shifted : (char)base;
    }
    return e;
}

static void post(const KeyEvent &e)
{
    if (!(e.flags & KF_INJECTED)) s_last_activity = e.t_ms;
    else s_last_activity = e.t_ms;
    if (xQueueSend(s_q, &e, 0) != pdTRUE) { g_key_dropped++; ESP_LOGW(TAG, "queue full, key dropped"); }
    else if (e.flags & KF_DOWN) g_key_posted++;
}

static void handle_raw(uint8_t ev)
{
    bool pressed = ev & 0x80;
    int code = (ev & 0x7F) - 1;
    if (code < 0 || code >= 80) return;
    int tr = code / 10, tc = code % 10;       // TCA row/col
    int col = tr * 2 + (tc > 3 ? 1 : 0);      // remap to the printed layout (M5Cardputer)
    int row = tc % 4;
    if (row > 3 || col > 13) return;
    const KeyDef &d = kMap[row][col];
    s_down[row][col] = pressed;
    uint8_t mb = mod_bit(d.base);
    if (mb) {
        if (pressed) s_mods |= mb; else s_mods &= ~mb;
    }
    post(make_event(d.base, d.shifted, s_mods, pressed ? KF_DOWN : KF_UP));
    if (pressed && !mb) {
        s_rep_r = row; s_rep_c = col; s_rep_next = millis() + kRepeatDelay;
    } else if (!pressed && row == s_rep_r && col == s_rep_c) {
        s_rep_r = s_rep_c = -1;
    }
}

static void IRAM_ATTR kbd_isr(void *)
{
    BaseType_t hp = pdFALSE;
    if (s_task) vTaskNotifyGiveFromISR(s_task, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static bool s_discard;  // swallow events during init (e.g. the key that woke us from deep sleep)

static void drain_fifo()
{
    for (int guard = 0; guard < 4; guard++) {
        uint8_t lck = 0;
        if (i2c_read_regs(i2c_addr::TCA8418, reg::KEY_LCK_EC, &lck, 1) != ESP_OK) return;
        int n = lck & 0x0F;
        if (n == 0) break;
        for (int i = 0; i < n; i++) {
            uint8_t ev = 0;
            if (i2c_read_regs(i2c_addr::TCA8418, reg::KEY_EVENT_A, &ev, 1) != ESP_OK || ev == 0) break;
            if (!s_discard) handle_raw(ev);
        }
    }
    i2c_write_reg(i2c_addr::TCA8418, reg::INT_STAT, 0x03);  // clear K_INT / GPI_INT
}

static void kbd_task(void *)
{
    bool g0_prev = false, g0_long_sent = false;
    uint32_t g0_t0 = 0;
    uint32_t wait_ms = 15;
    for (;;) {
        // Both the keyboard INT line and the G0 button interrupt wake this task, so it only needs a timeout for
        // autorepeat and the G0 long press. Idle, it used to wake every 15 ms (~67 times a second) for nothing;
        // now it sleeps up to kIdlePollMs, which also lets the CPU drop to its idle clock.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms) ? pdMS_TO_TICKS(wait_ms) : 1);
        if (gpio_get_level((gpio_num_t)pin::KBD_INT) == 0) drain_fifo();

        uint32_t now = millis();
        // autorepeat
        if (s_rep_r >= 0 && now >= s_rep_next) {
            const KeyDef &d = kMap[s_rep_r][s_rep_c];
            post(make_event(d.base, d.shifted, s_mods, KF_DOWN | KF_REPEAT));
            s_rep_next = now + kRepeatRate;
        }
        // G0 side button: short press on release, KF_LONG after 800 ms
        bool g0 = gpio_get_level((gpio_num_t)pin::BTN_G0) == 0;
        if (g0 && !g0_prev) { g0_t0 = now; g0_long_sent = false; s_last_activity = now; }
        if (g0 && !g0_long_sent && now - g0_t0 > 800) {
            post(make_event(K_G0, 0, s_mods, KF_DOWN | KF_LONG));
            g0_long_sent = true;
        }
        if (!g0 && g0_prev && !g0_long_sent && now - g0_t0 > 30) {
            post(make_event(K_G0, 0, s_mods, KF_DOWN));
            post(make_event(K_G0, 0, s_mods, KF_UP));
        }
        g0_prev = g0;

        if (g0 || gpio_get_level((gpio_num_t)pin::KBD_INT) == 0) wait_ms = 15;  // held G0 / events still waiting
        else if (s_rep_r >= 0) {
            int32_t left = (int32_t)(s_rep_next - millis());
            wait_ms = left <= 1 ? 1 : (uint32_t)left;
        } else wait_ms = kIdlePollMs;
    }
}

esp_err_t keyboard_init()
{
    if (s_q) return ESP_OK;
    s_q = xQueueCreate(64, sizeof(KeyEvent));  // room for a burst during a slow frame (flash save)
    auto w = [](uint8_t r, uint8_t v) { return i2c_write_reg(i2c_addr::TCA8418, r, v); };
    esp_err_t err = w(reg::KP_GPIO1, 0x7F);  // rows 0..6 in keypad mode
    if (err == ESP_OK) err = w(reg::KP_GPIO2, 0xFF);  // cols 0..7
    if (err == ESP_OK) err = w(reg::KP_GPIO3, 0x00);
    if (err == ESP_OK) err = w(reg::CFG, 0x01);  // KE_IEN: key events assert INT
    if (err != ESP_OK) ESP_LOGE(TAG, "TCA8418 init failed: %s (keyboard will not work)", esp_err_to_name(err));
    s_discard = true;
    drain_fifo();
    s_discard = false;

    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << pin::KBD_INT);
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    io.intr_type = GPIO_INTR_NEGEDGE;
    gpio_config(&io);
    gpio_config_t g0 = {};
    g0.pin_bit_mask = (1ULL << pin::BTN_G0);
    g0.mode = GPIO_MODE_INPUT;
    g0.pull_up_en = GPIO_PULLUP_ENABLE;
    g0.intr_type = GPIO_INTR_ANYEDGE;  // press and release wake the keyboard task (it no longer polls G0)
    gpio_config(&g0);
    gpio_install_isr_service(0);
    gpio_isr_handler_add((gpio_num_t)pin::KBD_INT, kbd_isr, nullptr);
    gpio_isr_handler_add((gpio_num_t)pin::BTN_G0, kbd_isr, nullptr);
    xTaskCreatePinnedToCore(kbd_task, "kbd", 2560, nullptr, 12, &s_task, 0);
    s_last_activity = millis();
    return err;
}

bool key_get(KeyEvent *out, TickType_t wait) { return s_q && xQueueReceive(s_q, out, wait) == pdTRUE; }

void key_inject(uint16_t key, uint8_t mods, bool down_and_up, uint8_t extra_flags)
{
    char shifted = 0;
    for (auto &row : kMap)
        for (auto &d : row)
            if (d.base == key) shifted = d.shifted;
    // Allow injecting resolved keys (K_UP etc.) directly: they arrive with Fn set.
    uint16_t base = key;
    switch (key) {
        case K_UP: base = ';'; mods |= MOD_FN; break;
        case K_DOWN: base = '.'; mods |= MOD_FN; break;
        case K_LEFT: base = ','; mods |= MOD_FN; break;
        case K_RIGHT: base = '/'; mods |= MOD_FN; break;
        case K_ESC: base = '`'; mods |= MOD_FN; break;
        case K_DEL: base = K_BACKSPACE; mods |= MOD_FN; break;
        default: break;
    }
    if (key >= 'A' && key <= 'Z') { base = key + 32; mods |= MOD_SHIFT; shifted = (char)key; }
    if (extra_flags & KF_LONG) {  // a long press is reported once, while held
        post(make_event(base, shifted, mods, (uint8_t)(KF_DOWN | KF_INJECTED | extra_flags)));
        return;
    }
    post(make_event(base, shifted, mods, KF_DOWN | KF_INJECTED));
    if (down_and_up) post(make_event(base, shifted, mods, KF_UP | KF_INJECTED));
}

uint8_t key_mods() { return s_mods; }
uint32_t key_last_activity_ms() { return s_last_activity; }

bool key_is_down(uint16_t base)
{
    if (base == K_G0) return gpio_get_level((gpio_num_t)pin::BTN_G0) == 0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 14; c++)
            if (kMap[r][c].base == base && s_down[r][c]) return true;
    return false;
}

static const struct { uint16_t k; const char *n; } kNames[] = {
    {K_BACKSPACE, "BKSP"}, {K_TAB, "TAB"}, {K_ENTER, "ENTER"}, {K_FN, "FN"}, {K_SHIFT, "SHIFT"},
    {K_CTRL, "CTRL"}, {K_OPT, "OPT"}, {K_ALT, "ALT"}, {K_ESC, "ESC"}, {K_DEL, "DEL"}, {K_UP, "UP"},
    {K_DOWN, "DOWN"}, {K_LEFT, "LEFT"}, {K_RIGHT, "RIGHT"}, {K_G0, "G0"}, {' ', "SPACE"},
    {K_F1, "F1"}, {K_F2, "F2"}, {K_F3, "F3"}, {K_F4, "F4"}, {K_F5, "F5"}, {K_F6, "F6"},
    {K_F7, "F7"}, {K_F8, "F8"}, {K_F9, "F9"}, {K_F10, "F10"}, {K_F11, "F11"}, {K_F12, "F12"},
};

const char *key_name(uint16_t key)
{
    for (auto &n : kNames)
        if (n.k == key) return n.n;
    static char buf[2][2];
    static int i;
    i ^= 1;
    buf[i][0] = (key > 32 && key < 127) ? (char)key : '?';
    buf[i][1] = 0;
    return buf[i];
}

uint16_t key_from_name(const char *name)
{
    if (!name || !*name) return K_NONE;
    for (auto &n : kNames)
        if (strcasecmp(n.n, name) == 0) return n.k;
    if (name[1] == 0 && name[0] > 32 && name[0] < 127) return (uint8_t)name[0];
    return K_NONE;
}

void keyboard_prepare_sleep()
{
    // Empty the FIFO and clear INT so the line is high (idle) when we go to sleep; the next key
    // event pulls it low and wakes the chip (ext1, any-low).
    drain_fifo();
    i2c_write_reg(i2c_addr::TCA8418, reg::INT_STAT, 0x03);
}

}  // namespace jx::hal
