#include "ds4_bt.h"

#include <stdio.h>
#include <string.h>

#include "btstack.h"
#include "ds4_report.h"
#include "pico/time.h"

#ifndef DS4_POLL_MS
#define DS4_POLL_MS 4 // controller report interval asked for in the output report (4 ms = 250 Hz)
#endif
#define STICK_DEADZONE 0.05f
#define INQUIRY_LEN 3            // x 1.28 s of inquiry...
#define INQUIRY_PAUSE_MS 4000    // ...then this long page-scan only, so a paired DS4 can reconnect quickly
#define CALIB_RETRY_US 50000
#define CALIB_TIMEOUT_US 2000000
#define OUTPUT_MIN_GAP_US 50000

enum phase { PH_OFF, PH_SEARCH, PH_CONNECTING, PH_SETUP, PH_READY };

static enum phase phase = PH_OFF;
static ds4bt_report_fn report_cb;
static btstack_packet_callback_registration_t hci_cb;
static uint8_t hid_descriptor_storage[1024];
static uint16_t hid_cid;
static bd_addr_t peer;
static char peer_text[18];

static bool inquiry_active, have_candidate;
static bd_addr_t candidate;
static btstack_timer_source_t inquiry_timer;

static ds4b_state_t st;
static uint64_t rep_time_us;
static uint32_t rep_count;
static ds4_calib_t calib;
static ds4_still_t still;

static bool calib_pending; // GET_REPORT sent, waiting for the answer
static uint8_t calib_id;   // feature report asked for: 0x05, then 0x02 as a fallback
static uint64_t setup_start_us, calib_last_try_us;

static uint8_t out_report[78];
static uint8_t lb_want[5], lb_sent[5];
static bool lb_valid;
static uint64_t last_out_us;

static void neutral(void) {
    memset(&st, 0, sizeof(st));
    st.battery = 255;
}

static void schedule_inquiry(uint32_t ms);

static void start_inquiry(void) {
    if (phase != PH_SEARCH || inquiry_active)
        return;
    have_candidate = false;
    if (gap_inquiry_start(INQUIRY_LEN) == 0)
        inquiry_active = true;
    else
        schedule_inquiry(1000);
}

static void inquiry_timer_handler(btstack_timer_source_t *ts) {
    (void)ts;
    start_inquiry();
}

static void schedule_inquiry(uint32_t ms) {
    btstack_run_loop_remove_timer(&inquiry_timer);
    btstack_run_loop_set_timer_handler(&inquiry_timer, inquiry_timer_handler);
    btstack_run_loop_set_timer(&inquiry_timer, ms);
    btstack_run_loop_add_timer(&inquiry_timer);
}

static void enter_search(const char *why) {
    if (why)
        printf("[bt] %s; searching (hold Share + PS on the DS4 to pair, or press PS on a paired one)\n", why);
    phase = PH_SEARCH;
    hid_cid = 0;
    calib_pending = false;
    lb_valid = false;
    peer_text[0] = 0;
    neutral();
    schedule_inquiry(500);
}

static void stop_inquiry(void) {
    btstack_run_loop_remove_timer(&inquiry_timer);
    if (inquiry_active)
        gap_inquiry_stop();
}

static bool is_gamepad(uint32_t cod) {
    // Major device class 0x05 (peripheral), minor bits 0x08 (gamepad). A DS4 announces 0x002508.
    return ((cod >> 8) & 0x1F) == 0x05 && (cod & 0x3C) == 0x08;
}

static void opened(uint16_t cid) {
    hid_cid = cid;
    phase = PH_SETUP;
    setup_start_us = time_us_64();
    calib_last_try_us = 0;
    calib_pending = false;
    calib_id = 0x05;
    ds4_calib_default(&calib);
    ds4_still_reset(&still);
    lb_valid = false;
    neutral();
    st.conn = 1;
    snprintf(peer_text, sizeof(peer_text), "%s", bd_addr_to_str(peer));
    printf("[bt] controller %s connected, reading calibration\n", peer_text);
}

static uint32_t raw_count, raw_dumped;

static void dump(const char *what, const uint8_t *r, uint16_t len) {
    printf("[bt] %s len %u:", what, len);
    for (uint16_t i = 0; i < len && i < 48; i++)
        printf(" %02x", r[i]);
    printf("\n");
}

static uint64_t last_dump_us;

