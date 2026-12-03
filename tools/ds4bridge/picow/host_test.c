// PC unit test for the parts of the Pico W bridge that do not need hardware (ds4_report.c, proto.c).
// Prints PASS/FAIL lines, then the packets it built as "PKT <name> <hex>" for tools/ds4bridge/picow/host_check.py,
// which cross-checks them against the reference implementation (ds4bridge.py).
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ds4_report.h"

static int fails;
#define CHECK(name, cond)                                                                                              \
    do {                                                                                                               \
        if (cond)                                                                                                      \
            printf("PASS %s\n", name);                                                                                 \
        else {                                                                                                         \
            printf("FAIL %s\n", name);                                                                                 \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static void put16(uint8_t *p, int v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void hex(const char *name, const uint8_t *p, int n) {
    printf("PKT %s ", name);
    for (int i = 0; i < n; i++)
        printf("%02x", p[i]);
    printf("\n");
}

static bool near(float a, float b, float tol) { return fabsf(a - b) <= tol; }

int main(void) {
    // --- calibration feature report 0x05 (Bluetooth layout), typical values of a real DS4
    uint8_t cal[41] = {0x05};
    put16(cal + 1, 3), put16(cal + 3, -2), put16(cal + 5, 1);           // biases
    put16(cal + 7, 8800), put16(cal + 9, 8800), put16(cal + 11, 8800);  // plus
    put16(cal + 13, -8800), put16(cal + 15, -8800), put16(cal + 17, -8800); // minus
    put16(cal + 19, 540), put16(cal + 21, 540);                         // speed +/-
    put16(cal + 23, 8200), put16(cal + 25, -8100);                      // accel x +/-
    put16(cal + 27, 8300), put16(cal + 29, -8000);                      // accel y
    put16(cal + 31, 8150), put16(cal + 33, -8150);                      // accel z
    ds4_calib_t c;
    CHECK("calibration parses", ds4_calib_parse(&c, cal, sizeof(cal)) && c.factory);
    CHECK("gyro scale ~1080/17600", near(c.gyro_scale[1], 1080.0f / 17600.0f, 1e-3f));
    CHECK("accel y bias 150", near(c.accel_bias[1], 150.0f, 0.01f));

    ds4_calib_t bad;
    uint8_t zero[41] = {0x05};
    CHECK("all-zero calibration rejected", !ds4_calib_parse(&bad, zero, sizeof(zero)));
    CHECK("wrong report id rejected", !ds4_calib_parse(&bad, cal + 1, 40));

    // --- full input report 0x11
    uint8_t r[78] = {0x11, 0xC0, 0x00};
    uint8_t *cm = r + 3;
    cm[0] = 255, cm[1] = 128, cm[2] = 128, cm[3] = 0;  // LX right, right stick up
    cm[4] = 0x20 | 0x01;                               // Cross + D-pad NE
    cm[5] = 0x02 | 0x20;                               // R1 + Options
    cm[6] = 0x02;                                      // touchpad click
    cm[7] = 0, cm[8] = 255;                            // L2 0, R2 full
    put16(cm + 12, 0), put16(cm + 14, (int)(90.0f / c.gyro_scale[1])), put16(cm + 16, 0); // yaw 90 deg/s
    put16(cm + 18, 0), put16(cm + 20, 150 + (8300 + 8000) / 2), put16(cm + 22, 0);       // +1 g on Y
    cm[29] = 0x05;                                     // battery level 5, on battery -> 55 %
    r[35] = 1;                                         // one touch report
    uint8_t *tp = r + 36;
    tp[1] = 0x07, tp[2] = 0xFF & 1919, tp[3] = (uint8_t)((1919 >> 8) | ((942 & 0x0F) << 4)), tp[4] = (uint8_t)(942 >> 4);
    tp[5] = 0x80; // second finger up

    ds4b_state_t st;
    memset(&st, 0, sizeof(st));
    ds4_still_t still;
    ds4_still_reset(&still);
    CHECK("input parses", ds4_parse_input(r, sizeof(r), &c, &still, 0, 0.05f, &st));
    CHECK("lx = +1, ly = 0", near(st.lx, 1.0f, 0.01f) && near(st.ly, 0.0f, 0.01f));
    CHECK("ry = -1 (up), rx = 0", near(st.ry, -1.0f, 0.01f) && near(st.rx, 0.0f, 0.01f));
    uint32_t want = BTN_CROSS | BTN_UP | BTN_RIGHT | BTN_R1 | BTN_OPTIONS | BTN_TOUCH;
    CHECK("buttons", st.buttons == want);
    CHECK("triggers", st.l2 == 0.0f && near(st.r2, 1.0f, 1e-6f));
    CHECK("gyro yaw 90", near(st.gyro[1], 90.0f, 0.2f) && st.gyro[0] == 0.0f);
    CHECK("accel +1 g on Y", near(st.accel[1], 1.0f, 0.001f) && near(st.accel[0], -0.0061f, 0.01f));
    CHECK("battery 55 % on battery", st.battery == 55 && st.power == 1);
    CHECK("touch 0 at bottom-right", st.touch[0].active && st.touch[0].id == 7 && st.touch[0].x == 1919 && st.touch[0].y == 942);
    CHECK("touch 1 up", !st.touch[1].active);
    CHECK("caps motion+touch, conn", st.caps == 3 && st.conn == 1);

    // still-period bias: 1.5 s of a constant 1 deg/s drift on X is learned and removed
    ds4_still_reset(&still);
    put16(cm + 12, (int)(1.0f / c.gyro_scale[0])), put16(cm + 14, 0);
    for (int i = 0; i <= 400; i++)
        ds4_parse_input(r, sizeof(r), &c, &still, (uint64_t)i * 4000, 0.05f, &st);
    CHECK("still bias learned", still.have_bias && fabsf(st.gyro[0]) < 0.05f);

    // basic report 0x01 (before full mode)
    uint8_t basic[10] = {0x01, 128, 128, 0, 128, 0x08, 0x00, 0x00, 0, 0};
    ds4b_state_t sb;
    memset(&sb, 0, sizeof(sb));
    CHECK("basic report parses", ds4_parse_input(basic, sizeof(basic), &c, NULL, 0, 0.05f, &sb));
    CHECK("basic: rx = -1, no dpad, no caps", near(sb.rx, -1.0f, 0.01f) && sb.buttons == 0 && sb.caps == 0);

    // battery decode
    uint8_t b, p;
    ds4_battery(0x10 | 3, &b, &p);
    CHECK("cable charging 35 %", b == 35 && p == 2);
    ds4_battery(0x10 | 11, &b, &p);
    CHECK("cable full", b == 100 && p == 3);
    ds4_battery(0x0A, &b, &p);
    CHECK("battery 100 %", b == 100 && p == 1);

    // --- packets
    uint8_t pkt[92];
    put16(cm + 12, 0), put16(cm + 14, (int)(90.0f / c.gyro_scale[1]));
    ds4_parse_input(r, sizeof(r), &c, NULL, 0, 0.05f, &st);
    ds4b_build_state(pkt, &st, 0, 7, 123456789ull);
    CHECK("state packet checks", ds4b_check(pkt, DS4B_SIZE_STATE) == DS4B_STATE);
    pkt[30] ^= 1;
    CHECK("corrupted packet dropped", ds4b_check(pkt, DS4B_SIZE_STATE) == 0);
    ds4b_build_state(pkt, &st, 0, 7, 123456789ull);
    hex("state", pkt, DS4B_SIZE_STATE);

    ds4b_state_t off;
    memset(&off, 0xAB, sizeof(off));
    off.conn = 0, off.battery = 255, off.power = 0;
    ds4b_build_state(pkt, &off, 1, 8, 5);
    hex("heartbeat", pkt, DS4B_SIZE_STATE);

    uint8_t ann[64];
    ds4b_build_announce(ann, "vitox-ds4-picow", 1, 55, 0, 3, 42);
    hex("announce", ann, sizeof(ann));
    uint8_t pong[40];
    ds4b_build_pong(pong, 1000, 2000, 4, 3000);
    hex("pong", pong, sizeof(pong));

    uint8_t outr[78];
    ds4_build_output(outr, 4, 0, 255, 0, 0, 0);
    hex("output", outr, sizeof(outr));

    printf("%s (%d failed)\n", fails ? "FAIL" : "ALL PASS", fails);
    return fails ? 1 : 0;
}
