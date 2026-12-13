# Phase 5 brief: STUDIO Lab (hardware experiments)

Spec: "STUDIO: experiments (Wi-Fi scan, IR, Bluetooth, sensors, GPIO)". Say honestly what the hardware can't do.

## Drivers (lead, done): `firmware/components/jx_lab/include/jx_lab.h`
Read the header: IMU (BMI270), microphone (ES8311 ADC), IR transmitter (NEC/Samsung/Sony/RC5 + raw), Bluetooth LE
scanner (NimBLE observer), Grove G1/G2 (digital in/out, analog mV, PWM, I2C scan). Wi-Fi scan is `jx::wifi::scan`
in jx_core.h (blocking ~3-6 s; needs `wifi::start()` first and `wifi::stop()` after; ~50 KB RAM while on).
Console for device tests: `lab imu|mic|ir|ble|grove|i2c ...` (lab_console.cpp).

Hardware truths to show in the UI (short, once, not nagging):
- IR is send-only (no receiver on the Cardputer ADV): it can't learn or read remotes.
- Bluetooth is LE only (ESP32-S3): classic-only devices (old headsets/car kits) don't show.
- Wi-Fi and Bluetooth never run together here (RAM): starting one stops the other.
- The microphone and the speaker share the audio chip: the sound meter can't run while music plays.
- Grove pins are 3.3 V. Never connect 5 V signals.

## Task L: the STUDIO Lab app (builder, Sonnet)
Files: `firmware/apps/studio/main/lab_*.cpp/.h`, namespace `studio`, entry `jx::ui::Screen *make_lab();` in
`lab_app.h`. Simulator: `-App lab`, a fake jx_lab in `tools/sim/lab_stub.cpp` (+ script commands to inject devices,
tilt, sound level, I2C addresses, Wi-Fi networks), scripts `tools/sim/scripts/lab_*.txt`.

Lab home: a list of experiments (icon + name + one-line subtitle). Each experiment is its own screen, starts its
hardware on enter and ALWAYS stops/releases it on exit (destructor), so nothing keeps running or holding RAM.
While an experiment runs that the user watches (scans, meters), hold power: `power::hold("lab")` / `release`.

1. **Wi-Fi scan**: networks sorted by signal: SSID (or "(hidden)"), signal bars + dBm, channel, lock icon / auth
   name. ENTER = details. `r` = scan again; auto re-scan every 10 s while open. A second view (TAB) = channel
   graph: bars for channels 1-13, height = strongest network, count above. The scan blocks for seconds: run it in a
   FreeRTOS worker task (not the UI loop), show "Scanning..." with motion; wifi::stop() when leaving. If BLE is
   on, stop it first.
2. **Bluetooth**: ble_start() on enter (if Wi-Fi is active: wifi::stop() first). Live list refreshed ~4x/s:
   name, else company name ("Apple device"), else MAC; RSSI bar + dBm; ENTER = details (MAC, random/public,
   connectable, company id + name, appearance, first/last seen, adverts count, RSSI max). Count in the title.
   Errors: ESP_ERR_NO_MEM -> "Not enough memory: stop the music and try again"; others -> plain message.
3. **IR remote**: presets (each a grid of buttons: Power, Vol+, Vol-, Mute, Ch+, Ch-):
   - Samsung TV: Samsung proto, addr 0x07: power 0x02, vol+ 0x07, vol- 0x0B, mute 0x0F, ch+ 0x12, ch- 0x10.
   - LG TV: NEC, addr 0x04: power 0x08, vol+ 0x02, vol- 0x03, mute 0x09, ch+ 0x00, ch- 0x01.
   - Sony TV: Sony12, addr 1: power 21, vol+ 18, vol- 19, mute 20, ch+ 16, ch- 17.
   - Custom: protocol + address + command typed by the user (hex or decimal), saved in settings ("ir_cp", "ir_ca",
     "ir_cc").
   Sending flashes the button and shows "Sent NEC 0x04/0x08". Holding ENTER repeats (repeats param). Point the
   top of the Cardputer at the TV. Never send anything without a key press. ir_release() on exit.
4. **Motion** (IMU): live accel (g) + gyro (dps) numbers, a bubble level (tilt from accel), a scrolling 3-line
   graph (switch accel/gyro with TAB), temperature. imu_read() each frame is fine (I2C, ~0.3 ms). If imu_start()
   returns ESP_ERR_NOT_FOUND: "No motion sensor on this board". imu_stop() on exit.
5. **Sound meter** (mic): level bar in dBFS with peak hold, a scrolling level history, and a 32-band spectrum
   (small FFT, 256 points, at 16 kHz -> 62.5 Hz per bin; log-spaced bands). Read the mic in a worker task into a
   ring buffer, the UI takes the latest block (mic_read blocks). `+`/`-` (or ;/.) change the gain (0..30 dB, 3 dB
   steps, saved as "mic_gain"). If mic_start returns ESP_ERR_INVALID_STATE: "The speaker is busy (music or an
   alarm). Stop it to use the microphone." Use only what jx_lab gives you; never record to a file.
6. **Grove pins**: two cards (G1, G2): mode (Off/In/In pull-up/In pull-down/Out/Analog/PWM) cycled with `m`,
   live value (0/1 or mV with a bar), ENTER toggles an output, `;`/`.` change PWM duty (0..100 %), `f` PWM
   frequency (50 Hz, 1 kHz, 10 kHz). Warning line: "3.3 V only". grove_release() on exit.
7. **I2C scan** (Grove port): ENTER scans, lists found addresses with likely chips: 0x3C/0x3D SSD1306 OLED,
   0x76/0x77 BME280/BMP280, 0x68 MPU6050 or DS3231, 0x29 VL53L0X, 0x40 INA219 or HTU21D, 0x44/0x45 SHT3x,
   0x48 ADS1115 or TMP102, 0x5A MLX90614, 0x23 BH1750, 0x38 AHT20, 0x10 VEML7700, 0x62 SCD40, 0x53 ADXL345,
   0x57 MAX30102, 0x70 TCA9548A. "Nothing found" is normal with nothing plugged in.

Rules: STUDIO theme, 240x135, 30+ fps, redraw only what changes, no flicker; key hints in the footer like Media; no
heap churn per frame; experiments that fail say why in one line and never crash. Look at the Media app
(media_*.cpp) for structure, key hints and simulator use.