static void handle_report(const uint8_t *r, uint16_t len) {
    // This BTstack version passes the HID transaction header (0xA1 = DATA | INPUT) through: skip it.
    if (len > 1 && r[0] == 0xA1)
        r++, len--;
    raw_count++;
    uint64_t t = time_us_64();
    if (raw_dumped < 3 || t - last_dump_us > 5000000u) {
        raw_dumped++;
        last_dump_us = t;
        dump("report", r, len);
    }
    if (phase != PH_SETUP && phase != PH_READY)
        return;
    uint64_t now = time_us_64();
    if (!ds4_parse_input(r, len, &calib, &still, now, STICK_DEADZONE, &st))
        return;
    rep_time_us = now;
    rep_count++;
    if (report_cb)
        report_cb(now);
}

static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET)
        return;
    bd_addr_t addr;
    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE:
        if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING) {
            gap_local_bd_addr(addr);
            printf("[bt] radio up, address %s\n", bd_addr_to_str(addr));
            enter_search("ready");
        }
        break;
    case GAP_EVENT_INQUIRY_RESULT: {
        uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
        gap_event_inquiry_result_get_bd_addr(packet, addr);
        if (is_gamepad(cod) && !have_candidate && phase == PH_SEARCH) {
            printf("[bt] found gamepad %s (class 0x%06lx), pairing\n", bd_addr_to_str(addr), (unsigned long)cod);
            bd_addr_copy(candidate, addr);
            have_candidate = true;
            gap_inquiry_stop();
        }
        break;
    }
    case GAP_EVENT_INQUIRY_COMPLETE:
        inquiry_active = false;
        if (phase != PH_SEARCH)
            break;
        if (have_candidate) {
            have_candidate = false;
            bd_addr_copy(peer, candidate);
            phase = PH_CONNECTING;
            uint8_t status = hid_host_connect(candidate, HID_PROTOCOL_MODE_REPORT, &hid_cid);
            if (status != ERROR_CODE_SUCCESS) {
                printf("[bt] connect failed to start (0x%02x)\n", status);
                enter_search(NULL);
            }
        } else {
            schedule_inquiry(INQUIRY_PAUSE_MS);
        }
        break;
    case HCI_EVENT_MODE_CHANGE:
        printf("[bt] link mode %u (0 active, 2 sniff), interval %u slots, status 0x%02x\n",
               hci_event_mode_change_get_mode(packet), hci_event_mode_change_get_interval(packet),
               hci_event_mode_change_get_status(packet));
        break;
    case HCI_EVENT_PIN_CODE_REQUEST:
        hci_event_pin_code_request_get_bd_addr(packet, addr);
        gap_pin_code_response(addr, "0000");
        break;
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
        hci_event_user_confirmation_request_get_bd_addr(packet, addr);
        gap_ssp_confirmation_response(addr);
        break;
    case HCI_EVENT_HID_META:
        switch (hci_event_hid_meta_get_subevent_code(packet)) {
        case HID_SUBEVENT_INCOMING_CONNECTION: {
            uint16_t cid = hid_subevent_incoming_connection_get_hid_cid(packet);
            if (phase == PH_SEARCH) {
                hid_subevent_incoming_connection_get_address(packet, peer);
                printf("[bt] incoming connection from %s\n", bd_addr_to_str(peer));
                stop_inquiry();
                phase = PH_CONNECTING;
                hid_cid = cid;
                hid_host_accept_connection(cid, HID_PROTOCOL_MODE_REPORT);
            } else {
                hid_host_decline_connection(cid); // one controller at a time
            }
            break;
        }
        case HID_SUBEVENT_CONNECTION_OPENED: {
            uint8_t status = hid_subevent_connection_opened_get_status(packet);
            if (status != ERROR_CODE_SUCCESS) {
                printf("[bt] connection failed (0x%02x)\n", status);
                enter_search(NULL);
                break;
            }
            hid_subevent_connection_opened_get_bd_addr(packet, peer);
            opened(hid_subevent_connection_opened_get_hid_cid(packet));
            break;
        }
        case HID_SUBEVENT_REPORT:
            if (hid_subevent_report_get_hid_cid(packet) != hid_cid && raw_dumped < 3)
                printf("[bt] report for cid %u, ours %u\n", hid_subevent_report_get_hid_cid(packet), hid_cid);
            if (hid_subevent_report_get_hid_cid(packet) == hid_cid)
                handle_report(hid_subevent_report_get_report(packet), hid_subevent_report_get_report_len(packet));
            break;
        case HID_SUBEVENT_GET_REPORT_RESPONSE: {
            calib_pending = false;
            const uint8_t *r = hid_subevent_get_report_response_get_report(packet);
            uint16_t len = hid_subevent_get_report_response_get_report_len(packet);
            uint8_t hs = hid_subevent_get_report_response_get_handshake_status(packet);
            if (len > 1 && r[0] == 0xA3) // DATA | FEATURE transaction header passed through
                r++, len--;
            printf("[bt] feature 0x%02x: handshake %u, %u bytes\n", calib_id, hs, len);
            if (len)
                dump("feature", r, len);
            if (hs == HID_HANDSHAKE_PARAM_TYPE_SUCCESSFUL && ds4_calib_parse(&calib, r, len)) {
                printf("[bt] factory calibration OK (gyro %.4f %.4f %.4f deg/s per count)\n", (double)calib.gyro_scale[0],
                       (double)calib.gyro_scale[1], (double)calib.gyro_scale[2]);
            } else if (calib_id == 0x05) {
                calib_id = 0x02; // try the USB calibration report next (the tick sends it)
                calib_last_try_us = 0;
                break;
            } else {
                printf("[bt] calibration not usable: using defaults\n");
            }
            phase = PH_READY;
            printf("[bt] controller ready\n");
            break;
        }
        case HID_SUBEVENT_CONNECTION_CLOSED:
            printf("[bt] controller %s disconnected\n", peer_text);
            enter_search(NULL);
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }
}

