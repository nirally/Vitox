// Vitox upstream-sync (late 2026): upstream's pause overlay (overlay/src/pause_overlay.cpp) talks to the Qt/SDL
// frontend's app::AppSessionController. Vitox has its own quick menu and never creates a session controller, so
// renderer.cpp never builds a pause overlay; these three members only satisfy the linker.
#include <app/session_controller.h>

namespace app {
bool AppSessionController::set_pause_reason(AppSessionPauseReason, bool) { return false; }
void AppSessionController::request_stop() {}
const std::string AppSessionController::get_active_app_title() { return {}; }
} // namespace app
