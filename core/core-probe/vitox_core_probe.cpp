// Vitox M3/M4 core link probe - RETIRED with the upstream sync (late 2026).
// It exercised Vita3K's old CPU interface (init_cpu/run/read_reg + svc), the old thread state and the old loader paths
// directly; upstream replaced all three (CPUState merged with CPUInterface, guest code runs through the CPU backend,
// module start on EntryCall threads). The real launcher path covers the same code on every game boot.
// The previous implementation is kept next to this file as vitox_core_probe.cpp.pre-upstream-sync.
#include "vitox_core_probe.h"

#include <cstring>

extern "C" VitoxCoreResult vitox_core_probe_run(const VitoxCoreHost *host) {
    if (host && host->log)
        host->log("Vita3K core link probe: retired (upstream CPU/thread/loader rewrite); the launcher path is the test");
    VitoxCoreResult r;
    std::memset(&r, 0, sizeof(r));
    return r;
}
