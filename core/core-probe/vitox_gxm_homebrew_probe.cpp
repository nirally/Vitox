// Vitox M7A GXM homebrew probe - RETIRED with the upstream sync (late 2026). Nothing in the app calls it any more (the
// M8A launcher replaced it) and it used Vita3K's old kernel thread API. The previous implementation is in
// vitox_gxm_homebrew_probe.cpp.pre-upstream-sync.
#include "vitox_gxm_homebrew_probe.h"

#include <cstring>

extern "C" VitoxGxmHomebrewResult vitox_gxm_homebrew_probe_run(const VitoxCoreHost *host, vitox::ExternalPresenter *presenter, void (*pump)(),
    const wchar_t *install_src, const wchar_t *local_state, const wchar_t *dev_root, const wchar_t *static_assets, unsigned timeout_s, unsigned homebrew) {
    (void)presenter, (void)pump, (void)install_src, (void)local_state, (void)dev_root, (void)static_assets, (void)timeout_s, (void)homebrew;
    if (host && host->log)
        host->log("Vitox M7A GXM homebrew probe: retired (replaced by the M8A launcher)");
    VitoxGxmHomebrewResult r;
    std::memset(&r, 0, sizeof(r));
    return r;
}
