// Vitox DS4 bridge for the Raspberry Pi Pico W: DualShock 4 (Bluetooth) -> UDP (Wi-Fi), protocol v1.
//
// Pico LED: fast blink = joining Wi-Fi, slow blink = Wi-Fi up but no controller, steady = controller connected.
// Serial log (USB, 115200): status line every 10 s.
#include <stdio.h>
#include <string.h>

#include "ds4_bt.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/stats.h"
#include "lwip/udp.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "proto.h"
#include "wifi_config.h"

#ifndef BRIDGE_NAME
#define BRIDGE_NAME "vitox-ds4-picow"
#endif

#ifndef WIFI_PM
#define WIFI_PM CYW43_PERFORMANCE_PM // see wifi_tick: power save off starves Bluetooth on the shared radio
#endif

#ifndef BTC_MODE
#define BTC_MODE 0 // see wifi_tick; -1 = leave the firmware default
#endif

static int32_t btc_target = BTC_MODE;   // runtime copy (serial command '0'..'5', or 'd' = leave default)
static uint32_t wifi_pm_mode; // = WIFI_PM, set in main; runtime copy (serial commands 'n', 'p', 'a')

#define LEASE_US 3000000u
#define KEEPALIVE_US 100000u
#define HEARTBEAT_US 1000000u
#define MAX_RATE_HZ 500u
#define WIFI_RETRY_US 15000000u
#define STATS_US 10000000u

static struct udp_pcb *pcb;

static struct {
    bool on;
    ip_addr_t addr;
    uint16_t port;
    uint64_t until_us;
    uint32_t min_interval_us;
    uint8_t lb_mode, r, g, b;
} sub;

static bool dirty;
static uint64_t last_send_us, last_hb_us;
static uint32_t seq_state, seq_announce, seq_pong;
static uint32_t stat_sent, stat_reports_at_mark;
static uint32_t rx_total, rx_bad, rx_bcast;
static uint32_t stat_sent_exp; // packets sent, for the experiment
static uint64_t stat_mark_us;

static bool wifi_up;
static uint64_t wifi_attempt_us;

static void send_buf(const ip_addr_t *addr, uint16_t port, const uint8_t *data, uint16_t len) {
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, len, PBUF_RAM);
    if (!p)
        return;
    memcpy(p->payload, data, len);
    udp_sendto(pcb, p, addr, port);
    pbuf_free(p);
}

static void send_state(uint8_t flags, uint64_t time_us, uint64_t now) {
    uint8_t b[DS4B_SIZE_STATE];
    ds4b_build_state(b, ds4bt_state(), flags, seq_state++, time_us);
    send_buf(&sub.addr, sub.port, b, sizeof(b));
    stat_sent++;
    stat_sent_exp++;
    last_send_us = now;
}

// A fresh controller report: send it now unless the rate limit says wait (then the tick sends the newest one).
// Bluetooth arrival timing (for the coexistence experiment and the status line).
static uint64_t bt_last_us;
static uint32_t bt_n, bt_gaps20;
static uint64_t bt_max_gap_us;

static void bt_timing(uint64_t t) {
    if (bt_last_us) {
        uint64_t g = t - bt_last_us;
        if (g > bt_max_gap_us)
            bt_max_gap_us = g;
        if (g > 20000)
            bt_gaps20++;
    }
    bt_last_us = t;
    bt_n++;
}

// CYW43439 integer iovars (firmware variables), e.g. "btc_mode".
static int iovar_get_int(const char *name, int32_t *out) {
    uint8_t buf[32] = {0};
    size_t n = strlen(name) + 1;
    memcpy(buf, name, n);
    int rc = cyw43_ioctl(&cyw43_state, CYW43_IOCTL_GET_VAR, sizeof(buf), buf, CYW43_ITF_STA);
    memcpy(out, buf, 4);
    return rc;
}

static int iovar_set_int(const char *name, int32_t v) {
    uint8_t buf[32] = {0};
    size_t n = strlen(name) + 1;
    memcpy(buf, name, n);
    memcpy(buf + n, &v, 4);
    return cyw43_ioctl(&cyw43_state, CYW43_IOCTL_SET_VAR, n + 4, buf, CYW43_ITF_STA);
}

#ifdef COEX_EXPERIMENT
// Experiment: while streaming to a subscriber, cycle the CYW43439 Bluetooth/Wi-Fi coexistence mode ("btc_mode"
// iovar) and log the Bluetooth arrival timing for each.
static bool wifi_hold_off; // (kept for wifi_tick; unused here)

