#include "proto.h"

#include <string.h>

static uint32_t crc_table[256];
static bool crc_ready;

static void crc_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
    crc_ready = true;
}

uint32_t ds4b_crc32_update(uint32_t crc, const uint8_t *data, uint32_t len) {
    if (!crc_ready)
        crc_init();
    for (uint32_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

uint32_t ds4b_crc32(const uint8_t *data, uint32_t len) { return ds4b_crc32_update(0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu; }

static uint32_t size_of_type(int type) {
    switch (type) {
    case DS4B_STATE: return DS4B_SIZE_STATE;
    case DS4B_DISCOVER: return DS4B_SIZE_DISCOVER;
    case DS4B_ANNOUNCE: return DS4B_SIZE_ANNOUNCE;
    case DS4B_SUBSCRIBE: return DS4B_SIZE_SUBSCRIBE;
    case DS4B_UNSUBSCRIBE: return DS4B_SIZE_UNSUBSCRIBE;
    case DS4B_PING: return DS4B_SIZE_PING;
    case DS4B_PONG: return DS4B_SIZE_PONG;
    default: return 0;
    }
}

int ds4b_check(const uint8_t *p, uint32_t len) {
    if (len < 24 || memcmp(p, "DS4B", 4) != 0 || p[4] != DS4B_VERSION)
        return 0;
    int type = p[5];
    if (size_of_type(type) != len)
        return 0;
    if (ds4b_crc32(p, len - 4) != ds4b_rd32(p + len - 4))
        return 0;
    return type;
}

static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
static void wr64(uint8_t *p, uint64_t v) {
    wr32(p, (uint32_t)v);
    wr32(p + 4, (uint32_t)(v >> 32));
}
static void wrf(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    wr32(p, u);
}

void ds4b_header(uint8_t *p, uint8_t type, uint8_t flags, uint32_t seq, uint64_t time_us) {
    memcpy(p, "DS4B", 4);
    p[4] = DS4B_VERSION;
    p[5] = type;
    p[6] = DS4B_SOURCE_PICOW;
    p[7] = flags;
    wr32(p + 8, seq);
    wr64(p + 12, time_us);
}

void ds4b_seal(uint8_t *p, uint32_t size) { wr32(p + size - 4, ds4b_crc32(p, size - 4)); }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void ds4b_build_state(uint8_t out[DS4B_SIZE_STATE], const ds4b_state_t *s, uint8_t flags, uint32_t seq, uint64_t report_time_us) {
    memset(out, 0, DS4B_SIZE_STATE);
    ds4b_header(out, DS4B_STATE, flags, seq, report_time_us);
    if (s->conn) {
        wr32(out + 20, s->buttons & 0x3FFFFu);
        wrf(out + 24, clampf(s->lx, -1, 1));
        wrf(out + 28, clampf(s->ly, -1, 1));
        wrf(out + 32, clampf(s->rx, -1, 1));
        wrf(out + 36, clampf(s->ry, -1, 1));
        wrf(out + 40, clampf(s->l2, 0, 1));
        wrf(out + 44, clampf(s->r2, 0, 1));
        for (int i = 0; i < 3; i++) {
            wrf(out + 48 + 4 * i, s->gyro[i]);
            wrf(out + 60 + 4 * i, s->accel[i]);
        }
        for (int t = 0; t < 2; t++) {
            uint8_t *q = out + 72 + 6 * t;
            const ds4b_touch_t *tp = &s->touch[t];
            if (tp->active) {
                q[0] = 1;
                q[1] = tp->id & 0x7F;
                wr16(q + 2, tp->x > 1919 ? 1919 : tp->x);
                wr16(q + 4, tp->y > 942 ? 942 : tp->y);
            }
        }
        out[87] = s->caps;
    }
    out[84] = s->battery;
    out[85] = s->power;
    out[86] = s->conn ? 1 : 0;
    ds4b_seal(out, DS4B_SIZE_STATE);
}

void ds4b_build_announce(uint8_t out[DS4B_SIZE_ANNOUNCE], const char *name, uint8_t conn, uint8_t battery, uint8_t subscribed,
                         uint32_t seq, uint64_t now_us) {
    memset(out, 0, DS4B_SIZE_ANNOUNCE);
    ds4b_header(out, DS4B_ANNOUNCE, 0, seq, now_us);
    size_t n = strlen(name);
    if (n > 31)
        n = 31;
    memcpy(out + 20, name, n);
    out[52] = FW_MAJOR;
    out[53] = FW_MINOR;
    out[54] = FW_PATCH;
    out[55] = conn;
    out[56] = battery;
    out[57] = subscribed;
    wr16(out + 58, DS4B_CONTROL_PORT);
    ds4b_seal(out, DS4B_SIZE_ANNOUNCE);
}

void ds4b_build_pong(uint8_t out[DS4B_SIZE_PONG], uint64_t t0, uint64_t t1, uint32_t seq, uint64_t now_us) {
    memset(out, 0, DS4B_SIZE_PONG);
    ds4b_header(out, DS4B_PONG, 0, seq, now_us);
    wr64(out + 20, t0);
    wr64(out + 28, t1);
    ds4b_seal(out, DS4B_SIZE_PONG);
}
