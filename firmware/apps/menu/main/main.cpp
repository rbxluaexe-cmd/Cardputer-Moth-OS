// JANUS MENU (factory app): the boot selector. Also hosts USB drive mode (drive_*.cpp) and recovery.
#include "jx_shell.h"
#include "jx_themes.h"
#include "jx_boot.h"
#include "boot_screen.h"
#include "drive_screen.h"
#include "drive_usb.h"

// JX_BOOTF_USB_DRIVE (power menu item in SCHOOL/STUDIO, link command `drive`): open USB drive mode directly, as the
// root screen. The flag is cleared first so a crash in drive mode cannot loop back into it.
static jx::ui::Screen *make_home()
{
    // Settings and clock are up here. Leaving drive mode ends with a reset of the RTC domain; finish it (switches on
    // to SCHOOL/STUDIO). A crash during drive mode left the PHY with USB-OTG: do that reset now.
    drive::finish_hop();
    if (drive::phy_left_with_otg()) drive::hard_hop(drive::last_system_app());
    jx_mailbox_t *m = jx_boot_mailbox();
    if (m->boot_flags & JX_BOOTF_USB_DRIVE) {
        uint32_t test_leave_s = m->arg;  // `drive test <s>` over the link; 0 normally
        m->boot_flags &= (uint8_t)~JX_BOOTF_USB_DRIVE;
        m->arg = 0;
        jx_boot_commit();
        return make_drive_screen(test_leave_s);
    }
    return make_boot_screen();
}

extern "C" void app_main(void)
{
    jx::shell::Config cfg = {};
    cfg.self = JX_APP_MENU;
    cfg.theme = &jx::ui::theme_menu;
    cfg.make_home = make_home;
    jx::shell::run(cfg);
}