static void coex_tick(uint64_t now) {
    static const int32_t modes[] = {-1, 0, 1, 2, 3, 4, 5, -1}; // -1 = the firmware's original mode
    static const int nmodes = sizeof(modes) / sizeof(modes[0]);
    static int ph = -1;
    static int32_t orig = -1;
    static uint64_t ph_start;
    if (ph >= nmodes)
        return;
    if (!sub.on || !ds4bt_state()->conn || strcmp(ds4bt_phase(), "ready") != 0) {
        if (ph >= 0) {
            printf("[coex] stream stopped, experiment aborted\n");
            if (orig >= 0)
                iovar_set_int("btc_mode", orig);
            ph = nmodes;
        }
        return;
    }
    if (ph >= 0 && now - ph_start < 12000000u)
        return;
    if (ph >= 0) {
        float s = (now - ph_start) / 1e6f;
        int32_t cur = -99;
        iovar_get_int("btc_mode", &cur);
        printf("[coex] btc_mode %ld (read back %ld): reports %.0f/s, gaps>20ms %lu, max gap %.1f ms, sent %.0f/s\n",
               (long)(modes[ph] < 0 ? orig : modes[ph]), (long)cur, bt_n / s, (unsigned long)bt_gaps20,
               bt_max_gap_us / 1000.0f, stat_sent_exp / s);
    } else {
        int rc = iovar_get_int("btc_mode", &orig);
        printf("[coex] original btc_mode %ld (rc %d)\n", (long)orig, rc);
    }
    ph++;
    if (ph >= nmodes) {
        printf("[coex] done\n");
        return;
    }
    int32_t m = modes[ph] < 0 ? orig : modes[ph];
    int rc = iovar_set_int("btc_mode", m);
    printf("[coex] set btc_mode %ld (rc %d)\n", (long)m, rc);
    ph_start = time_us_64();
    bt_n = bt_gaps20 = 0;
    bt_max_gap_us = 0;
    stat_sent_exp = 0;
}
#endif

static void on_report(uint64_t report_time_us) {
    bt_timing(report_time_us);
    dirty = true;
    uint64_t now = time_us_64();
    if (sub.on && now - last_send_us >= sub.min_interval_us) {
        send_state(0, report_time_us, now);
        dirty = false;
    }
}

static void udp_rx(void *arg, struct udp_pcb *upcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
    (void)arg;
    (void)upcb;
    uint8_t buf[64];
    uint16_t len = p->tot_len;
    if (len > sizeof(buf)) {
        pbuf_free(p);
        return;
    }
    pbuf_copy_partial(p, buf, len, 0);
    pbuf_free(p);
    rx_total++;
    if (ip4_addr_isbroadcast(ip4_current_dest_addr(), netif_default))
        rx_bcast++;
    uint64_t now = time_us_64();
    const ds4b_state_t *st = ds4bt_state();
    int type = ds4b_check(buf, len);
    if (!type)
        rx_bad++;
    switch (type) {
    case DS4B_DISCOVER: {
        uint8_t out[DS4B_SIZE_ANNOUNCE];
        ds4b_build_announce(out, BRIDGE_NAME, st->conn, st->battery, sub.on, seq_announce++, now);
        send_buf(addr, ds4b_rd16(buf + 20), out, sizeof(out));
        break;
    }
    case DS4B_SUBSCRIBE: {
        uint16_t data_port = ds4b_rd16(buf + 20);
        uint16_t rate = ds4b_rd16(buf + 22);
        if (rate == 0 || rate > MAX_RATE_HZ)
            rate = MAX_RATE_HZ;
        if (!sub.on || !ip_addr_cmp(&sub.addr, addr) || sub.port != data_port)
            printf("[net] streaming to %s:%u (max %u Hz)\n", ipaddr_ntoa(addr), data_port, rate);
        ip_addr_copy(sub.addr, *addr);
        sub.port = data_port;
        sub.min_interval_us = 1000000u / rate;
        sub.lb_mode = buf[24];
        sub.r = buf[25], sub.g = buf[26], sub.b = buf[27];
        sub.until_us = now + LEASE_US;
        sub.on = true;
        break;
    }
    case DS4B_UNSUBSCRIBE:
        if (sub.on && ip_addr_cmp(&sub.addr, addr)) {
            printf("[net] %s unsubscribed\n", ipaddr_ntoa(addr));
            sub.on = false;
        }
        break;
    case DS4B_PING: {
        uint8_t out[DS4B_SIZE_PONG];
        uint64_t t0 = ds4b_rd64(buf + 20);
        ds4b_build_pong(out, t0, now, seq_pong++, time_us_64());
        send_buf(addr, (sub.on && ip_addr_cmp(&sub.addr, addr)) ? sub.port : port, out, sizeof(out));
        break;
    }
    default:
        break; // bad packet or not for a bridge: drop silently
    }
}

