#include "ds4_report.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// Defaults when the controller gives no usable calibration (same as SDL's PS4 driver): 1/16 deg/s, 1/8192 g.
#define GYRO_DEFAULT_SCALE (1.0f / 16.0f)
#define ACCEL_RES_PER_G 8192.0f

// Still detection for the residual gyro bias.
#define STILL_WINDOW_US 1000000u
#define STILL_MAX_RATE 4.0f   // deg/s: every axis below this...
#define STILL_MAX_SPREAD 1.5f // ...and moving less than this within the window
#define STILL_MIN_SAMPLES 50u

static int16_t s16(const uint8_t *p) { return (int16_t)(p[0] | (p[1] << 8)); }

void ds4_calib_default(ds4_calib_t *c) {
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 3; i++) {
        c->gyro_scale[i] = GYRO_DEFAULT_SCALE;
        c->accel_scale[i] = 1.0f / ACCEL_RES_PER_G;
    }
}

bool ds4_calib_parse(ds4_calib_t *c, const uint8_t *r, uint16_t len) {
    ds4_calib_t n;
    ds4_calib_default(&n);
    if (len < 35 || (r[0] != 0x05 && r[0] != 0x02))
        return false;
    // hid-playstation dualshock4_get_calibration_data: 0x05 = Bluetooth layout (all plus, then all minus),
    // 0x02 = USB layout (plus/minus pairs per axis; some third-party pads answer only this one).
    const bool usb = r[0] == 0x02;
    const int bias[3] = {s16(r + 1), s16(r + 3), s16(r + 5)};
    int plus[3], minus[3];
    for (int i = 0; i < 3; i++) {
        plus[i] = usb ? s16(r + 7 + 4 * i) : s16(r + 7 + 2 * i);
        minus[i] = usb ? s16(r + 9 + 4 * i) : s16(r + 13 + 2 * i);
    }
    const int speed_2x = s16(r + 19) + s16(r + 21);
    for (int i = 0; i < 3; i++) {
        // The controller already removes the bias from its reports (Linux uses bias 0); it only shapes the range.
        int denom = abs(plus[i] - bias[i]) + abs(minus[i] - bias[i]);
        if (denom == 0 || speed_2x <= 0)
            return false;
        float scale = (float)speed_2x / (float)denom;
        if (scale < GYRO_DEFAULT_SCALE / 2 || scale > GYRO_DEFAULT_SCALE * 2) // clones send garbage
            return false;
        n.gyro_scale[i] = scale;
    }
    for (int i = 0; i < 3; i++) {
        int ap = s16(r + 23 + 4 * i), am = s16(r + 25 + 4 * i);
        int range_2g = ap - am;
        if (range_2g <= 0)
            return false;
        float scale = 2.0f / (float)range_2g;
        if (scale < 0.5f / ACCEL_RES_PER_G || scale > 2.0f / ACCEL_RES_PER_G)
            return false;
        n.accel_bias[i] = (float)ap - range_2g / 2.0f;
        n.accel_scale[i] = scale;
    }
    n.factory = true;
    *c = n;
    return true;
}

void ds4_still_reset(ds4_still_t *s) {
    memset(s, 0, sizeof(*s));
}

static void still_feed(ds4_still_t *s, const float g[3], uint64_t now_us) {
    bool calm = true;
    for (int i = 0; i < 3; i++)
        if (fabsf(g[i]) > STILL_MAX_RATE)
            calm = false;
    if (!calm) {
        s->n = 0;
        return;
    }
    if (s->n == 0) {
        s->start_us = now_us;
        for (int i = 0; i < 3; i++)
            s->sum[i] = 0, s->lo[i] = s->hi[i] = g[i];
    }
    for (int i = 0; i < 3; i++) {
        s->sum[i] += g[i];
        if (g[i] < s->lo[i]) s->lo[i] = g[i];
        if (g[i] > s->hi[i]) s->hi[i] = g[i];
        if (s->hi[i] - s->lo[i] > STILL_MAX_SPREAD) {
            s->n = 0;
            return;
        }
    }
    s->n++;
    if (now_us - s->start_us >= STILL_WINDOW_US) {
        if (s->n >= STILL_MIN_SAMPLES) {
            for (int i = 0; i < 3; i++)
                s->bias[i] = s->sum[i] / (float)s->n;
            s->have_bias = true;
        }
        s->n = 0;
    }
}

static float stick(uint8_t v) { return ((float)v - 127.5f) / 127.5f; }

static void deadzone2(float *x, float *y, float dz) {
    float m = sqrtf(*x * *x + *y * *y);
    if (m <= dz || m == 0.0f) {
        *x = *y = 0.0f;
        return;
    }
    float k = ((m > 1.0f ? 1.0f : m) - dz) / (1.0f - dz) / m;
    *x *= k;
    *y *= k;
}

void ds4_battery(uint8_t status0, uint8_t *battery, uint8_t *power) {
    uint8_t level = status0 & 0x0F;
    if (status0 & 0x10) { // on cable
        if (level < 10) {
            *battery = (uint8_t)(level * 10 + 5);
            *power = 2;
        } else if (level <= 11) {
            *battery = 100;
            *power = 3;
        } else {
            *battery = 255;
            *power = 0;
        }
    } else {
        int pct = level * 10 + 5;
        *battery = (uint8_t)(pct > 100 ? 100 : pct);
        *power = 1;
    }
}

