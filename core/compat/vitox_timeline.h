#pragma once

// 0.5.0.86 DIAGNOSTIC timeline (see vitox_cmd_thread.cpp)
#include <atomic>
struct VitoxTlEvent {
    long long t0, t1; // QueryPerformanceCounter
    unsigned tid;
    unsigned a, b;
    const char *what;
};
constexpr unsigned VITOX_TL_MAX = 6000;
extern VitoxTlEvent vitox_tl_events[VITOX_TL_MAX];
extern std::atomic<unsigned> vitox_tl_count;
extern "C" long long vitox_tl_now(); // 0 = no capture running
extern "C" void vitox_tl_add(const char *what, long long t0, unsigned a, unsigned b, unsigned min_us);
