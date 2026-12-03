// Vitox 0.4: the DS4 bridge is compiled only with VITOX_DS4=1 (it ships later; ds4_stub.cpp stands in)
#if VITOX_DS4
// Vitox 0.3.1.0: the DS4 bridge hub (ds4_bridge.h): setting, newest-sample hand-off, failsafe, mapping to Vitox input.
// Transport-agnostic: it only sees ds4::Sample from whatever Transport is running (UDP today).
#include "common.h"
#include "ds4_bridge.h"
#include "ds4_protocol.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>

namespace vitox::ds4 {

namespace {

namespace P = ds4proto;

constexpr int64_t kFailsafeUs = 200000;  // protocol 5.2: neutral after 200 ms without a STATE
constexpr int64_t kPresenceUs = 3000000; // the pad slot disappears 3 s after the last connected STATE
constexpr float kPi = 3.14159265358979f;
constexpr float kGravity = 9.80665f;

int64_t now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- newest sample: single writer (transport thread), many readers, no lock (seqlock) ----
std::atomic<uint32_t> g_seq{ 0 };
Sample g_slot{};
std::atomic<bool> g_have{ false };
std::atomic<int64_t> g_last_conn_us{ 0 }; // last STATE with conn = 1

class HubSink final : public Sink {
public:
    void on_sample(const Sample &s) override {
        const uint32_t q = g_seq.load(std::memory_order_relaxed);
        g_seq.store(q + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(&g_slot, &s, sizeof(Sample));
        std::atomic_thread_fence(std::memory_order_release);
        g_seq.store(q + 2, std::memory_order_release);
        g_have.store(true, std::memory_order_release);
        if (s.conn)
            g_last_conn_us.store(s.rx_us, std::memory_order_relaxed);
    }
};
HubSink g_sink;

bool read_slot(Sample &out) {
    if (!g_have.load(std::memory_order_acquire))
        return false;
    for (;;) {
        const uint32_t a = g_seq.load(std::memory_order_acquire);
        if (a & 1)
            continue;
        std::memcpy(&out, &g_slot, sizeof(Sample));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_seq.load(std::memory_order_relaxed) == a)
            return true;
    }
}

// ---- the setting ----
std::mutex g_cfg_m;
Settings g_cfg;               // guarded by g_cfg_m
std::wstring g_path;
std::atomic<bool> g_enabled{ false };
std::atomic<int> g_rear{ 0 };
std::atomic<bool> g_debug{ false };
std::atomic<bool> g_touch_ind{ false }; // 0.4.0.2
bool g_transport_on = false;  // guarded by g_cfg_m

const char *rear_key(RearHold r) {
    switch (r) {
    case RearHold::Share: return "share";
    case RearHold::PS: return "ps";
    case RearHold::Off: return "off";
    default: return "touchpad";
    }
}
const char *mode_key(TargetMode m) {
    switch (m) {
    case TargetMode::Picked: return "picked";
    case TargetMode::Manual: return "manual";
    default: return "auto";
    }
}

void save_locked() {
    if (g_path.empty())
        return;
    std::ofstream f(g_path, std::ios::trunc);
    f << "# Vitox DS4 bridge (Settings > DS4 Bridge). mode=auto|picked|manual, rear_hold=touchpad|share|ps|off\n";
    f << "enabled=" << (g_cfg.enabled ? 1 : 0) << "\n";
    f << "mode=" << mode_key(g_cfg.mode) << "\n";
    f << "picked=" << g_cfg.picked << "\n";
    f << "manual_ip=" << g_cfg.manual_ip << "\n";
    f << "rear_hold=" << rear_key(g_cfg.rear) << "\n";
    f << "debug_overlay=" << (g_cfg.debug_overlay ? 1 : 0) << "\n";
    f << "touch_indicator=" << (g_cfg.touch_indicator ? 1 : 0) << "\n";
}

void apply_locked() {
    g_enabled = g_cfg.enabled;
    g_rear = static_cast<int>(g_cfg.rear);
    g_debug = g_cfg.enabled && g_cfg.debug_overlay;
    g_touch_ind = g_cfg.enabled && g_cfg.touch_indicator;
    Transport *t = udp_transport();
    if (g_cfg.enabled && !g_transport_on) {
        t->start(&g_sink, target_of(g_cfg));
        g_transport_on = true;
    } else if (!g_cfg.enabled && g_transport_on) {
        t->stop();
        g_transport_on = false;
        g_have = false;
        g_last_conn_us = 0;
    } else if (g_cfg.enabled) {
        t->set_target(target_of(g_cfg));
    }
}

// ---- the pad slot's presence (changes -> generation, so the core re-registers controllers) ----
std::atomic<bool> g_present_last{ false };
std::atomic<uint32_t> g_gen{ 0 };

// protocol buttons -> SDL3 gamepad bits (VitoxPadReading): Cross SOUTH, Circle EAST, Square WEST, Triangle NORTH,
// Share BACK, PS GUIDE, Options START, L3/R3 sticks, L1/R1 shoulders, D-pad; the touchpad click is SDL's TOUCHPAD (20)
uint32_t to_sdl(uint32_t b) {
    struct M {
        uint32_t from, to;
    };
    static constexpr M k[] = { { P::BtnCross, 0 }, { P::BtnCircle, 1 }, { P::BtnSquare, 2 }, { P::BtnTriangle, 3 }, { P::BtnShare, 4 },
        { P::BtnPS, 5 }, { P::BtnOptions, 6 }, { P::BtnL3, 7 }, { P::BtnR3, 8 }, { P::BtnL1, 9 }, { P::BtnR1, 10 }, { P::BtnUp, 11 },
        { P::BtnDown, 12 }, { P::BtnLeft, 13 }, { P::BtnRight, 14 }, { P::BtnTouch, 20 } };
    uint32_t r = 0;
    for (const M &m : k)
        if (b & m.from)
            r |= 1u << m.to;
    return r;
}
uint32_t rear_proto_bit(RearHold r) {
    switch (r) {
    case RearHold::Touchpad: return P::BtnTouch;
    case RearHold::Share: return P::BtnShare;
    case RearHold::PS: return P::BtnPS;
    default: return 0;
    }
}
float clampf(float v, float lo, float hi) { return std::isnan(v) ? 0.0f : v < lo ? lo : v > hi ? hi : v; }

// motion timestamps for Vita3K: a local clock advanced by the bridge's report spacing (bounded), so a network hiccup
// or a bridge restart never feeds a huge integration step
std::mutex g_motion_m;
uint32_t g_motion_seq = 0;
uint64_t g_motion_bridge_us = 0, g_motion_local_us = 0;
bool g_motion_init = false;

} // namespace

std::string target_of(const Settings &s) {
    switch (s.mode) {
    case TargetMode::Picked: return s.picked;
    case TargetMode::Manual: return s.manual_ip;
    default: return std::string();
    }
}

void load(const std::wstring &local_state) {
    std::lock_guard<std::mutex> lock(g_cfg_m);
    g_path = local_state + L"\\vitox-ds4.txt";
    std::ifstream f(g_path);
    for (std::string line; f && std::getline(f, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos)
            continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "enabled")
            g_cfg.enabled = v == "1";
        else if (k == "mode")
            g_cfg.mode = v == "picked" ? TargetMode::Picked : v == "manual" ? TargetMode::Manual : TargetMode::Auto;
        else if (k == "picked")
            g_cfg.picked = v;
        else if (k == "manual_ip")
            g_cfg.manual_ip = v;
        else if (k == "rear_hold")
            g_cfg.rear = v == "share" ? RearHold::Share : v == "ps" ? RearHold::PS : v == "off" ? RearHold::Off : RearHold::Touchpad;
        else if (k == "debug_overlay")
            g_cfg.debug_overlay = v == "1";
        else if (k == "touch_indicator")
            g_cfg.touch_indicator = v != "0";
    }
    log_line(Log::Core, "ds4 bridge: setting %s, mode %s%s%s, rear touch hold %s, debug overlay %s", g_cfg.enabled ? "ON" : "off", mode_key(g_cfg.mode),
        target_of(g_cfg).empty() ? "" : " ", target_of(g_cfg).c_str(), rear_key(g_cfg.rear), g_cfg.debug_overlay ? "on" : "off");
    apply_locked();
}

