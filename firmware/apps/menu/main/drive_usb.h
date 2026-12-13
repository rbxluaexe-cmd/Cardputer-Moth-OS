// USB drive mode, the hardware half: the microSD card shown to the PC as a USB mass-storage drive
// (TinyUSB MSC from espressif/esp_tinyusb). Menu app only. The screen lives in drive_screen.cpp.
//
// The chip has ONE USB PHY. Starting TinyUSB takes it from the USB-Serial-JTAG console (COM7 disappears and the
// drive appears). Leaving drive mode resets the chip including its RTC domain (hard_hop); see drive_usb.cpp.
#pragma once
#include <stdint.h>
#include "esp_err.h"
#include "jx_boot.h"

namespace drive {

// True if RTC_CNTL_USB_CONF says the internal PHY is wired to USB-OTG: drive mode ran and the chip was reset without
// hard_hop() (a crash). Nothing else sets that, so any other value means "leave the USB alone".
bool phy_left_with_otg();

// Leaves drive mode (or cleans up after it): saves the clock, the IO counters and `target` to NVS, detaches from
// the PC and resets the chip with the RTC watchdog, which also resets the RTC domain - like a power cycle, the only
// thing that has given COM7 back so far. Never returns.
[[noreturn]] void hard_hop(jx_app_t target);

// Menu boot, after settings + clock init: if a hard hop just happened, clears the crash mark the bootloader set for
// the watchdog reset and switches on to the target system (does not return then). Returns true if the hop ended in
// the menu itself, false if there was no hop.
bool finish_hop();

// The system to go back to after drive mode: the boot menu's default (def_sys), or the one used last.
jx_app_t last_system_app();

struct CardInfo {
    uint64_t bytes;   // card capacity
    char name[8];     // product name from the CID, e.g. "SD32G"
};
// Only while /sd is mounted (hal::sd_state() == Mounted).
bool card_info(CardInfo *out);

// Card still mounted at /sd: creates /sd/JANUS and "/sd/JANUS/PC app" if missing and (re)writes
// "/sd/JANUS/START HERE.txt" from start_here.txt (compiled in) when the file is missing or its first line is the
// JANUS marker line. A copy whose first line was changed is left alone; an identical copy is not rewritten.
// Returns false if something could not be written (not fatal for drive mode).
bool write_start_here();

// Unmounts the card from the VFS (/sd) and FatFs but keeps the card itself initialised for raw sector access.
// From here on the firmware never touches the card's FAT: only the PC does. hal::sd_state() still says Mounted
// (the hal does not know); that is fine because the only way out is a restart.
bool release_vfs();

// Starts TinyUSB + MSC on the card. Takes the PHY from the console and silences ESP-IDF logging first.
esp_err_t start_usb();
bool usb_started();

enum class Link : uint8_t {
    Off,        // USB not started
    Waiting,    // started, the PC has not configured the device (no cable / no PC / still enumerating)
    Connected,  // the PC has the drive
    Suspended,  // the PC suspended the port (PC asleep, or "safely removed" on some systems)
    Ejected,    // the PC ejected the drive (SCSI START STOP UNIT, eject)
};
Link link();
uint32_t ms_since_read();   // ms since the last READ(10) finished (UINT32_MAX = never)
uint32_t ms_since_write();  // ms since the last WRITE(10) finished

// Leave drive mode: restart into the boot menu. Never returns.
[[noreturn]] void leave();

}  // namespace drive