static void lightbar_tick(uint64_t now) {
    const ds4b_state_t *st = ds4bt_state();
    if (!st->conn)
        return;
    if (sub.on && sub.lb_mode == 1)
        ds4bt_set_lightbar(sub.r, sub.g, sub.b, 0, 0);
    else if (!sub.on)
        ds4bt_set_lightbar(0, 0, 40, 0, 0); // dim blue: connected, nobody listening
    else if (st->battery != 255 && st->battery < 10)
        ds4bt_set_lightbar(255, 0, 0, 100, 100); // red, slow blink (1 s on / 1 s off)
    else if (st->battery != 255 && st->battery <= 20)
        ds4bt_set_lightbar(255, 100, 0, 0, 0); // orange
    else
        ds4bt_set_lightbar(0, 255, 0, 0, 0); // green
    (void)now;
}

static void bridge_tick(uint64_t now) {
    if (sub.on && now > sub.until_us) {
        printf("[net] subscription from %s expired (no SUBSCRIBE for 3 s)\n", ipaddr_ntoa(&sub.addr));
        sub.on = false;
    }
    if (!sub.on)
        return;
    const ds4b_state_t *st = ds4bt_state();
    if (st->conn) {
        if (dirty && now - last_send_us >= sub.min_interval_us) {
            send_state(0, ds4bt_report_time(), now);
            dirty = false;
        } else if (now - last_send_us >= KEEPALIVE_US) {
            send_state(1, now, now); // keep-alive: repeat the last state
        }
    } else if (now - last_hb_us >= HEARTBEAT_US) {
        send_state(1, now, now); // heartbeat: no controller
        last_hb_us = now;
    }
}

// Wi-Fi network: stored in flash by flash-picow.ps1 (wifi_config.c), or built in (wifi_secrets.cmake, development only)
static wifi_creds_t creds;
static bool have_creds;

static void load_creds(void) {
    have_creds = wifi_config_load(&creds);
    if (have_creds) {
        printf("[wifi] network '%s' (stored in flash)\n", creds.ssid);
        return;
    }
#ifdef WIFI_SSID
    memset(&creds, 0, sizeof(creds));
    strncpy(creds.ssid, WIFI_SSID, WIFI_SSID_MAX);
    strncpy(creds.pass, WIFI_PASSWORD, WIFI_PASS_MAX);
    have_creds = creds.ssid[0] != 0;
    if (have_creds)
        printf("[wifi] network '%s' (built in)\n", creds.ssid);
#endif
    if (!have_creds)
        printf("[wifi] no network set up: run flash-picow.ps1 (it sends the Wi-Fi name and password over USB)\n");
}

static void wifi_tick(uint64_t now) {
    if (!have_creds)
        return;
#ifdef COEX_EXPERIMENT
    if (wifi_hold_off) {
        wifi_up = false;
        return;
    }
#endif
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    bool up = link == CYW43_LINK_UP;
    if (up && !wifi_up) {
        // Keep Wi-Fi power save ON (PM2 "performance"). Measured on the Pico W with a DS4 (2026-12-03): power save
        // OFF keeps the Wi-Fi radio listening all the time, it wins the shared-antenna arbitration, and the DS4
        // reports arrive in bursts (93/s, 247 gaps > 20 ms per 15 s). PM2 sleeps between beacons and stays awake
        // while we transmit: 238 reports/s, 15 gaps.
        int pm_rc = cyw43_wifi_pm(&cyw43_state, wifi_pm_mode);
        printf("[wifi] power save mode 0x%08lx (rc %d)\n", (unsigned long)wifi_pm_mode, pm_rc);
        printf("[wifi] connected to '%s', IP %s, name %s\n", creds.ssid, ip4addr_ntoa(netif_ip4_addr(netif_default)),
               BRIDGE_NAME);
    } else if (!up && wifi_up) {
        printf("[wifi] link lost (%d), reconnecting\n", link);
        wifi_attempt_us = 0;
    }
    wifi_up = up;
    if (up)
        return;
    bool failed = link == CYW43_LINK_BADAUTH || link == CYW43_LINK_NONET || link == CYW43_LINK_FAIL;
    if (wifi_attempt_us == 0 || now - wifi_attempt_us > WIFI_RETRY_US || (failed && now - wifi_attempt_us > 3000000u)) {
        if (link == CYW43_LINK_BADAUTH)
            printf("[wifi] wrong password for '%s'\n", creds.ssid);
        else if (link == CYW43_LINK_NONET)
            printf("[wifi] network '%s' not found (2.4 GHz only)\n", creds.ssid);
        printf("[wifi] joining '%s'\n", creds.ssid);
        cyw43_arch_wifi_connect_async(creds.ssid, creds.pass, creds.pass[0] ? CYW43_AUTH_WPA2_MIXED_PSK : CYW43_AUTH_OPEN);
        wifi_attempt_us = now;
    }
}

