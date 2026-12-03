// Vitox 0.3.1.0: wireless DualShock 4 through a network bridge (docs/ds4-bridge-protocol.md).
//
// Two layers:
//  * a TRANSPORT (ds4::Transport) moves protocol packets and hands decoded controller samples to a Sink. Today: UDP
//    (ds4_udp.cpp: discovery, subscription lease, ping). A USB transport would implement the same interface.
//  * the HUB (ds4_bridge.cpp) owns the setting, keeps the newest sample (lock-free, seqlock), applies the failsafe and
//    maps it to Vitox input: an extra pad slot (VITOX_HOST_DS4_SLOT) for buttons / sticks / triggers, and
//    VitoxPadExtra for the touchpad (front, or rear while the rear-touch button is held) and the motion sensors.
// The Xbox controllers keep working; Vita3K merges every pad into player 1.
#pragma once

// Vitox 0.4: 0 = the DS4 bridge is left out of the build (ds4_stub.cpp: always off, no Settings page); 1 = included
#ifndef VITOX_DS4
#define VITOX_DS4 0
#endif

#include <vitox_host_input.h>

#include <cstdint>
#include <string>
#include <vector>

namespace vitox::ds4 {

// one decoded STATE, plus when it arrived (plain data: copied through the seqlock)
struct Sample {
    uint32_t buttons;            // protocol bits (ds4proto::Button)
    float lx, ly, rx, ry, l2, r2;
    float gyro[3], accel[3];     // deg/s, g
    struct Touch {
        uint8_t active, id;
        uint16_t x, y;
    } touch[2];
    uint8_t battery, power, conn, caps;
    uint8_t source, flags;
    uint32_t seq;
    uint64_t bridge_us;          // bridge clock when it got the controller report
    int64_t rx_us;               // Vitox steady clock (microseconds) when the packet arrived
    float latency_ms;            // bridge report -> Vitox receive (needs a PONG; < 0 = not measured yet)
};

class Sink {
public:
    virtual void on_sample(const Sample &s) = 0; // called on the transport's thread; must not block or allocate
protected:
    ~Sink() = default;
};

// what the Settings page lists
struct BridgeInfo {
    std::string ip, name;
    uint8_t source = 0, conn = 0, battery = 255, subscribed = 0;
    uint8_t fw[3]{};
    double age_s = 0; // since its last ANNOUNCE
};

enum class LinkState : int {
    Off = 0,        // the setting is off
    Searching,      // looking for a bridge (discovery), none chosen yet
    Connecting,     // subscribed, no STATE received yet / for a while
    NoController,   // the bridge streams, but no DS4 is connected to it
    Streaming,      // DS4 data is arriving
    Error,          // the transport could not start (text in TransportStatus::error)
};

struct TransportStatus {
    LinkState state = LinkState::Off;
    std::string target;       // bridge IP in use ("" = none yet)
    std::string target_name;  // from its ANNOUNCE, if known
    std::string error;
    std::vector<BridgeInfo> bridges;
    float rate_hz = 0;        // STATE packets per second (last second)
    float latency_ms = -1;    // median of the last second (bridge processing + network)
    float rtt_ms = -1;        // best ping round trip of the last 10
    uint64_t packets = 0, dropped = 0, lost = 0; // received / invalid / sequence gaps
};

class Transport {
public:
    virtual ~Transport() = default;
    // target: a bridge IP, or "" to subscribe to the first bridge discovery finds
    virtual bool start(Sink *sink, const std::string &target) = 0;
    virtual void stop() = 0;
    virtual void set_target(const std::string &target) = 0;
    virtual void rediscover() = 0;
    virtual TransportStatus status() = 0; // UI only (takes a lock, copies)
};

Transport *udp_transport(); // ds4_udp.cpp (one instance)

// ---- the hub (ds4_bridge.cpp) ----
enum class RearHold : int { Touchpad = 0, Share = 1, PS = 2, Off = 3 };

enum class TargetMode : int { Auto = 0, Picked = 1, Manual = 2 };

struct Settings {
    bool enabled = false;
    TargetMode mode = TargetMode::Auto; // Auto: the first bridge discovery finds; Picked: `picked` from the list; Manual: `manual_ip`
    std::string picked;
    std::string manual_ip;
    RearHold rear = RearHold::Touchpad;
    bool debug_overlay = false;
    bool touch_indicator = true; // 0.4.0.2: show where the finger is on the DS4 touchpad (the touch cursor)
};
std::string target_of(const Settings &s); // the IP the transport subscribes to ("" = automatic)

void load(const std::wstring &local_state); // reads LocalState\vitox-ds4.txt, starts the transport if enabled
void shutdown();
Settings settings();
void set_settings(const Settings &s); // saved at once; starts / stops / retargets the transport
TransportStatus status();
void rediscover();
bool debug_overlay(); // the in-game DS4 debug overlay is on (cheap: an atomic)
bool touch_indicator(); // 0.4.0.2: draw the touch cursor while a finger is on the DS4 touchpad (cheap: an atomic)
bool touches(VitoxPadTouch out[2]); // 0.4.0.2: fingers of the newest fresh sample (no motion side effects); false = none

// newest sample (false = none yet); `fresh` = arrived within the 200 ms failsafe window and conn = 1
bool latest(Sample &out, bool &fresh);

// ---- host input side (host_input.cpp) ----
bool present();                          // the DS4 slot exists (enabled, a controller seen recently)
uint32_t generation();                   // changes when present() changes
bool pad(VitoxPadReading *out);          // mapped buttons / sticks / triggers, neutral when stale; false = not present
bool extra(VitoxPadExtra *out);          // touchpad + motion, neutral when stale; false = not present
uint32_t rear_hold_sdl_bit();            // the SDL bit the hub keeps away from the game (rear-touch modifier), 0 = none

const wchar_t *rear_hold_name(RearHold r);
std::wstring state_text(const TransportStatus &st);

} // namespace vitox::ds4
