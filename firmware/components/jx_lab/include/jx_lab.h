// JANUS Lab: hardware experiments for STUDIO (phase 5). Only STUDIO links this component.
// Everything here is lazy: nothing runs or allocates until an experiment starts it, and every start has a stop.
// Honest hardware limits of the Cardputer ADV (say them in the UI):
//   - IR: transmit only (there is no IR receiver), so it cannot learn remotes. Range is not measured yet.
//   - Bluetooth: the ESP32-S3 has Bluetooth LE only (no Classic): the scanner sees BLE devices, not old headsets.
//   - Wi-Fi and Bluetooth are not used at the same time here (RAM: no PSRAM). ble_start() refuses while Wi-Fi is on.
//   - The microphone shares the audio chip with the speaker: mic_start() refuses while sound plays.
//     Any sound that starts (an alarm) stops the mic: mic_active() turns false, mic_read() returns 0.
//   - Grove pins G1/G2 are 3.3 V only. Never connect 5 V signals to them.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"

namespace jx::lab {

// ---------------- IMU (BMI270: accelerometer + gyroscope + temperature) ----------------
struct Imu {
    float ax, ay, az;  // g (±8 g range)
    float gx, gy, gz;  // degrees per second (±2000 dps range)
    float temp_c;      // die temperature (runs a few degrees above the room)
};
esp_err_t imu_start();       // ~250 ms (uploads the chip's 8 KB config). ESP_ERR_NOT_FOUND = no IMU on this board
void imu_stop();             // puts the IMU back into its low-power suspend
bool imu_read(Imu *out);     // latest sample (100 Hz accel, 200 Hz gyro); false if not started / bus error

// ---------------- Microphone (ES8311 ADC) ----------------
// 16-bit mono samples. ESP_ERR_INVALID_STATE = the speaker is in use (music, an alarm): stop it first.
esp_err_t mic_start(uint32_t sample_rate = 16000);
size_t mic_read(int16_t *mono, size_t max_samples, uint32_t timeout_ms);  // blocks until max_samples or timeout
void mic_stop();
bool mic_active();
void mic_set_gain(int db);   // 0..30 dB analog PGA in 3 dB steps (default 21)

// ---------------- IR transmitter (GPIO 44, 36/38/40 kHz carrier) ----------------
// The first 6 values are stored in settings by the Lab IR screen: only ever append. The names after RC5 follow the
// Flipper Zero ".ir" file format (and its address / command meaning), so Flipper-IRDB files work unchanged.
enum class IrProto : uint8_t {
    NEC, Samsung, Sony12, Sony15, Sony20, RC5,
    NECext, NEC42, NEC42ext, RC5X, RC6, Kaseikyo, RCA, Pioneer,
    Count,
    Raw = 0xFF,
};
const char *ir_proto_name(IrProto p);
IrProto ir_proto_from_name(const char *flipper_name);  // "NECext", "Samsung32", "SIRC15" ... ; Count if unknown
// NEC: addr 8 bit (or 16 bit extended), cmd 8 bit. Samsung: addr 8, cmd 8. Sony: cmd 7 bit, addr 5/8/13 bit.
// RC5: addr 5, cmd 6 (7 with the field bit). repeats = extra frames (Sony sends 3 frames minimum by itself).
esp_err_t ir_send(IrProto p, uint32_t addr, uint32_t cmd, int repeats = 0);
// Raw: alternating mark/space durations in microseconds, starting with a mark. carrier_hz 0 = default 38000.
esp_err_t ir_send_raw(const uint16_t *us, size_t n, uint32_t carrier_hz = 38000);
void ir_release();           // frees the RMT channel (call when the IR experiment closes)

// One button of a remote: a decoded code (proto, addr, cmd) or a raw recording (proto Raw: n timings at raw, b = Hz).
struct IrSignal {
    IrProto proto;
    uint16_t n;              // raw: number of timings
    uint32_t a;              // address (decoded)
    uint32_t b;              // command (decoded) or carrier Hz (raw)
    const uint16_t *raw;     // raw timings (mark, space, mark ...) in microseconds
};
// Sends one signal. repeats = extra frames (the NEC family sends its short repeat burst for them).
// held = the same button is still down (keeps the RC5 / RC6 toggle bit, so the TV sees one long press).
esp_err_t ir_send_signal(const IrSignal &s, int repeats = 0, bool held = false);

// Platform-free encoder (also used by the PC simulator and host tests). Writes the timings of ONE frame
// (mark first, microseconds) to out and returns how many, 0 if the code does not fit the protocol or cap.
// Frame timing facts for repeats come back in *info. toggle: RC5/RC6 toggle bit (flip it on every new press).
struct IrFrameInfo {
    uint32_t carrier_hz;
    uint32_t period_us;      // start-to-start time of repeated frames (0 = use frame length + gap_us)
    uint32_t gap_us;         // silence after a frame when period_us is 0
    uint8_t min_frames;      // the protocol wants at least this many identical frames (Sony 3, Pioneer 2)
    bool nec_repeat;         // held button: send the NEC repeat burst (9000 / 2250 / 560) instead of the frame
};
size_t ir_encode(IrProto p, uint32_t addr, uint32_t cmd, bool toggle, uint16_t *out, size_t cap, IrFrameInfo *info);

// ---------------- Bluetooth LE scanner ----------------
enum class BleState : uint8_t { Off, Starting, Scanning, Error };
struct BleDev {
    uint8_t mac[6];          // most significant byte first, as printed
    int8_t rssi;             // dBm, latest
    int8_t rssi_max;
    uint8_t addr_random;     // 1 = random address (phones rotate these every few minutes)
    uint8_t connectable;
    uint16_t company;        // manufacturer id from the advert (0xFFFF = none); 0x004C Apple, 0x0006 Microsoft, ...
    uint16_t appearance;     // GAP appearance (0 = none)
    char name[24];           // advertised name ("" = none)
    uint32_t first_ms, last_ms;  // hal::millis()
    uint16_t seen;           // adverts received
};
esp_err_t ble_start();       // ESP_ERR_INVALID_STATE = Wi-Fi is on; ESP_ERR_NO_MEM = not enough RAM. ~45 KB while on
void ble_stop();             // frees the controller + host memory again
BleState ble_state();
int ble_results(BleDev *out, int max);  // strongest first; devices not heard for 30 s are dropped
void ble_clear();
const char *ble_company_name(uint16_t company);  // "Apple", "Microsoft", "Samsung", ... or nullptr

// ---------------- Grove port (G1 = GPIO1, G2 = GPIO2) ----------------
enum class PinMode : uint8_t { Off, Input, InputPullUp, InputPullDown, Output, Analog, Pwm };
esp_err_t grove_mode(int pin, PinMode m, uint32_t pwm_hz = 1000);  // pin 1 or 2
PinMode grove_get_mode(int pin);
int grove_read(int pin);     // Input*: 0/1. Analog: millivolts (0..~3100). Other modes: -1
esp_err_t grove_write(int pin, int value);  // Output: 0/1. Pwm: duty 0..1000 (per mille)
int grove_i2c_scan(uint8_t *found, int max);  // I2C on the port (G2 = SDA, G1 = SCL, 100 kHz). Takes both pins.
void grove_release();        // both pins back to Off (inputs, no pulls)

void register_console();     // console command "lab ..." (device tests)

}  // namespace jx::lab