void shutdown() {
    std::lock_guard<std::mutex> lock(g_cfg_m);
    if (g_transport_on) {
        udp_transport()->stop();
        g_transport_on = false;
    }
}

Settings settings() {
    std::lock_guard<std::mutex> lock(g_cfg_m);
    return g_cfg;
}

void set_settings(const Settings &s) {
    std::lock_guard<std::mutex> lock(g_cfg_m);
    g_cfg = s;
    save_locked();
    apply_locked();
}

TransportStatus status() {
    if (!g_enabled.load())
        return TransportStatus{};
    return udp_transport()->status();
}

bool debug_overlay() { return g_debug.load(std::memory_order_relaxed); }
bool touch_indicator() { return g_touch_ind.load(std::memory_order_relaxed); }

void rediscover() {
    if (g_enabled.load())
        udp_transport()->rediscover();
}

bool latest(Sample &out, bool &fresh) {
    if (!g_enabled.load() || !read_slot(out))
        return false;
    fresh = out.conn && now_us() - out.rx_us <= kFailsafeUs;
    return true;
}

bool present() {
    const bool p = g_enabled.load() && g_have.load() && now_us() - g_last_conn_us.load() <= kPresenceUs;
    if (g_present_last.exchange(p) != p) {
        g_gen.fetch_add(1);
        log_line(Log::Core, "ds4 bridge: DS4 pad slot %s", p ? "ADDED" : "REMOVED");
    }
    return p;
}

uint32_t generation() {
    present();
    return g_gen.load();
}

