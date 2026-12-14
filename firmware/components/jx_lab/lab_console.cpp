// Console commands for the Lab drivers (device tests over the serial link):
//   lab imu [n]            n samples, 100 ms apart
//   lab mic [ms] [gain]    level (rms / peak, dBFS) over ms (default 1000)
//   lab ir <nec|samsung|sony12|sony15|sony20|rc5> <addr> <cmd> [repeats]
//   lab ble start|stop|list
//   lab grove <1|2> off|in|up|down|out|adc|pwm [hz]   lab grove <1|2> read | write <v>   lab grove release
//   lab i2c                scan the Grove port
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "jx_lab.h"
#include "jx_hal.h"
#include "jx_console.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace jx::lab {
namespace {
using console::reply;

void cmd_lab(int argc, char **argv)
{
    const char *w = argc > 1 ? argv[1] : "";
    if (!strcmp(w, "imu")) {
        esp_err_t e = imu_start();
        if (e != ESP_OK) { reply("err imu %s", esp_err_to_name(e)); return; }
        int n = argc > 2 ? atoi(argv[2]) : 1;
        if (n < 1) n = 1;
        if (n > 50) n = 50;
        for (int i = 0; i < n; i++) {
            Imu m = {};
            if (!imu_read(&m)) { reply("err imu read"); return; }
            reply("%s a=%.3f,%.3f,%.3f g=%.1f,%.1f,%.1f t=%.1f", i == n - 1 ? "ok" : "imu", m.ax, m.ay, m.az, m.gx,
                  m.gy, m.gz, m.temp_c);
            if (i < n - 1) vTaskDelay(pdMS_TO_TICKS(100));
        }
    } else if (!strcmp(w, "imuoff")) {
        imu_stop();
        reply("ok");
    } else if (!strcmp(w, "mic")) {
        int ms = argc > 2 ? atoi(argv[2]) : 1000;
        if (ms < 50) ms = 50;
        if (ms > 10000) ms = 10000;
        if (argc > 3) mic_set_gain(atoi(argv[3]));
        // Console-only buffers come from the heap for the length of the command (a static cost 1 KB of RAM always).
        int16_t *buf = (int16_t *)malloc(512 * sizeof(int16_t));
        if (!buf) { reply("err no memory"); return; }
        esp_err_t e = mic_start(16000);
        if (e != ESP_OK) { free(buf); reply("err mic %s", esp_err_to_name(e)); return; }
        mic_read(buf, 512, 100);  // settle: drop the first 32 ms
        double sum = 0, mean = 0;
        int peak = 0;
        size_t total = 0, want = (size_t)ms * 16;
        while (total < want) {
            size_t n = mic_read(buf, 512, 200);
            if (!n) break;
            for (size_t i = 0; i < n; i++) {
                sum += (double)buf[i] * buf[i];
                mean += buf[i];
                if (abs(buf[i]) > peak) peak = abs(buf[i]);
            }
            total += n;
        }
        mic_stop();
        free(buf);
        if (!total) { reply("err mic no samples"); return; }
        double rms = sqrt(sum / total);
        reply("ok samples=%u rms=%.1f (%.1f dBFS) peak=%d (%.1f dBFS) dc=%.1f", (unsigned)total, rms,
              20 * log10(rms / 32768 + 1e-9), peak, 20 * log10(peak / 32768.0 + 1e-9), mean / total);
    } else if (!strcmp(w, "miccheck")) {  // lab miccheck [hz] [vol] [gain]: tone through the speaker, both slots
        uint32_t hz = argc > 2 ? atoi(argv[2]) : 1000;
        int vol = argc > 3 ? atoi(argv[3]) : 1;
        if (argc > 4) mic_set_gain(atoi(argv[4]));
        esp_err_t e = mic_start(16000);
        if (e != ESP_OK) { reply("err mic %s", esp_err_to_name(e)); return; }
        const size_t N = 4096;
        int16_t *lr = (int16_t *)malloc(N * 4);
        if (!lr) { mic_stop(); reply("err no memory"); return; }
        mic_read(lr, 512, 100);  // settle: drop the first 32 ms (lr is overwritten by the self-test below)
        uint8_t r[0x46] = {};
        for (int i = 0; i < 0x46; i++) hal::i2c_read_regs(hal::i2c_addr::ES8311, (uint8_t)i, &r[i], 1);  // no auto-increment
        char hx[0x46 * 3 + 1] = "";
        for (int i = 0; i < 0x46; i++) snprintf(hx + i * 3, 4, "%02X ", r[i]);
        reply("codec %s", hx);
        size_t n = hal::mic_selftest(lr, N, hz, (uint8_t)vol);
        mic_stop();
        size_t skip = n / 4;  // let the tone and the codec settle
        {
            char sm[200] = "";
            for (size_t i = 0; i < 16 && skip + i < n; i++)
                snprintf(sm + strlen(sm), sizeof sm - strlen(sm), " %04X", (uint16_t)lr[(skip + i) * 2]);
            reply("raw%s", sm);
        }
        for (int ch = 0; ch < 2; ch++) {
            double sum = 0, mean = 0, q1 = 0, q2 = 0, r1 = 0, r2 = 0;
            double k1 = 2 * cos(2 * M_PI * hz / 16000.0), k2 = 2 * cos(2 * M_PI * (hz * 1.37) / 16000.0);
            for (size_t i = skip; i < n; i++) {
                double x = lr[i * 2 + ch];
                mean += x;
                sum += x * x;
                double q0 = k1 * q1 - q2 + x; q2 = q1; q1 = q0;  // Goertzel at the tone
                double r0 = k2 * r1 - r2 + x; r2 = r1; r1 = r0;  // and off the tone (reference)
            }
            double m = n - skip;
            double at = sqrt(q1 * q1 + q2 * q2 - k1 * q1 * q2) / m, off = sqrt(r1 * r1 + r2 * r2 - k2 * r1 * r2) / m;
            reply("slot%c rms=%.1f dc=%.1f tone=%.2f off=%.2f ratio=%.1f dB", ch ? 'R' : 'L', sqrt(sum / m - (mean / m) * (mean / m)),
                  mean / m, at, off, 20 * log10((at + 1e-9) / (off + 1e-9)));
        }
        free(lr);
        reply("ok frames=%u hz=%u vol=%d", (unsigned)n, (unsigned)hz, vol);
    } else if (!strcmp(w, "ir") && argc >= 5) {
        static const struct { const char *n; IrProto p; } k[] = {{"nec", IrProto::NEC},       {"samsung", IrProto::Samsung},
                                                                  {"sony12", IrProto::Sony12}, {"sony15", IrProto::Sony15},
                                                                  {"sony20", IrProto::Sony20}, {"rc5", IrProto::RC5}};
        for (auto &x : k)
            if (!strcmp(argv[2], x.n)) {
                int64_t t0 = esp_timer_get_time();
                esp_err_t e = ir_send(x.p, strtoul(argv[3], nullptr, 0), strtoul(argv[4], nullptr, 0),
                                      argc > 5 ? atoi(argv[5]) : 0);
                if (e == ESP_OK) reply("ok sent %s in %lld ms", ir_proto_name(x.p), (long long)((esp_timer_get_time() - t0) / 1000));
                else reply("err %s", esp_err_to_name(e));
                return;
            }
        reply("err protocol");
    } else if (!strcmp(w, "irfree")) {
        ir_release();
        reply("ok");
    } else if (!strcmp(w, "ble")) {
        const char *a = argc > 2 ? argv[2] : "list";
        if (!strcmp(a, "start")) {
            esp_err_t e = ble_start();
            if (e == ESP_OK) reply("ok heap=%u", (unsigned)esp_get_free_heap_size());
            else reply("err %s", esp_err_to_name(e));
        } else if (!strcmp(a, "stop")) {
            ble_stop();
            reply("ok heap=%u", (unsigned)esp_get_free_heap_size());
        } else {
            BleDev *d = (BleDev *)malloc(48 * sizeof(BleDev));  // 2.5 KB, only for this command
            if (!d) { reply("err no memory"); return; }
            int n = ble_results(d, 48);
            for (int i = 0; i < n; i++) {
                const char *co = ble_company_name(d[i].company);
                reply("ble %02X:%02X:%02X:%02X:%02X:%02X %4d dBm %s%s %s seen=%u co=%04X%s%s", d[i].mac[0], d[i].mac[1],
                      d[i].mac[2], d[i].mac[3], d[i].mac[4], d[i].mac[5], d[i].rssi, d[i].addr_random ? "rnd" : "pub",
                      d[i].connectable ? " conn" : "", d[i].name[0] ? d[i].name : "-", d[i].seen, d[i].company,
                      co ? " " : "", co ? co : "");
            }
            free(d);
            reply("ok state=%d devices=%d heap=%u", (int)ble_state(), n, (unsigned)esp_get_free_heap_size());
        }
    } else if (!strcmp(w, "grove") && argc >= 3) {
        if (!strcmp(argv[2], "release")) { grove_release(); reply("ok"); return; }
        int pin = atoi(argv[2]);
        const char *a = argc > 3 ? argv[3] : "read";
        if (!strcmp(a, "read")) { reply("ok G%d=%d", pin, grove_read(pin)); return; }
        if (!strcmp(a, "write") && argc > 4) {
            esp_err_t e = grove_write(pin, atoi(argv[4]));
            if (e == ESP_OK) reply("ok"); else reply("err %s", esp_err_to_name(e));
            return;
        }
        static const struct { const char *n; PinMode m; } k[] = {{"off", PinMode::Off},   {"in", PinMode::Input},
                                                                  {"up", PinMode::InputPullUp}, {"down", PinMode::InputPullDown},
                                                                  {"out", PinMode::Output}, {"adc", PinMode::Analog},
                                                                  {"pwm", PinMode::Pwm}};
        for (auto &x : k)
            if (!strcmp(a, x.n)) {
                esp_err_t e = grove_mode(pin, x.m, argc > 4 ? strtoul(argv[4], nullptr, 0) : 1000);
                if (e == ESP_OK) reply("ok"); else reply("err %s", esp_err_to_name(e));
                return;
            }
        reply("err mode");
    } else if (!strcmp(w, "i2c")) {
        uint8_t f[32];
        int n = grove_i2c_scan(f, 32);
        if (n < 0) { reply("err i2c bus"); return; }
        char s[160] = "";
        for (int i = 0; i < n && i < 32; i++) snprintf(s + strlen(s), sizeof s - strlen(s), " 0x%02X", f[i]);
        reply("ok found=%d%s", n, s);
    } else {
        reply("err usage: lab imu|imuoff|mic|ir|irfree|ble|grove|i2c");
    }
}
}  // namespace

void register_console() { console::add("lab", "lab imu|mic|ir|ble|grove|i2c ... (hardware experiments)", cmd_lab); }

}  // namespace jx::lab
