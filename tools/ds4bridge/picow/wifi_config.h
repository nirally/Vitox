// Wi-Fi network name + password kept in the Pico's flash (one sector just below BTstack's pairing storage), so one
// prebuilt firmware works for everyone. flash-picow.ps1 sends them over USB serial:
//   WIFI <ssid as hex> <password as hex>\n   ->  "[cfg] wifi saved for '<ssid>'"
#pragma once
#include <stdbool.h>

#define WIFI_SSID_MAX 32
#define WIFI_PASS_MAX 64

typedef struct {
    char ssid[WIFI_SSID_MAX + 1];
    char pass[WIFI_PASS_MAX + 1];
} wifi_creds_t;

bool wifi_config_load(wifi_creds_t *out);        // false = nothing valid stored
bool wifi_config_save(const wifi_creds_t *creds); // erases + programs the sector; false on failure
