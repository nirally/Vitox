// DS4 bridge protocol v1 (docs/ds4-bridge-protocol.md): packet layout, CRC-32, builders.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DS4B_VERSION 1
#define DS4B_SOURCE_PICOW 2
#define DS4B_CONTROL_PORT 47410
#define DS4B_DATA_PORT 47411

enum {
    DS4B_STATE = 1,
    DS4B_DISCOVER = 2,
    DS4B_ANNOUNCE = 3,
    DS4B_SUBSCRIBE = 4,
    DS4B_UNSUBSCRIBE = 5,
    DS4B_PING = 6,
    DS4B_PONG = 7,
};

enum {
    DS4B_SIZE_STATE = 92,
    DS4B_SIZE_DISCOVER = 28,
    DS4B_SIZE_ANNOUNCE = 64,
    DS4B_SIZE_SUBSCRIBE = 32,
    DS4B_SIZE_UNSUBSCRIBE = 24,
    DS4B_SIZE_PING = 32,
    DS4B_SIZE_PONG = 40,
};

// Button bits (section 4.1.1).
enum {
    BTN_CROSS = 1u << 0,
    BTN_CIRCLE = 1u << 1,
    BTN_SQUARE = 1u << 2,
    BTN_TRIANGLE = 1u << 3,
    BTN_L1 = 1u << 4,
    BTN_R1 = 1u << 5,
    BTN_L2 = 1u << 6,
    BTN_R2 = 1u << 7,
    BTN_SHARE = 1u << 8,
    BTN_OPTIONS = 1u << 9,
    BTN_L3 = 1u << 10,
    BTN_R3 = 1u << 11,
    BTN_PS = 1u << 12,
    BTN_TOUCH = 1u << 13,
    BTN_UP = 1u << 14,
    BTN_DOWN = 1u << 15,
    BTN_LEFT = 1u << 16,
    BTN_RIGHT = 1u << 17,
};

typedef struct {
    uint8_t active, id;
    uint16_t x, y; // 0..1919, 0..942
} ds4b_touch_t;

// One controller state in protocol units (section 4.1).
typedef struct {
    uint32_t buttons;
    float lx, ly, rx, ry, l2, r2;
    float gyro[3];  // deg/s
    float accel[3]; // g
    ds4b_touch_t touch[2];
    uint8_t battery; // 0..100, 255 unknown
    uint8_t power;   // 0 unknown, 1 battery, 2 charging, 3 full
    uint8_t conn;    // 0/1
    uint8_t caps;    // bit0 motion, bit1 touch
} ds4b_state_t;

uint32_t ds4b_crc32(const uint8_t *data, uint32_t len);
uint32_t ds4b_crc32_update(uint32_t crc, const uint8_t *data, uint32_t len); // raw (no init / final xor)

// Validates magic, version, size-for-type and CRC. Returns the type, or 0 if the packet must be dropped.
int ds4b_check(const uint8_t *p, uint32_t len);

void ds4b_header(uint8_t *p, uint8_t type, uint8_t flags, uint32_t seq, uint64_t time_us);
void ds4b_seal(uint8_t *p, uint32_t size); // writes the trailing CRC

void ds4b_build_state(uint8_t out[DS4B_SIZE_STATE], const ds4b_state_t *s, uint8_t flags, uint32_t seq, uint64_t report_time_us);
void ds4b_build_announce(uint8_t out[DS4B_SIZE_ANNOUNCE], const char *name, uint8_t conn, uint8_t battery, uint8_t subscribed,
                         uint32_t seq, uint64_t now_us);
void ds4b_build_pong(uint8_t out[DS4B_SIZE_PONG], uint64_t t0, uint64_t t1, uint32_t seq, uint64_t now_us);

static inline uint16_t ds4b_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t ds4b_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t ds4b_rd64(const uint8_t *p) { return (uint64_t)ds4b_rd32(p) | ((uint64_t)ds4b_rd32(p + 4) << 32); }