// Bluetooth/Wi-Fi coexistence mode of the shared radio. Measured while streaming (2026-12-03): the firmware default
// (1) gives Bluetooth short windows, so DS4 reports arrive in bursts of ~5 every 62.5 ms (94/s, 200 gaps > 20 ms per
// 12 s); mode 0 (no arbitration) passes the full 250/s (7 gaps). Checked once a second while Wi-Fi is up and set
// again whenever it differs (on connect, and if anything puts the default back).
static void btc_tick(uint64_t now) {
    static uint64_t last_us;
    static uint32_t resets;
    if (btc_target < 0 || !wifi_up || now - last_us < 1000000u)
        return;
    last_us = now;
    int32_t cur = -1;
    if (iovar_get_int("btc_mode", &cur) != 0 || cur == btc_target)
        return;
    int rc = iovar_set_int("btc_mode", btc_target);
    resets++;
    printf("[wifi] btc_mode was %ld, set to %d again (rc %d, reset #%lu, bt %s, %s)\n", (long)cur, (int)btc_target, rc,
           (unsigned long)resets, ds4bt_phase(), sub.on ? "subscribed" : "no subscriber");
}

static int hexval(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// "<hex>" -> text (max bytes); false on bad hex or too long
static bool unhex(const char *h, size_t n, char *out, size_t max) {
    if (n % 2 || n / 2 > max)
        return false;
    for (size_t i = 0; i < n / 2; i++) {
        int a = hexval(h[2 * i]), b = hexval(h[2 * i + 1]);
        if (a < 0 || b < 0)
            return false;
        out[i] = (char)(a * 16 + b);
    }
    out[n / 2] = 0;
    return strlen(out) == n / 2; // no NUL inside
}

// line commands from flash-picow.ps1:
//   WIFI <ssid hex> <password hex>   store the network in flash and join it
//   INFO                             one status line
static void serial_line(char *line) {
    if (strncmp(line, "WIFI ", 5) == 0) {
        char *a = line + 5, *sp = strchr(a, ' ');
        wifi_creds_t c;
        memset(&c, 0, sizeof(c));
        if (!sp || !unhex(a, (size_t)(sp - a), c.ssid, WIFI_SSID_MAX) || !unhex(sp + 1, strlen(sp + 1), c.pass, WIFI_PASS_MAX) ||
            !c.ssid[0]) {
            printf("[cfg] error: bad WIFI line\n");
            return;
        }
        if (c.pass[0] && strlen(c.pass) < 8) {
            printf("[cfg] error: a WPA2 password has at least 8 characters\n");
            return;
        }
        if (!wifi_config_save(&c)) {
            printf("[cfg] error: saving to flash failed\n");
            return;
        }
        creds = c;
        have_creds = true;
        printf("[cfg] wifi saved for '%s'\n", creds.ssid);
        if (wifi_up)
            cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        wifi_up = false;
        wifi_attempt_us = 0; // wifi_tick joins the new network now
    } else if (strcmp(line, "INFO") == 0) {
        printf("[cfg] info fw %d.%d.%d | wifi '%s' %s %s | bt %s %s\n", FW_MAJOR, FW_MINOR, FW_PATCH, have_creds ? creds.ssid : "",
               have_creds ? "set" : "not-set", wifi_up ? ip4addr_ntoa(netif_ip4_addr(netif_default)) : "down", ds4bt_phase(), ds4bt_addr());
    }
}

// Serial (USB) commands. Lines starting with an upper-case letter are line commands (serial_line); single lower-case
// characters / digits tune without reflashing: n/p/a = Wi-Fi power save none/performance/aggressive, 0..5 = coexistence
// mode (btc_mode), d = stop forcing btc_mode, s = print settings.
static void serial_tick(void) {
    static char line[200];
    static size_t len;
    static bool in_line;
    int c = getchar_timeout_us(0);
    if (c < 0)
        return;
    if (in_line || (c >= 'A' && c <= 'Z')) {
        in_line = true;
        if (c == '\r' || c == '\n') {
            line[len] = 0;
            serial_line(line);
            len = 0;
            in_line = false;
        } else if (len + 1 < sizeof(line)) {
            line[len++] = (char)c;
        }
        return;
    }
    if (c == 'n' || c == 'p' || c == 'a') {
        wifi_pm_mode = c == 'n' ? CYW43_NONE_PM : c == 'p' ? CYW43_PERFORMANCE_PM : CYW43_AGGRESSIVE_PM;
        int rc = wifi_up ? cyw43_wifi_pm(&cyw43_state, wifi_pm_mode) : 0;
        printf("[cmd] wifi power save %s (0x%08lx, rc %d)\n", c == 'n' ? "none" : c == 'p' ? "performance" : "aggressive",
               (unsigned long)wifi_pm_mode, rc);
    } else if (c >= '0' && c <= '5') {
        btc_target = c - '0';
        int rc = wifi_up ? iovar_set_int("btc_mode", btc_target) : 0;
        printf("[cmd] btc_mode %d (rc %d)\n", (int)btc_target, rc);
    } else if (c == 'd') {
        btc_target = -1;
        printf("[cmd] btc_mode no longer forced\n");
    } else if (c == 's') {
        int32_t cur = -1;
        uint32_t pm = 0;
        if (wifi_up) {
            iovar_get_int("btc_mode", &cur);
            cyw43_wifi_get_pm(&cyw43_state, &pm);
        }
        printf("[cmd] btc_mode now %ld (target %ld), wifi pm 0x%08lx\n", (long)cur, (long)btc_target, (unsigned long)pm);
    }
}

static void led_tick(uint64_t now) {
    static bool led;
    bool on;
    if (!have_creds)
        on = (now % 1500000) < 120000 || ((now % 1500000) >= 300000 && (now % 1500000) < 420000); // double blink: set up Wi-Fi
    else if (!wifi_up)
        on = (now / 125000) & 1; // fast blink
    else if (!ds4bt_state()->conn)
        on = (now / 500000) & 1; // slow blink
    else
        on = true;
    if (on != led) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
        led = on;
    }
}

