// PC simulator stand-in for the jx_lab drivers (IMU, microphone, IR, Bluetooth LE, Grove) and for the FreeRTOS side
// of the STUDIO Lab app (lab_port.cpp on the device). Nothing here touches real hardware, sound or the PC microphone.
// Tasks run cooperatively from sim_lab_pump(): a "spawned" job runs after the scan delay, a "loop" every 16 ms.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "jx_core.h"
#include "jx_lab.h"
#include "jx_net.h"
#include "lab_common.h"
#include "sim_core.h"

namespace {

uint32_t g_ms = 1000;
int g_spawn_delay = 2500;

struct Job { studio::lab::TaskFn fn; void *arg; uint32_t due; };
std::vector<Job> g_jobs;

// IMU
bool g_imu_present = true, g_imu_fail = false, g_imu_on = false;
jx::lab::Imu g_imu = {0, 0, 1, 0, 0, 0, 31.5f};
// microphone
bool g_mic_busy = false, g_mic_on = false;
float g_noise_db = -60;
struct Tone { float hz, db, ph; };
std::vector<Tone> g_tones;
int g_gain = -1;
uint32_t g_rng = 12345;
// IR
bool g_ir_fail = false, g_ir_open = false;
std::string g_ir_last;
uint32_t g_ir_addr = 0, g_ir_cmd = 0;
int g_ir_sends = 0, g_ir_repeats = 0;
int g_ir_raw_sends = 0, g_ir_held = 0;
uint32_t g_ir_carrier = 0;
jx::lab::IrProto g_ir_proto = jx::lab::IrProto::NEC;
// Bluetooth
std::vector<jx::lab::BleDev> g_ble;
jx::lab::BleState g_ble_state = jx::lab::BleState::Off;
int g_ble_fail = 0;
// Grove
using jx::lab::PinMode;
PinMode g_mode[3];
int g_in[3] = {-1, -1, -1}, g_mv[3], g_out[3], g_duty[3];
uint32_t g_hz[3];
bool g_pin_fail[3];
std::vector<uint8_t> g_i2c;
bool g_i2c_fail = false;

std::vector<std::string> split_bar(const std::string &s)
{
    std::vector<std::string> v;
    size_t p = 0;
    for (;;) {
        size_t q = s.find('|', p);
        std::string t = s.substr(p, q == std::string::npos ? std::string::npos : q - p);
        size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
        v.push_back(a == std::string::npos ? "" : t.substr(a, b - a + 1));
        if (q == std::string::npos) break;
        p = q + 1;
    }
    return v;
}

const char *kModeNames[] = {"Off", "Input", "InputPullUp", "InputPullDown", "Output", "Analog", "Pwm"};

}  // namespace

// ---------------------------------------------------------------- fake LAN (Roku tests)
struct FakeRoku { std::string ip, name; bool answers; };
std::vector<FakeRoku> g_rokus;
std::vector<std::string> g_http;  // "POST 192.168.1.20 /keypress/Home"
namespace jx::lab::net {
int ssdp_search(const char *, uint32_t, Found *out, int max)
{
    if (!sim_wifi_active()) return -1;
    int n = 0;
    for (auto &r : g_rokus)
        if (n < max) { snprintf(out[n].ip, sizeof out[n].ip, "%s", r.ip.c_str()); out[n].port = 8060; n++; }
    return n;
}
int http_request(const char *method, const char *ip, uint16_t, const char *path, char *body, size_t cap, uint32_t)
{
    if (body && cap) body[0] = 0;
    if (!sim_wifi_active()) return -1;
    for (auto &r : g_rokus) {
        if (r.ip != ip || !r.answers) continue;
        g_http.push_back(std::string(method) + " " + ip + " " + path);
        if (body && !strcmp(path, "/query/device-info"))
            snprintf(body, cap, "<device-info><model-name>Roku Express</model-name><user-device-name>%s</user-device-name></device-info>",
                     r.name.c_str());
        return 200;
    }
    return -1;
}
}  // namespace jx::lab::net

