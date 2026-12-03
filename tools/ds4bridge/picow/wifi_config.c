#include "wifi_config.h"

#include <stddef.h>
#include <string.h>

#include "hardware/flash.h"
#include "pico/btstack_flash_bank.h"
#include "pico/flash.h"
#include "proto.h" // ds4b_crc32

#define CFG_OFFSET (PICO_FLASH_BANK_STORAGE_OFFSET - FLASH_SECTOR_SIZE) // the sector below the Bluetooth pairing storage
#define CFG_MAGIC 0x46575856u                                          // "VXWF"

typedef struct {
    uint32_t magic;
    uint32_t version;
    wifi_creds_t creds;
    uint32_t crc; // over everything before it
} stored_t;

_Static_assert(sizeof(stored_t) <= FLASH_PAGE_SIZE, "Wi-Fi config must fit one flash page");

bool wifi_config_load(wifi_creds_t *out) {
    const stored_t *s = (const stored_t *)(XIP_BASE + CFG_OFFSET);
    if (s->magic != CFG_MAGIC || s->version != 1)
        return false;
    if (ds4b_crc32((const uint8_t *)s, offsetof(stored_t, crc)) != s->crc)
        return false;
    if (s->creds.ssid[0] == 0 || memchr(s->creds.ssid, 0, sizeof(s->creds.ssid)) == NULL ||
        memchr(s->creds.pass, 0, sizeof(s->creds.pass)) == NULL)
        return false;
    *out = s->creds;
    return true;
}

static uint8_t page[FLASH_PAGE_SIZE];

static void program_page(void *arg) {
    (void)arg;
    flash_range_erase(CFG_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(CFG_OFFSET, page, FLASH_PAGE_SIZE);
}

bool wifi_config_save(const wifi_creds_t *creds) {
    stored_t s;
    memset(&s, 0, sizeof(s));
    s.magic = CFG_MAGIC;
    s.version = 1;
    s.creds = *creds;
    s.creds.ssid[WIFI_SSID_MAX] = 0;
    s.creds.pass[WIFI_PASS_MAX] = 0;
    s.crc = ds4b_crc32((const uint8_t *)&s, offsetof(stored_t, crc));
    memset(page, 0xFF, sizeof(page));
    memcpy(page, &s, sizeof(s));
    if (flash_safe_execute(program_page, NULL, 1000) != PICO_OK)
        return false;
    wifi_creds_t check;
    return wifi_config_load(&check) && strcmp(check.ssid, creds->ssid) == 0 && strcmp(check.pass, creds->pass) == 0;
}