static void stats_tick(uint64_t now) {
    if (now - stat_mark_us < STATS_US)
        return;
    float span = (now - stat_mark_us) / 1e6f;
    uint32_t reports = ds4bt_report_count();
    const ds4b_state_t *st = ds4bt_state();
    int32_t rssi = 0;
    if (wifi_up)
        cyw43_wifi_get_rssi(&cyw43_state, &rssi);
    printf("[stat] wifi %s rssi %ld | bt %s %s | raw %lu | reports %.0f/s | sent %.0f/s | battery %u | %s\n",
           wifi_up ? ip4addr_ntoa(netif_ip4_addr(netif_default)) : "down", (long)rssi, ds4bt_phase(), ds4bt_addr(), (unsigned long)ds4bt_raw_count(),
           (reports - stat_reports_at_mark) / span, stat_sent / span, st->battery,
           sub.on ? "subscribed" : "no subscriber");
    printf("[rx] udp %lu (broadcast %lu, bad %lu) | lwip link %u ip %u/%u drop udp %u/%u drop\n", (unsigned long)rx_total,
           (unsigned long)rx_bcast, (unsigned long)rx_bad, lwip_stats.link.recv, lwip_stats.ip.recv, lwip_stats.ip.drop,
           lwip_stats.udp.recv, lwip_stats.udp.drop);
    stat_mark_us = now;
    stat_reports_at_mark = reports;
    stat_sent = 0;
}

int main(void) {
    stdio_init_all();
    if (cyw43_arch_init()) {
        printf("cyw43 init failed\n");
        return 1;
    }
    printf("\nVitox DS4 bridge (Pico W) %d.%d.%d '%s', protocol v%d, control port %d\n", FW_MAJOR, FW_MINOR, FW_PATCH,
           BRIDGE_NAME, DS4B_VERSION, DS4B_CONTROL_PORT);
    cyw43_arch_enable_sta_mode();
    wifi_pm_mode = WIFI_PM;
    load_creds();

    pcb = udp_new_ip_type(IPADDR_TYPE_ANY);
    udp_bind(pcb, IP_ANY_TYPE, DS4B_CONTROL_PORT);
    udp_recv(pcb, udp_rx, NULL);

    ds4bt_init(on_report, BRIDGE_NAME);

    stat_mark_us = time_us_64();
    for (;;) {
        cyw43_arch_poll();
        uint64_t now = time_us_64();
        wifi_tick(now);
        ds4bt_tick(now);
        lightbar_tick(now);
        bridge_tick(now);
        led_tick(now);
        btc_tick(now);
        serial_tick();
        stats_tick(now);
#ifdef COEX_EXPERIMENT
        coex_tick(now);
#endif
        cyw43_arch_wait_for_work_until(make_timeout_time_us(500));
    }
}