// ---------------------------------------------------------------- platform port
namespace studio::lab {
struct Loop { TaskFn step; void *arg; uint32_t acc; };
namespace { std::vector<Loop *> g_loops; }

void spawn(TaskFn fn, void *arg, const char *, uint32_t) { g_jobs.push_back({fn, arg, g_ms + (uint32_t)g_spawn_delay}); }
Loop *loop_start(TaskFn step, void *arg, const char *, uint32_t)
{
    Loop *l = new Loop{step, arg, 0};
    g_loops.push_back(l);
    return l;
}
void loop_stop(Loop *l)
{
    for (size_t i = 0; i < g_loops.size(); i++)
        if (g_loops[i] == l) { g_loops.erase(g_loops.begin() + (long)i); break; }
    delete l;
}
void sleep_ms(uint32_t) {}
uint32_t ms() { return g_ms; }
}  // namespace studio::lab

void sim_lab_pump(uint32_t dt)
{
    g_ms += dt;
    for (size_t i = 0; i < g_jobs.size();) {
        if ((int32_t)(g_ms - g_jobs[i].due) >= 0) {
            Job j = g_jobs[i];
            g_jobs.erase(g_jobs.begin() + (long)i);
            j.fn(j.arg);
        } else i++;
    }
    std::vector<studio::lab::Loop *> ls = studio::lab::g_loops;
    for (auto *l : ls) {
        l->acc += dt;
        while (l->acc >= 16) {
            l->acc -= 16;
            bool alive = false;
            for (auto *x : studio::lab::g_loops) alive |= x == l;
            if (!alive) break;
            l->step(l->arg);
        }
    }
}

