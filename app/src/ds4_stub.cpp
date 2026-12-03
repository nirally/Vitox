// Vitox 0.4: stand-in for the DS4 bridge while it is left out of the build (VITOX_DS4=0): always off, never present.
#include "ds4_bridge.h"
#if !VITOX_DS4
namespace vitox::ds4 {
std::string target_of(const Settings &) { return {}; }
void load(const std::wstring &) {}
void shutdown() {}
Settings settings() { return {}; }
void set_settings(const Settings &) {}
TransportStatus status() { return {}; }
void rediscover() {}
bool debug_overlay() { return false; }
bool touch_indicator() { return false; }
bool touches(VitoxPadTouch out[2]) {
    out[0] = out[1] = VitoxPadTouch{};
    return false;
}
bool latest(Sample &, bool &fresh) {
    fresh = false;
    return false;
}
bool present() { return false; }
uint32_t generation() { return 0; }
bool pad(VitoxPadReading *) { return false; }
bool extra(VitoxPadExtra *) { return false; }
uint32_t rear_hold_sdl_bit() { return 0; }
const wchar_t *rear_hold_name(RearHold) { return L"Off"; }
std::wstring state_text(const TransportStatus &) { return L"Off"; }
Transport *udp_transport() { return nullptr; }
} // namespace vitox::ds4
#endif
