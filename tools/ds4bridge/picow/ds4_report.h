// DualShock 4 Bluetooth reports -> protocol units. No Bluetooth code here (unit-tested on the PC by host_test.c).
//
// Report layouts follow Linux drivers/hid/hid-playstation.c (struct dualshock4_input_report_bt, calibration feature
// report 0x05). Every report buffer here starts with its report ID byte (the HID transaction header is stripped).
#pragma once
#include "proto.h"

typedef struct {
    bool factory;          // true when the feature report 0x05 values were usable
    float gyro_scale[3];   // deg/s per raw count (pitch, yaw, roll = X, Y, Z)
    float accel_bias[3];   // raw counts
    float accel_scale[3];  // g per raw count
} ds4_calib_t;

// Residual gyro bias estimate: averaged over still periods (spec 4.1.2, "still-period average").
typedef struct {
    float bias[3];
    float sum[3], lo[3], hi[3];
    uint32_t n;
    uint64_t start_us;
    bool have_bias;
} ds4_still_t;

void ds4_calib_default(ds4_calib_t *c);
// r = feature report 0x05 (Bluetooth layout) or 0x02 (USB layout) including the ID byte. Returns false (and keeps defaults) on bad data.
bool ds4_calib_parse(ds4_calib_t *c, const uint8_t *r, uint16_t len);

void ds4_still_reset(ds4_still_t *s);

// Parses one input report (0x11 full, or 0x01 basic before full mode is on) into *st, which keeps its previous touch
// state if the report has no touch data. Returns false if the report is not a DS4 input report.
bool ds4_parse_input(const uint8_t *r, uint16_t len, const ds4_calib_t *c, ds4_still_t *still, uint64_t now_us,
                     float deadzone, ds4b_state_t *st);

// Builds the 78-byte Bluetooth output report 0x11 (ID byte first, CRC-32 seeded with 0xA2 last): lightbar colour,
// lightbar blink (units of 10 ms, 0 = steady), no rumble, and the report interval in ms (0 = controller default).
void ds4_build_output(uint8_t out[78], uint8_t poll_ms, uint8_t r, uint8_t g, uint8_t b, uint8_t blink_on, uint8_t blink_off);

// Battery decode of status byte 0 (low nibble level, bit 4 cable). Outputs percent (255 unknown) and power code.
void ds4_battery(uint8_t status0, uint8_t *battery, uint8_t *power);