// ---------------------------------------------------------------- jx::lab drivers
namespace jx::lab {

esp_err_t imu_start()
{
    if (!g_imu_present) return ESP_ERR_NOT_FOUND;
    if (g_imu_fail) return ESP_FAIL;
    g_imu_on = true;
    return ESP_OK;
}
void imu_stop() { g_imu_on = false; }
bool imu_read(Imu *o)
{
    if (!g_imu_on) return false;
    *o = g_imu;
    return true;
}

esp_err_t mic_start(uint32_t)
{
    if (g_mic_busy) return ESP_ERR_INVALID_STATE;
    g_mic_on = true;
    return ESP_OK;
}
size_t mic_read(int16_t *out, size_t n, uint32_t)
{
    if (!g_mic_on) return 0;
    const float na = powf(10.0f, g_noise_db / 20.0f) * 32768.0f * 1.732f;  // uniform noise with this rms
    for (size_t i = 0; i < n; i++) {
        g_rng = g_rng * 1664525u + 1013904223u;
        float v = ((float)(g_rng >> 8) / 8388608.0f - 1.0f) * na;
        for (auto &t : g_tones) {
            v += sinf(t.ph) * powf(10.0f, t.db / 20.0f) * 32768.0f;
            t.ph += 6.2831853f * t.hz / 16000.0f;
            if (t.ph > 6.2831853f) t.ph -= 6.2831853f;
        }
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return n;
}
void mic_stop() { g_mic_on = false; }
bool mic_active() { return g_mic_on; }
void mic_set_gain(int db) { g_gain = db; }

esp_err_t ir_send(IrProto p, uint32_t a, uint32_t c, int rep)
{
    g_ir_open = true;
    if (g_ir_fail) return ESP_FAIL;
    g_ir_proto = p; g_ir_addr = a; g_ir_cmd = c; g_ir_repeats = rep;
    g_ir_sends++;
    return ESP_OK;
}
esp_err_t ir_send_raw(const uint16_t *, size_t, uint32_t) { g_ir_open = true; return ESP_OK; }
// Remote app: every signal is really encoded (ir_encode.cpp), so a code the encoder rejects fails like on the device
esp_err_t ir_send_signal(const IrSignal &s, int rep, bool held)
{
    g_ir_open = true;
    if (g_ir_fail) return ESP_FAIL;
    if (s.proto == IrProto::Raw) {
        if (!s.raw || s.n < 2) return ESP_ERR_INVALID_ARG;
        g_ir_raw_sends++;
        g_ir_carrier = s.b;
    } else {
        uint16_t t[200];
        IrFrameInfo fi;
        if (!ir_encode(s.proto, s.a, s.b, false, t, 200, &fi)) return ESP_ERR_INVALID_ARG;
        g_ir_carrier = fi.carrier_hz;
    }
    g_ir_proto = s.proto; g_ir_addr = s.a; g_ir_cmd = s.b; g_ir_repeats = rep;
    if (held) g_ir_held++;
    g_ir_sends++;
    return ESP_OK;
}
void ir_release() { g_ir_open = false; }

const char *ble_company_name(uint16_t c)
{
    switch (c) {
        case 0x004C: return "Apple";
        case 0x0006: return "Microsoft";
        case 0x0075: return "Samsung";
        case 0x00E0: return "Google";
        default: return nullptr;
    }
}
esp_err_t ble_start()
{
    if (g_ble_state == BleState::Scanning) return ESP_OK;
    if (sim_wifi_active() || g_ble_fail == 2) return ESP_ERR_INVALID_STATE;
    if (g_ble_fail == 1) return ESP_ERR_NO_MEM;
    g_ble_state = g_ble_fail == 3 ? BleState::Error : BleState::Scanning;
    return ESP_OK;
}
void ble_stop() { g_ble_state = BleState::Off; }
BleState ble_state() { return g_ble_state; }
int ble_results(BleDev *out, int max)
{
    if (g_ble_state != BleState::Scanning) return 0;
    std::vector<BleDev> v = g_ble;
    for (auto &d : v) { d.last_ms = g_ms; d.seen = (uint16_t)(d.seen + (g_ms - d.first_ms) / 100); }
    for (size_t i = 1; i < v.size(); i++)
        for (size_t k = i; k > 0 && v[k].rssi > v[k - 1].rssi; k--) std::swap(v[k], v[k - 1]);
    int n = 0;
    for (auto &d : v) if (n < max) out[n++] = d;
    return n;
}
void ble_clear() { g_ble.clear(); }

esp_err_t grove_mode(int pin, PinMode m, uint32_t hz)
{
    if (pin < 1 || pin > 2) return ESP_ERR_INVALID_ARG;
    g_mode[pin] = PinMode::Off;
    if (g_pin_fail[pin] && m != PinMode::Off) return ESP_FAIL;
    g_mode[pin] = m;
    g_out[pin] = 0;
    g_duty[pin] = 0;
    g_hz[pin] = hz;
    return ESP_OK;
}
PinMode grove_get_mode(int pin) { return pin >= 1 && pin <= 2 ? g_mode[pin] : PinMode::Off; }
int grove_read(int pin)
{
    if (pin < 1 || pin > 2) return -1;
    switch (g_mode[pin]) {
        case PinMode::Input: case PinMode::InputPullDown: return g_in[pin] < 0 ? 0 : g_in[pin];
        case PinMode::InputPullUp: return g_in[pin] < 0 ? 1 : g_in[pin];
        case PinMode::Output: return g_out[pin];
        case PinMode::Analog: return g_mv[pin];
        default: return -1;
    }
}
esp_err_t grove_write(int pin, int v)
{
    if (pin < 1 || pin > 2) return ESP_ERR_INVALID_ARG;
    if (g_mode[pin] == PinMode::Output) { g_out[pin] = v ? 1 : 0; return ESP_OK; }
    if (g_mode[pin] == PinMode::Pwm) { g_duty[pin] = v < 0 ? 0 : v > 1000 ? 1000 : v; return ESP_OK; }
    return ESP_ERR_INVALID_STATE;
}
int grove_i2c_scan(uint8_t *found, int max)
{
    g_mode[1] = g_mode[2] = PinMode::Off;
    if (g_i2c_fail) return -1;
    int n = 0;
    for (uint8_t a : g_i2c) { if (n < max) found[n] = a; n++; }
    return n;
}
void grove_release() { g_mode[1] = g_mode[2] = PinMode::Off; }
void register_console() {}

}  // namespace jx::lab

// ---------------------------------------------------------------- script commands
void sim_lab_state(char *out, int cap)
{
    std::string s;
    auto add = [&](bool on, const char *n) { if (on) { s += n; s += ' '; } };
    add(g_imu_on, "imu");
    add(g_mic_on, "mic");
    add(g_ir_open, "ir");
    add(g_ble_state == jx::lab::BleState::Scanning || g_ble_state == jx::lab::BleState::Starting, "ble");
    add(g_mode[1] != PinMode::Off || g_mode[2] != PinMode::Off, "grove");
    add(sim_wifi_active(), "wifi");
    add(sim_holds("lab"), "hold");
    add(!studio::lab::g_loops.empty(), "loop");
    add(!g_jobs.empty(), "job");
    snprintf(out, (size_t)cap, "%s", s.empty() ? "idle" : s.c_str());
}

static std::string nospace(const char *t)
{
    std::string o;
    for (; *t; t++) if (*t != ' ') o += *t;
    return o;
}

int sim_lab_expect(const char *arg)
{
    char w[16] = "", a1[32] = "", a2[32] = "", a3[32] = "";
    sscanf(arg, "%15s %31s %31s %31s", w, a1, a2, a3);
    std::string k = w;
    char st[96];
    if (k == "idle") { sim_lab_state(st, sizeof st); return !strcmp(st, "idle"); }
    if (k == "ir") return nospace(jx::lab::ir_proto_name(g_ir_proto)) == nospace(a1) && g_ir_addr == strtoul(a2, nullptr, 0) && g_ir_cmd == strtoul(a3, nullptr, 0);
    if (k == "hold") return sim_holds("lab");
    if (k == "loop") return (int)studio::lab::g_loops.size() == atoi(a1);
    if (k == "irsends") return g_ir_sends == atoi(a1);
    if (k == "http") return !g_http.empty() && g_http.back() == std::string("POST ") + a1 + " " + a2;  // http IP PATH
    if (k == "https") return (int)g_http.size() == atoi(a1);
    if (k == "irsends>=") return g_ir_sends >= atoi(a1);
    if (k == "irraw") return g_ir_raw_sends == atoi(a1);
    if (k == "irheld>=") return g_ir_held >= atoi(a1);
    if (k == "carrier") return g_ir_carrier == strtoul(a1, nullptr, 0);
    if (k == "irrep") return g_ir_repeats == atoi(a1);
    if (k == "grove") {
        int p = atoi(a1);
        return !strcmp(kModeNames[(int)g_mode[p]], a2) && (a3[0] == 0 || jx::lab::grove_read(p) == atoi(a3));
    }
    if (k == "pwm") { int p = atoi(a1); return g_mode[p] == PinMode::Pwm && g_duty[p] == atoi(a2) && g_hz[p] == (uint32_t)atoi(a3); }
    if (k == "gain") return g_gain == atoi(a1);
    if (k == "ble") return (g_ble_state == jx::lab::BleState::Scanning) == !strcmp(a1, "on");
    if (k == "imu") return g_imu_on == !strcmp(a1, "on");
    if (k == "mic") return g_mic_on == !strcmp(a1, "on");
    if (k == "wifi") return sim_wifi_active() == !strcmp(a1, "on");
    return -1;
}

int sim_lab_cmd(const char *cmd0, const char *arg0)
{
    std::string c = cmd0, arg = arg0 ? arg0 : "";
    char sub[16] = "";
    char rest[256] = "";
    sscanf(arg.c_str(), "%15s %255[^\n]", sub, rest);
    std::string s = sub, r = rest;
    if (c == "labstate") { char b[96]; sim_lab_state(b, sizeof b); printf("lab: %s\n", b); return 1; }
    if (c == "wifi") {
        if (s == "add") {
            auto v = split_bar(r);
            if (v.size() < 4) return -1;
            sim_wifi_add(v[0] == "-" ? "" : v[0].c_str(), atoi(v[1].c_str()), atoi(v[2].c_str()), atoi(v[3].c_str()), v.size() > 4 && v[4] == "saved");
        } else if (s == "clear") sim_wifi_clear();
        else if (s == "fail") sim_wifi_fail(r == "start" ? 1 : r == "mem" ? 2 : 0);
        else if (s == "delay") g_spawn_delay = atoi(r.c_str());
        else if (s == "net") sim_wifi_net(r == "ok");
        else return -1;
        return 1;
    }
    if (c == "roku") {  // roku add 192.168.1.20 | Living room   roku mute 192.168.1.20 (stops answering)
        if (s == "add") { auto v = split_bar(r); g_rokus.push_back({v[0], v.size() > 1 ? v[1] : "", true}); }
        else if (s == "mute") {
            for (auto &x : g_rokus)
                if (x.ip == r) x.answers = false;
        } else return -1;
        return 1;
    }
    if (c == "ble") {
        if (s == "add") {  // ble add Name | rssi | company hex or - | random | connectable | appearance hex
            auto v = split_bar(r);
            if (v.size() < 2) return -1;
            jx::lab::BleDev d = {};
            static int n = 0;
            n++;
            const uint8_t m[6] = {0xC0, 0x11, 0x22, 0x33, 0x44, (uint8_t)n};
            memcpy(d.mac, m, 6);
            snprintf(d.name, sizeof d.name, "%s", v[0] == "-" ? "" : v[0].c_str());
            d.rssi = d.rssi_max = (int8_t)atoi(v[1].c_str());
            d.company = v.size() > 2 && v[2] != "-" ? (uint16_t)strtoul(v[2].c_str(), nullptr, 16) : 0xFFFF;
            d.addr_random = v.size() > 3 && v[3] == "1";
            d.connectable = v.size() <= 4 || v[4] != "0";
            d.appearance = v.size() > 5 ? (uint16_t)strtoul(v[5].c_str(), nullptr, 16) : 0;
            d.first_ms = d.last_ms = g_ms;
            d.seen = 1;
            g_ble.push_back(d);
        } else if (s == "rssi") {
            int i = 0, v = 0;
            if (sscanf(r.c_str(), "%d %d", &i, &v) != 2 || i < 0 || i >= (int)g_ble.size()) return -1;
            g_ble[(size_t)i].rssi = (int8_t)v;
            if (v > g_ble[(size_t)i].rssi_max) g_ble[(size_t)i].rssi_max = (int8_t)v;
        } else if (s == "clear") g_ble.clear();
        else if (s == "err") g_ble_state = jx::lab::BleState::Error;
        else if (s == "fail") g_ble_fail = r == "mem" ? 1 : r == "wifi" ? 2 : r == "state" ? 3 : 0;
        else return -1;
        return 1;
    }
    if (c == "imu") {
        float a, b, d;
        if (s == "tilt" && sscanf(r.c_str(), "%f %f %f", &a, &b, &d) == 3) { g_imu.ax = a; g_imu.ay = b; g_imu.az = d; }
        else if (s == "gyro" && sscanf(r.c_str(), "%f %f %f", &a, &b, &d) == 3) { g_imu.gx = a; g_imu.gy = b; g_imu.gz = d; }
        else if (s == "temp") g_imu.temp_c = (float)atof(r.c_str());
        else if (s == "none") g_imu_present = false;
        else if (s == "fail") g_imu_fail = true;
        else if (s == "ok") { g_imu_present = true; g_imu_fail = false; }
        else return -1;
        return 1;
    }
    if (c == "mic") {
        float a, b;
        if (s == "level") g_noise_db = (float)atof(r.c_str());
        else if (s == "tone" && sscanf(r.c_str(), "%f %f", &a, &b) == 2) g_tones.push_back({a, b, 0});
        else if (s == "notones") g_tones.clear();
        else if (s == "busy") g_mic_busy = atoi(r.c_str()) != 0;
        else if (s == "takeover") g_mic_on = false;  // a sound started and took the codec back
        else return -1;
        return 1;
    }
    if (c == "ir") {
        if (s == "fail") g_ir_fail = atoi(r.c_str()) != 0;
        else return -1;
        return 1;
    }
    if (c == "grove") {
        int p = 0, v = 0;
        if (sscanf(r.c_str(), "%d %d", &p, &v) < 1 || p < 1 || p > 2) return -1;
        if (s == "in") g_in[p] = v;
        else if (s == "mv") g_mv[p] = v;
        else if (s == "fail") g_pin_fail[p] = v != 0;
        else return -1;
        return 1;
    }
    if (c == "i2c") {
        if (s == "set") {
            g_i2c.clear();
            size_t pos = 0;
            while (pos < r.size()) {
                char *e = nullptr;
                unsigned long a = strtoul(r.c_str() + pos, &e, 16);
                if (e == r.c_str() + pos) break;
                g_i2c.push_back((uint8_t)a);
                pos = (size_t)(e - r.c_str());
            }
        } else if (s == "clear") g_i2c.clear();
        else if (s == "fail") g_i2c_fail = atoi(r.c_str()) != 0;
        else return -1;
        return 1;
    }
    return 0;
}