void ds4bt_init(ds4bt_report_fn on_report, const char *local_name) {
    report_cb = on_report;
    neutral();
    l2cap_init();
    sdp_init();
    hid_host_init(hid_descriptor_storage, sizeof(hid_descriptor_storage));
    hid_host_register_packet_handler(packet_handler);

    gap_set_local_name(local_name);
    gap_set_class_of_device(0x2C010C); // computer / laptop-ish host
    // No sniff mode: in sniff the DS4 only talks at its sniff anchors and its reports arrive in bursts every ~50 ms.
    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_auto_accept(1);
    gap_set_bondable_mode(1);
    gap_connectable_control(1); // a paired DS4 connects to us when PS is pressed
    gap_discoverable_control(0);

    hci_cb.callback = packet_handler;
    hci_add_event_handler(&hci_cb);
    hci_power_control(HCI_POWER_ON);
}

void ds4bt_tick(uint64_t now) {
    if (phase == PH_SETUP && !calib_pending) {
        if (now - setup_start_us > CALIB_TIMEOUT_US) {
            printf("[bt] no calibration answer: using defaults\n");
            phase = PH_READY;
        } else if (now - calib_last_try_us >= CALIB_RETRY_US) {
            calib_last_try_us = now;
            // Asking for feature report 0x05 also switches the DS4 from basic (0x01) to full (0x11) reports.
            if (hid_host_send_get_report(hid_cid, HID_REPORT_TYPE_FEATURE, calib_id) == ERROR_CODE_SUCCESS)
                calib_pending = true;
        }
    }
    if (phase == PH_SETUP && calib_pending && now - setup_start_us > CALIB_TIMEOUT_US) {
        printf("[bt] calibration request timed out: using defaults\n");
        calib_pending = false; // hid_host stays in its wait state until the answer; output reports may still pass
        phase = PH_READY;
    }
    if (phase == PH_READY && (!lb_valid || memcmp(lb_want, lb_sent, sizeof(lb_want)) != 0) &&
        now - last_out_us >= OUTPUT_MIN_GAP_US) {
        ds4_build_output(out_report, DS4_POLL_MS, lb_want[0], lb_want[1], lb_want[2], lb_want[3], lb_want[4]);
        if (hid_host_send_report(hid_cid, out_report[0], out_report + 1, sizeof(out_report) - 1) == ERROR_CODE_SUCCESS) {
            memcpy(lb_sent, lb_want, sizeof(lb_sent));
            lb_valid = true;
        }
        last_out_us = now;
    }
}

const ds4b_state_t *ds4bt_state(void) { return &st; }
uint64_t ds4bt_report_time(void) { return rep_time_us; }
uint32_t ds4bt_report_count(void) { return rep_count; }
uint32_t ds4bt_raw_count(void) { return raw_count; }

void ds4bt_set_lightbar(uint8_t r, uint8_t g, uint8_t b, uint8_t blink_on, uint8_t blink_off) {
    lb_want[0] = r, lb_want[1] = g, lb_want[2] = b, lb_want[3] = blink_on, lb_want[4] = blink_off;
}

const char *ds4bt_phase(void) {
    switch (phase) {
    case PH_OFF: return "radio off";
    case PH_SEARCH: return "searching";
    case PH_CONNECTING: return "connecting";
    case PH_SETUP: return "setting up";
    case PH_READY: return "ready";
    }
    return "?";
}

const char *ds4bt_addr(void) { return peer_text; }
bool ds4bt_factory_calibration(void) { return calib.factory; }
