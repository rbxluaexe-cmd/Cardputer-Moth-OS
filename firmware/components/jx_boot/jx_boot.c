#include "jx_boot.h"
#include <string.h>
#include "sdkconfig.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "bootloader_common.h"

_Static_assert(CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC_SIZE == sizeof(jx_mailbox_t), "set CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC_SIZE=0x20");

static jx_mailbox_t *mb(void)
{
    return (jx_mailbox_t *)bootloader_common_get_rtc_retain_mem()->custom;
}

static uint32_t mb_crc(const jx_mailbox_t *m)
{
    return esp_rom_crc32_le(0, (const uint8_t *)m, offsetof(jx_mailbox_t, crc));
}

void jx_boot_commit(void)
{
    mb()->crc = mb_crc(mb());
}

jx_mailbox_t *jx_boot_init(jx_app_t self)
{
    jx_mailbox_t *m = mb();
    if (m->magic != JX_MB_MAGIC || m->crc != mb_crc(m)) {
        // Booted by a bootloader that does not know the mailbox (should not happen): start clean.
        memset(m, 0, sizeof(*m));
        m->magic = JX_MB_MAGIC;
        m->request = m->sleeper = m->crashed = JX_APP_NONE;
        m->booted = self;
    }
    m->running = self;
    m->request = JX_APP_NONE;
    jx_boot_commit();
    return m;
}

jx_mailbox_t *jx_boot_mailbox(void) { return mb(); }

void jx_boot_switch(jx_app_t target, uint8_t flags, uint32_t arg)
{
    jx_mailbox_t *m = mb();
    m->request = target;
    m->boot_flags = flags;
    m->arg = arg;
    m->sleeper = JX_APP_NONE;
    m->crash_count = 0;
    jx_boot_commit();
    esp_restart();
}

void jx_boot_prepare_sleep(uint8_t flags)
{
    jx_mailbox_t *m = mb();
    m->sleeper = m->running;
    m->request = JX_APP_NONE;
    m->boot_flags = flags;
    jx_boot_commit();
}

const char *jx_app_name(jx_app_t app)
{
    switch (app) {
        case JX_APP_MENU: return "MENU";
        case JX_APP_SCHOOL: return "SCHOOL";
        case JX_APP_STUDIO: return "STUDIO";
        case JX_APP_MOTH: return "MOTH";
        default: return "-";
    }
}
