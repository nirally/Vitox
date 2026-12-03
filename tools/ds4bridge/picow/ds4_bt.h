// DualShock 4 over Bluetooth Classic (BTstack HID host on the Pico W's CYW43439).
//
// Pairing: hold Share + PS on the DS4 until the lightbar double-blinks; the bridge finds it by inquiry and pairs
// (the link key is kept in flash). Later the DS4 reconnects on its own when you press PS.
#pragma once
#include "proto.h"

typedef void (*ds4bt_report_fn)(uint64_t report_time_us);

void ds4bt_init(ds4bt_report_fn on_report, const char *local_name);

// Current controller state (conn = 0 and neutral when no controller). Valid until the next poll.
const ds4b_state_t *ds4bt_state(void);
uint64_t ds4bt_report_time(void);
uint32_t ds4bt_report_count(void);
uint32_t ds4bt_raw_count(void); // every HID input report, parsed or not

// Lightbar request; sent only when it changes (and not before the controller is fully set up).
void ds4bt_set_lightbar(uint8_t r, uint8_t g, uint8_t b, uint8_t blink_on, uint8_t blink_off);

// Called from the main loop; retries deferred controller requests.
void ds4bt_tick(uint64_t now_us);

const char *ds4bt_phase(void); // short text for the serial log
const char *ds4bt_addr(void);  // controller address or ""
bool ds4bt_factory_calibration(void);
