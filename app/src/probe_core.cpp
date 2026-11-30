// Vitox M3/M3.1 - Vita3K core link. Calls into vitox_core.lib (real Vita3K mem / cpu / kernel /
// loader / nids / SceRtcUser / SceSysmem sources built out-of-tree for WindowsStore) through its plain C ABI.
#include "common.h"

#include <vitox_core_probe.h>

namespace vitox {

namespace {

void core_log(const char *line) { log_line(Log::Core, "%s", line); }

} // namespace

void probe_core() {
    // upstream sync (late 2026): the M3/M4 core self-test is retired (it tested Vita3K's old CPU/thread/loader API)
    const VitoxCoreHost host{ &core_log, &mem_snapshot };
    (void)vitox_core_probe_run(&host);
    set_status(&Status::core, "core self-test retired (covered by the launcher)");
    log_line(Log::Core, "Core self-test retired (covered by the launcher)");
}

} // namespace vitox
