// Vitox 0.5.0.82 PERF: GPU command recording on a second CPU core (see vitox_cmd_thread.cpp).
#pragma once

#include <vulkan/vulkan_core.h>

// On or off for the next renderer (the app: on for consoles with slow cores). Off = every call goes straight to the driver.
extern "C" void vitox_cmd_thread_enable(bool on);

// Puts the hooks into Vulkan-Hpp's default dispatcher (once per device; the external presenter calls it before its own hooks).
void vitox_cmd_thread_install(VkDevice device);
// The calling thread (Vita3K's render thread) records through the worker from now on.
void vitox_cmd_thread_claim();
// The renderer is going away: finish everything and stop recording through the worker.
extern "C" void vitox_cmd_thread_release();
// The calling thread records through the worker.
bool vitox_cmd_thread_active();
// vkQueueSubmit in the order of the recorded commands, for callers that do not use the dispatcher.
VkResult vitox_cmd_thread_submit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence);