// Common part: sticks, buttons, triggers. c points at the X byte.
static void parse_pad(const uint8_t *c, float dz, ds4b_state_t *st) {
    st->lx = stick(c[0]);
    st->ly = stick(c[1]);
    st->rx = stick(c[2]);
    st->ry = stick(c[3]);
    deadzone2(&st->lx, &st->ly, dz);
    deadzone2(&st->rx, &st->ry, dz);
    uint8_t b0 = c[4], b1 = c[5], b2 = c[6];
    uint32_t bt = 0;
    static const uint32_t hat[8] = {BTN_UP, BTN_UP | BTN_RIGHT, BTN_RIGHT, BTN_DOWN | BTN_RIGHT,
                                    BTN_DOWN, BTN_DOWN | BTN_LEFT, BTN_LEFT, BTN_UP | BTN_LEFT};
    if ((b0 & 0x0F) < 8)
        bt |= hat[b0 & 0x0F];
    if (b0 & 0x10) bt |= BTN_SQUARE;
    if (b0 & 0x20) bt |= BTN_CROSS;
    if (b0 & 0x40) bt |= BTN_CIRCLE;
    if (b0 & 0x80) bt |= BTN_TRIANGLE;
    if (b1 & 0x01) bt |= BTN_L1;
    if (b1 & 0x02) bt |= BTN_R1;
    if (b1 & 0x04) bt |= BTN_L2;
    if (b1 & 0x08) bt |= BTN_R2;
    if (b1 & 0x10) bt |= BTN_SHARE;
    if (b1 & 0x20) bt |= BTN_OPTIONS;
    if (b1 & 0x40) bt |= BTN_L3;
    if (b1 & 0x80) bt |= BTN_R3;
    if (b2 & 0x01) bt |= BTN_PS;
    if (b2 & 0x02) bt |= BTN_TOUCH;
    st->buttons = bt;
    st->l2 = c[7] / 255.0f;
    st->r2 = c[8] / 255.0f;
}

static void parse_touch_point(const uint8_t *p, ds4b_touch_t *t) {
    if (p[0] & 0x80) { // bit 7 set = no finger
        memset(t, 0, sizeof(*t));
        return;
    }
    t->active = 1;
    t->id = p[0] & 0x7F;
    t->x = (uint16_t)(p[1] | ((p[2] & 0x0F) << 8));
    t->y = (uint16_t)((p[2] >> 4) | (p[3] << 4));
}

bool ds4_parse_input(const uint8_t *r, uint16_t len, const ds4_calib_t *c, ds4_still_t *still, uint64_t now_us,
                     float deadzone, ds4b_state_t *st) {
    if (len >= 10 && r[0] == 0x01) {
        // Basic report (before the calibration request switches the controller to full reports): pad only.
        parse_pad(r + 1, deadzone, st);
        memset(st->gyro, 0, sizeof(st->gyro));
        st->accel[0] = 0, st->accel[1] = 1, st->accel[2] = 0;
        memset(st->touch, 0, sizeof(st->touch));
        st->caps = 0;
        st->conn = 1;
        return true;
    }
    if (len < 47 || r[0] != 0x11)
        return false;
    const uint8_t *cm = r + 3; // struct dualshock4_input_report_common
    parse_pad(cm, deadzone, st);
    float g[3];
    for (int i = 0; i < 3; i++) {
        g[i] = s16(cm + 12 + 2 * i) * c->gyro_scale[i];
        st->accel[i] = ((float)s16(cm + 18 + 2 * i) - c->accel_bias[i]) * c->accel_scale[i];
    }
    if (still)
        still_feed(still, g, now_us);
    for (int i = 0; i < 3; i++)
        st->gyro[i] = g[i] - (still && still->have_bias ? still->bias[i] : 0.0f);
    ds4_battery(cm[29], &st->battery, &st->power);
    uint8_t num = r[35];
    if (num > 4)
        num = 4;
    if (num > 0 && len >= 36 + 9 * num) {
        const uint8_t *tr = r + 36 + 9 * (num - 1); // newest touch report
        parse_touch_point(tr + 1, &st->touch[0]);
        parse_touch_point(tr + 5, &st->touch[1]);
    }
    st->caps = 0x03;
    st->conn = 1;
    return true;
}

void ds4_build_output(uint8_t out[78], uint8_t poll_ms, uint8_t r, uint8_t g, uint8_t b, uint8_t blink_on, uint8_t blink_off) {
    memset(out, 0, 78);
    out[0] = 0x11;
    out[1] = (uint8_t)(0xC0 | (poll_ms & 0x0F)); // HID + CRC32 flags, report interval in ms
    out[2] = 0x00;
    out[3] = 0x02 | 0x04;                        // valid: lightbar colour + lightbar blink (motors untouched)
    out[8] = r;
    out[9] = g;
    out[10] = b;
    out[11] = blink_on;
    out[12] = blink_off;
    static const uint8_t seed = 0xA2; // HID DATA | OUTPUT transaction header
    uint32_t crc = ds4b_crc32_update(0xFFFFFFFFu, &seed, 1);
    crc = ds4b_crc32_update(crc, out, 74) ^ 0xFFFFFFFFu;
    out[74] = (uint8_t)crc;
    out[75] = (uint8_t)(crc >> 8);
    out[76] = (uint8_t)(crc >> 16);
    out[77] = (uint8_t)(crc >> 24);
}
