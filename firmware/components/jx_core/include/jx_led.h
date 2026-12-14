// Status light: the RGB LED (WS2812 on G21, next to the USB-C port) as a small activity light.
//
// Anything may call pulse() from any task (not from an ISR): it only stores a few bytes and makes sure the light's
// esp_timer runs. The timer (25 ms, only while something is lit or blinking) writes the LED.
// Settings (NVS, all optional; also set from /sd/janus/moth.conf, see jx_userconf.h):
//   led_on   1 = status light on (default), 0 = always off
//   led_bri  brightness 1..100 % (default 20; the LED is very bright)
//   led_chg  1 = show charging / charged while on USB (default 1)
//   led_c_sd, led_c_link, led_c_ir, led_c_err, led_c_chg, led_c_full, led_c_low  colours as 0xRRGGBB
// Screens that drive the LED themselves (the alarm ring, USB drive mode) call hold(true) first, hold(false) after.
#pragma once
#include <stdint.h>

namespace jx::led {

enum class Event : uint8_t {
    Sd,      // microSD read or write (short blink)
    Link,    // a Moth Link command arrived over USB
    Ir,      // an IR code was sent
    Error,   // something failed (three red blinks)
    Notice,  // a neutral blink in the "link" colour (e.g. settings applied)
    Count
};

enum class Colour : uint8_t { Sd, Link, Ir, Error, Charging, Full, Low, Count };

void init();                   // after hal::led_init(); reads the settings
void reload();                 // settings changed: re-read them and redraw
void pulse(Event e);
void hold(bool held);          // true: the light leaves the LED alone until hold(false)
// Settings: show this colour (0xRRGGBB, at the brightness setting) steadily while the user picks it, until
// preview_end(). Shown even when the status light is switched off; events do not blink over it.
void preview(uint32_t rgb);
void preview_end();
// Background state, fed once a second by the shell: charging and charged (on USB), low battery (blinks).
void set_power(bool usb, bool charging, uint8_t percent);

// Defaults and names, shared with Settings and the config file.
uint32_t default_colour(Colour c);
const char *colour_key(Colour c);   // NVS key, e.g. "led_c_sd"
const char *colour_name(Colour c);  // "microSD", "USB link", ...
uint32_t colour(Colour c);          // current setting (0xRRGGBB)

}  // namespace jx::led
