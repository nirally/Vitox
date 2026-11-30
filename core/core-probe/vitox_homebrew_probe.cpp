// Vitox M5B homebrew probe - RETIRED with the upstream sync (late 2026). The app no longer runs it (the M8A launcher
// replaced it) and it used Vita3K's old kernel thread API. The previous implementation is in
// vitox_homebrew_probe.cpp.pre-upstream-sync.
#include "vitox_homebrew_probe.h"

#include <cstring>

extern "C" VitoxHomebrewResult vitox_homebrew_probe_run(const VitoxCoreHost *host, const wchar_t *install_src, const wchar_t *local_state,
    const wchar_t *dev_root) {
    (void)install_src;
    (void)local_state;
    (void)dev_root;
    if (host && host->log)
        host->log("Vitox M5B homebrew probe: retired (replaced by the M8A launcher)");
    VitoxHomebrewResult r;
    std::memset(&r, 0, sizeof(r));
    return r;
}
