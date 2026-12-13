// JANUS boot mailbox: shared between the custom bootloader and all three apps.
// Lives in the RTC FAST "custom reserve" area (CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC),
// survives software resets and deep sleep, is garbage after power-on (guarded by magic + crc).
#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JX_MB_MAGIC 0x4A4E5331u /* "JNS1" */

typedef enum {
    JX_APP_MENU   = 0,  // factory partition
    JX_APP_SCHOOL = 1,  // ota_0
    JX_APP_STUDIO = 2,  // ota_1
    JX_APP_MOTH   = 3,  // Moth OS Lite: the only app (factory), standard bootloader, no switching
    JX_APP_NONE   = 0xFF,
} jx_app_t;

// boot_flags: hints from the previous app to the next one
#define JX_BOOTF_NO_AUTOBOOT  0x01  // menu: stay in the menu, no countdown
#define JX_BOOTF_USB_DRIVE    0x02  // menu: open USB drive mode immediately
// USB drive mode shows in the menus (boot menu U key, power menu item) only once a full cycle has passed on the
// device: enter, copy, eject, and COM7 back without a power cycle. Until then only the link command `drive` opens it.
#define JX_DRIVE_MODE_VISIBLE 0
#define JX_BOOTF_ALARM_WAKE   0x04  // set by an app before sleeping when the timer wake is an alarm
#define JX_BOOTF_SWITCHED     0x08  // set by the menu when it hands over to a system

typedef struct {
    uint32_t magic;
    uint8_t  request;     // app to boot on the next software reset (JX_APP_NONE = none)
    uint8_t  running;     // app currently running (written by the app at start)
    uint8_t  sleeper;     // app that entered deep sleep (bootloader boots it on wake)
    uint8_t  crashed;     // app that was running when an unplanned reset happened
    uint8_t  last_reset;  // raw ROM reset reason seen by the bootloader
    uint8_t  booted;      // app the bootloader chose for this boot
    uint8_t  boot_flags;  // JX_BOOTF_*
    uint8_t  crash_count; // consecutive crashes (reset by a clean switch)
    uint32_t arg;         // free argument for the target app
    uint32_t boot_count;  // boots since power-on
    uint8_t  reserved[8];
    uint32_t crc;         // crc32 of everything above
} jx_mailbox_t;

#ifdef __cplusplus
static_assert(sizeof(jx_mailbox_t) == 32, "mailbox must be 32 bytes");
#else
_Static_assert(sizeof(jx_mailbox_t) == 32, "mailbox must be 32 bytes (CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC_SIZE)");
#endif

#ifndef BOOTLOADER_BUILD
// ---- app-side API (jx_boot.c) ----

// Call first thing in app_main(). Marks `self` as running, returns the mailbox (always valid after this).
jx_mailbox_t *jx_boot_init(jx_app_t self);
jx_mailbox_t *jx_boot_mailbox(void);
void jx_boot_commit(void);  // recompute the crc after editing fields directly

// Restart into another app (or the same one). Never returns.
void jx_boot_switch(jx_app_t target, uint8_t flags, uint32_t arg) __attribute__((noreturn));

// Record that `self` is about to deep-sleep so the bootloader returns to it on wake.
void jx_boot_prepare_sleep(uint8_t flags);

const char *jx_app_name(jx_app_t app);
#endif

#ifdef __cplusplus
}
#endif