uint32_t rear_hold_sdl_bit() { return to_sdl(rear_proto_bit(static_cast<RearHold>(g_rear.load()))); }

bool pad(VitoxPadReading *out) {
    if (!present())
        return false;
    *out = VitoxPadReading{};
    Sample s;
    bool fresh = false;
    if (!latest(s, fresh) || !fresh)
        return true; // failsafe: neutral
    out->buttons = to_sdl(s.buttons) & ~rear_hold_sdl_bit(); // the rear-touch modifier never reaches the game
    out->lx = clampf(s.lx, -1, 1);
    out->ly = clampf(s.ly, -1, 1);
    out->rx = clampf(s.rx, -1, 1);
    out->ry = clampf(s.ry, -1, 1);
    out->lt = clampf(s.l2, 0, 1);
    out->rt = clampf(s.r2, 0, 1);
    return true;
}

bool extra(VitoxPadExtra *out) {
    if (!present())
        return false;
    *out = VitoxPadExtra{};
    Sample s;
    bool fresh = false;
    const bool have = latest(s, fresh);
    std::lock_guard<std::mutex> lock(g_motion_m);
    const uint64_t now = static_cast<uint64_t>(now_us());
    out->caps = 1u; // a DS4 always has motion: at rest values while stale
    if (!have || !fresh) {
        out->gyro[0] = out->gyro[1] = out->gyro[2] = 0;
        out->accel[0] = 0, out->accel[1] = kGravity, out->accel[2] = 0;
        g_motion_local_us = std::max(g_motion_local_us + 1, now);
        g_motion_init = false;
        out->sensor_us = g_motion_local_us;
        return true;
    }
    if (s.caps & 1u) {
        if (!g_motion_init) {
            g_motion_init = true;
            g_motion_local_us = std::max(g_motion_local_us + 1, now);
            g_motion_seq = s.seq;
            g_motion_bridge_us = s.bridge_us;
        } else if (s.seq != g_motion_seq) {
            const int64_t d = static_cast<int64_t>(s.bridge_us - g_motion_bridge_us);
            g_motion_local_us += static_cast<uint64_t>(d < 1 ? 1 : d > 50000 ? 50000 : d);
            g_motion_seq = s.seq;
            g_motion_bridge_us = s.bridge_us;
        }
        for (int i = 0; i < 3; ++i) {
            out->gyro[i] = clampf(s.gyro[i], -4000, 4000) * (kPi / 180.0f);
            out->accel[i] = clampf(s.accel[i], -16, 16) * kGravity;
        }
    } else {
        out->accel[1] = kGravity;
        g_motion_local_us = std::max(g_motion_local_us + 1, now);
    }
    out->sensor_us = g_motion_local_us;
    if (s.caps & 2u) {
        out->caps |= 2u;
        for (int i = 0; i < 2; ++i) {
            out->touch[i].down = s.touch[i].active != 0;
            out->touch[i].id = s.touch[i].id;
            out->touch[i].x = clampf(s.touch[i].x / 1919.0f, 0, 1);
            out->touch[i].y = clampf(s.touch[i].y / 942.0f, 0, 1);
        }
        const uint32_t hold = rear_proto_bit(static_cast<RearHold>(g_rear.load()));
        out->rear = hold && (s.buttons & hold);
    }
    return true;
}

// 0.4.0.2: the touchpad fingers of the newest fresh sample, without touching the motion state (the touch indicator)
bool touches(VitoxPadTouch out[2]) {
    out[0] = out[1] = VitoxPadTouch{};
    if (!present())
        return false;
    Sample s;
    bool fresh = false;
    if (!latest(s, fresh) || !fresh || !(s.caps & 2u))
        return false;
    for (int i = 0; i < 2; ++i) {
        out[i].down = s.touch[i].active != 0;
        out[i].id = s.touch[i].id;
        out[i].x = clampf(s.touch[i].x / 1919.0f, 0, 1);
        out[i].y = clampf(s.touch[i].y / 942.0f, 0, 1);
    }
    return true;
}

const wchar_t *rear_hold_name(RearHold r) {
    switch (r) {
    case RearHold::Share: return L"Hold Share";
    case RearHold::PS: return L"Hold PS";
    case RearHold::Off: return L"Off (front only)";
    default: return L"Hold touchpad click";
    }
}

std::wstring state_text(const TransportStatus &st) {
    switch (st.state) {
    case LinkState::Off: return L"Off";
    case LinkState::Searching: return L"Searching for a bridge…";
    case LinkState::Connecting: return L"Connecting to " + widen(st.target) + L"…";
    case LinkState::NoController: return L"Bridge connected · no DualShock 4 (press PS on the controller)";
    case LinkState::Streaming: return L"Connected · DualShock 4 streaming";
    case LinkState::Error: return L"Network error: " + widen(st.error);
    }
    return L"";
}

} // namespace vitox::ds4
#endif // VITOX_DS4
