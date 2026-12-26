# Vitox M3 (inventory) - out-of-tree WindowsStore BUILD-ONLY of selected Vita3K core targets.
# Uses Vita3K's own per-module CMakeLists (util, mem, http, rtc, nids, cpu, kernel) read-only from
# C:\Vitox\Vita3K; nothing is written into that tree. Static libraries only: nothing is linked into
# the Vitox app. Third-party dependencies that are not provided are deliberately left as empty
# placeholder targets so the first real blocker of each target shows up as a compile error.
cmake_minimum_required(VERSION 3.22)
# CMAKE_SYSTEM_NAME=WindowsStore makes CMake treat this as cross-compiling, which leaves
# CMAKE_SYSTEM_PROCESSOR empty; capstone's CPackConfig.txt:25 dereferences it unquoted.
if (NOT CMAKE_SYSTEM_PROCESSOR)
    set(CMAKE_SYSTEM_PROCESSOR AMD64)
endif()
project(vitox_m3_core CXX C)

if (NOT CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
    message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=WindowsStore -DCMAKE_SYSTEM_VERSION=10.0.26100.0")
endif()
# upstream-sync: guards against upstream changes report (and keep going) with -DVITOX_SUBST_REPORT=ON
function(vitox_guard_fail)
    if (VITOX_SUBST_REPORT)
        message(WARNING "VITOX-STALE guard: ${ARGV}")
    else()
        message(FATAL_ERROR ${ARGV})
    endif()
endfunction()

set(VITA3K "C:/Vitox/Vita3K" CACHE PATH "Vita3K source (read-only)")
set(VITOX_M2_DYNARMIC_BUILD "C:/Vitox/Vitox-M2/dynarmic-build" CACHE PATH "Approved W^X-shimmed Dynarmic wrapper")

# ---- same global settings as Vita3K's root CMakeLists.txt (Windows branch)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_compile_definitions(_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS _CRT_SECURE_NO_WARNINGS NOMINMAX)
file(WRITE "${CMAKE_BINARY_DIR}/vita3k/config/gitver.h"
    "#define APP_VER_HI 0\n#define APP_VER_MID 2\n#define APP_VER_LO 1\n#define APP_NUMBER 0\n")
include_directories("${CMAKE_BINARY_DIR}/vita3k/config")
# Vitox 0.2.0.10 (Killzone Mercenary: "Texture cache is full" exactly when the corruption starts): the texture cache holds
# 8192 textures instead of 1024. TextureCacheSize sizes a member array, so EVERY target must see the same header: a
# directory-wide override, searched first, created before any target.
file(READ "${VITA3K}/vita3k/renderer/include/renderer/texture_cache.h" _vx_tc)
string(FIND "${_vx_tc}" "static constexpr size_t TextureCacheSize = 1024;" _vx_tc_pos)
if (_vx_tc_pos EQUAL -1)
        vitox_guard_fail( "Vitox override texture_cache.h: TextureCacheSize line not found")
endif()
string(REPLACE "static constexpr size_t TextureCacheSize = 1024;" "static constexpr size_t TextureCacheSize = 2048; // Vitox 0.2.0.20 (was 1024; 8192 used ~1.2 GB more)" _vx_tc "${_vx_tc}")
file(WRITE "${CMAKE_BINARY_DIR}/vitox-override/renderer/texture_cache.h.tmp" "${_vx_tc}")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-override/renderer/texture_cache.h.tmp" "${CMAKE_BINARY_DIR}/vitox-override/renderer/texture_cache.h" ONLY_IF_DIFFERENT)
include_directories(BEFORE "${CMAKE_BINARY_DIR}/vitox-override")
# Vitox 0.2.0.53: VKSurfaceCache gets one extra public method (GPU -> guest read-back of a colour surface region for
# sceGxmTransferDownscale; see m6c_surface_cache.cpp). Same directory-wide override, so every target sees the same class.
file(READ "${VITA3K}/vita3k/renderer/include/renderer/vulkan/surface_cache.h" _vx_sc)
string(FIND "${_vx_sc}" "    explicit VKSurfaceCache(VKState &state);" _vx_sc_pos)
if (_vx_sc_pos EQUAL -1)
        vitox_guard_fail( "Vitox override surface_cache.h: constructor line not found")
endif()
string(REPLACE "    explicit VKSurfaceCache(VKState &state);" "    explicit VKSurfaceCache(VKState &state);\n    bool vitox_read_surface_region(MemState &mem, Address address, uint32_t width, uint32_t height, uint32_t stride_bytes); // Vitox 0.2.0.53\n    void vitox_dump_surfaces(const char *path); // Vitox 0.2.0.55 DIAGNOSTIC\n    const ColorSurfaceCacheInfo *vitox_find_surface(Address address, Address *base); // Vitox 0.2.0.58" _vx_sc "${_vx_sc}")
file(WRITE "${CMAKE_BINARY_DIR}/vitox-override/renderer/vulkan/surface_cache.h.tmp" "${_vx_sc}")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-override/renderer/vulkan/surface_cache.h.tmp" "${CMAKE_BINARY_DIR}/vitox-override/renderer/vulkan/surface_cache.h" ONLY_IF_DIFFERENT)
# M8A: the M7B.5/.6 per-scene/per-frame GPU-state diagnostics (read-only logging) are compiled in only with this option.
# Lightweight health counters (draws, pipelines, PSO failures, presents, unknown imports) are always on.
option(VITOX_DIAG_M7B "M7B.5/.6 render/display-path diagnostic logging" OFF)
if (VITOX_DIAG_M7B)
    add_compile_definitions(VITOX_DIAG_M7B)
endif()
# M8E: periodic per-frame / per-draw sample lines of the external presenter (high volume in long app sessions).
option(VITOX_DIAG_VERBOSE "periodic draw/present sample logging" OFF)
if (VITOX_DIAG_VERBOSE)
    add_compile_definitions(VITOX_DIAG_VERBOSE)
endif()

# ---- Layer 0: in-tree externals, configured the way Vita3K's external/CMakeLists.txt does
set(CMAKE_FOLDER externals)
set(CAPSTONE_ARCHITECTURE_DEFAULT OFF CACHE BOOL "" FORCE)
set(CAPSTONE_ARM_SUPPORT ON CACHE BOOL "" FORCE)
add_subdirectory("${VITA3K}/external/capstone" ext/capstone EXCLUDE_FROM_ALL)
set(FMT_INSTALL ON)  # as Vita3K: dynarmic's install(EXPORT) requires fmt in an export set
add_subdirectory("${VITA3K}/external/fmt" ext/fmt EXCLUDE_FROM_ALL)
set(SPDLOG_WCHAR_FILENAMES ON CACHE BOOL "")
set(SPDLOG_NO_THREAD_ID ON CACHE BOOL "")
set(SPDLOG_FMT_EXTERNAL ON CACHE BOOL "")
add_subdirectory("${VITA3K}/external/spdlog" ext/spdlog EXCLUDE_FROM_ALL)
add_library(miniz STATIC "${VITA3K}/external/miniz/miniz.c" "${VITA3K}/external/miniz/miniz.h")
target_include_directories(miniz PUBLIC "${VITA3K}/external/miniz")
add_library(vita-toolchain INTERFACE)
target_include_directories(vita-toolchain INTERFACE "${VITA3K}/external/vita-toolchain/src")
add_library(winsock INTERFACE)
target_link_libraries(winsock INTERFACE WS2_32 IPHLPAPI)  # WSOCK32 is not in the WindowsStore SDK set

# Dynarmic + mcl via the approved M2 wrapper (W^X ordering shim). fmt::fmt already exists, so
# Dynarmic's bundled fmt is skipped exactly as in Vita3K's own build.
add_subdirectory("${VITOX_M2_DYNARMIC_BUILD}" ext/m2-dynarmic)

# Boost: header-only use here. Vita3K links Boost::filesystem (a compiled library); building it
# for WindowsStore is a later link-stage item, not needed for static-library compilation.
add_library(vitox_boost_headers INTERFACE)
target_include_directories(vitox_boost_headers INTERFACE "${VITA3K}/external/boost")
target_compile_definitions(vitox_boost_headers INTERFACE BOOST_ALL_NO_LIB)
set(Boost_LIBRARIES vitox_boost_headers)

# SDL3: headers only (from external/sdl/include); SDL3 itself is NOT built here.
add_library(vitox_sdl3_headers INTERFACE)
target_include_directories(vitox_sdl3_headers INTERFACE "${VITA3K}/external/sdl/include")
add_library(SDL3::SDL3 ALIAS vitox_sdl3_headers)

# Not provided (Vita3K downloads/fetches them; out of scope for this inventory): empty placeholders.
add_library(ssl INTERFACE)
add_library(crypto INTERFACE)
add_library(libcurl INTERFACE)
add_library(googletest INTERFACE)  # only referenced by mem-tests, which is never built here

# ---- Layer 1..3: Vita3K targets, using Vita3K's own CMakeLists
set(CMAKE_FOLDER vita3k)
foreach (m nids util mem http rtc cpu kernel)
    add_subdirectory("${VITA3K}/vita3k/${m}" vita3k/${m})
endforeach()
# util/CMakeLists.txt: "vc_runtime_checker.cpp is directly added from the main CMakeList" - not needed for a static lib.

# ---- M3: first core LINK probe -------------------------------------------------------------
# A single static library built from an explicit subset of REAL Vita3K sources plus the Vitox
# compat layer and SDL core shim. Vita3K's own targets above stay inventory-only.
set(VITOX_M3 "${CMAKE_CURRENT_LIST_DIR}/..")
set(VITOX_CORE_VITA3K_SOURCES
    vita3k/mem/src/mem.cpp
    vita3k/mem/src/allocator.cpp
    vita3k/cpu/src/cpu.cpp
    vita3k/cpu/src/disasm.cpp
    vita3k/cpu/src/dynarmic_cpu.cpp
    vita3k/kernel/src/kernel.cpp
    vita3k/kernel/src/thread.cpp
    vita3k/kernel/src/sync_primitives.cpp
    vita3k/kernel/src/callback.cpp
    vita3k/kernel/src/debugger.cpp
    vita3k/rtc/src/rtc.cpp
    # M3.1: loader + NID table + one real module TU
    vita3k/kernel/src/load_self.cpp
    vita3k/kernel/src/relocation.cpp
    vita3k/nids/src/nids.cpp
    vita3k/modules/SceDriverUser/SceRtcUser.cpp
    vita3k/modules/SceRtc/SceRtc.cpp
)
set(VITOX_CORE_EXCLUDED
    "util/* (only arm.cpp + string_utils.cpp needed so far)"
    "util/src/hash.cpp (OpenSSL)" "util/src/net_utils.cpp (curl)" "util/src/fs_utils.cpp (SDL IOStream)"
    "util/src/logging.cpp (logging::init not used; spdlog default logger)"
    "http/*" "updater/*"
    "modules/module_parent.cpp (resolve_import switch references every export of every module)"
    "emuenv/src/emuenv.cpp (EmuEnvState ctor: all subsystem states incl. SDL3 input types)"
    "all other modules/* TUs"
)
list(APPEND VITOX_CORE_VITA3K_SOURCES
    vita3k/cpu/src/arm.cpp                   # encode_arm_inst (import stubs / export branches; upstream moved it from util/ late 2026)
    vita3k/module/src/call_result.cpp        # module bridge return path (was write_return_value.cpp)
    # 0.0.7.0 (M4.1): stateful HLE export family SceSysmem (memory blocks, SysmemState in obj_store)
    vita3k/modules/SceSysmem/SceSysmem.cpp
    vita3k/modules/SceSysmem/SceSysmemForDriver.cpp # ksceKernel{Alloc,Free}MemBlock/GetMemBlockBase (CALL_EXPORT targets)
    vita3k/packages/src/sfo.cpp              # sfo::get_data_by_key (sceKernelGetFreeMemorySize ATTRIBUTE2)
    vita3k/util/src/string_utils.cpp         # string_utils::stoi_def (same export)
)

# ---- Vitox shim: load_self.cpp ELF-dump block -> std::filesystem ---------------------------
# The only Boost.Filesystem (compiled-library) and fs_utils (SDL_IOStream TU) uses on the selected
# path are in load_self's `kernel.debugger.dump_elfs` debug block. A patched copy replaces exactly
# that block with std::filesystem + std::ofstream (same file name, same bytes). Configure fails if
# the upstream text drifts. Vita3K's tree is not modified.
function(vitox_substitute src_rel dst_name)
    set(_src "${VITA3K}/${src_rel}")
    set(_dst "${CMAKE_BINARY_DIR}/vitox-patched/${dst_name}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_src}")
    file(READ "${_src}" _t)
    string(REPLACE "\r\n" "\n" _t "${_t}")
    math(EXPR _last "${ARGC} - 1")
    if (ARGC GREATER 2) # 0.0.24.170: a call may end up with no pairs (plain copy)
    foreach (i RANGE 2 ${_last} 2)
        math(EXPR j "${i} + 1")
        set(_old "${ARGV${i}}")
        set(_new "${ARGV${j}}")
        string(REPLACE "@VITA3K@" "${VITA3K}" _new "${_new}") # upstream-sync: no hard-coded source tree in patches
        string(FIND "${_t}" "${_old}" _pos)
        if (_pos EQUAL -1)
            if (VITOX_SUBST_REPORT) # upstream-sync: list every stale pattern instead of stopping at the first
                string(SUBSTRING "${_old}" 0 160 _head)
                message(WARNING "VITOX-STALE ${dst_name} (${src_rel}) pair ${i}: ${_head}")
            else()
                message(FATAL_ERROR "Vitox shim ${dst_name}: expected upstream text not found in ${src_rel}:\n${_old}")
            endif()
        endif()
        string(REPLACE "${_old}" "${_new}" _t "${_t}")
    endforeach()
    endif()
    file(WRITE "${_dst}.tmp" "${_t}")
    file(COPY_FILE "${_dst}.tmp" "${_dst}" ONLY_IF_DIFFERENT)
    message(STATUS "Vitox shim: ${src_rel} -> ${_dst}")
endfunction()
vitox_substitute(vita3k/kernel/src/load_self.cpp load_self.cpp
[=[#include <fstream>]=]
[=[#include <filesystem> // Vitox shim
#include <fstream>]=]
[=[        fs::create_directories(dump_path);
        const auto start = dump_segments[0].p_vaddr;
        const auto end = dump_segments[last_index].p_vaddr + dump_segments[last_index].p_filesz;
        const auto elf_name = fs::path(self_path).filename().stem().string();
        const auto filename = dump_path / fmt::format("{}-{}_{}.elf", log_hex_full(start), log_hex_full(end), elf_name);
        fs_utils::dump_data(filename, dump_elf.data(), dump_elf.size());]=]
[=[        // Vitox shim: std::filesystem instead of compiled Boost.Filesystem + fs_utils::dump_data (SDL_IOStream)
        const std::filesystem::path vitox_dump_path(dump_path.native());
        std::filesystem::create_directories(vitox_dump_path);
        const auto start = dump_segments[0].p_vaddr;
        const auto end = dump_segments[last_index].p_vaddr + dump_segments[last_index].p_filesz;
        const auto elf_name = std::filesystem::path(reinterpret_cast<const char8_t *>(self_path.c_str())).filename().stem().string();
        const auto filename = vitox_dump_path / fmt::format("{}-{}_{}.elf", log_hex_full(start), log_hex_full(end), elf_name);
        std::ofstream(filename, std::ios::binary).write(reinterpret_cast<const char *>(dump_elf.data()), static_cast<std::streamsize>(dump_elf.size()));]=])
# ---- 0.1.1.10 COMPAT (start-of-game buzzer): upstream fills every new guest thread stack with 0xCC. Games that queue an
# audio buffer from their stack before writing it (seen: Killzone Mercenary, every other 256-frame buffer = 0xCCCC for the
# first ~0.3 s) then play a loud -0.4 DC square wave. Zero-filled stacks make such a buffer silent.
# ---- 0.3.0.6 COMPAT (MGS3 HD New Game hang): upstream #4228 rejects SCE_KERNEL_ATTR_NOTIFY_CB_WAKEUP_ONLY (0x800) for
# simple events; the game creates them with 0x900 (works on hardware), kept the error as the event ID and spun on it.
vitox_substitute(vita3k/kernel/src/sync_primitives.cpp sync_primitives.cpp) # upstream-sync: upstream now accepts 0x800 itself
vitox_substitute(vita3k/kernel/src/thread.cpp thread.cpp
[=[    memset(stack.get_ptr<void>().get(mem), 0xcc, this->stack_size);]=]
[=[    memset(stack.get_ptr<void>().get(mem), 0, this->stack_size); // Vitox 0.1.1.10: upstream 0xcc (audible as a buzz)]=]
[=[#include <util/log.h>]=]
[=[#include <util/log.h>

// Vitox 0.3.3.30 (God of War Collection black screen): on the PS Vita, threads pinned to the same single core at the same
// priority never run at the same time - one runs until it blocks. libfios2's SceFiosCallback and SceFiosIO threads (core 2,
// priority 66) take the SceFiosChunk and SceFiosScheduler lightweight mutexes in opposite orders, which only works under that
// rule; run truly in parallel here they deadlocked and every file read waited forever. FIOS threads pinned to one core
// therefore take turns per (core, priority): the turn is taken before guest code runs, kept through kernel calls that do
// not block, and handed on when the thread waits (kernel or host wait), parks or ends. Other threads are unaffected.
#include <bit>
#include <chrono>
#include <mutex>
#include <condition_variable>
#include <cstring>
#include <map>
namespace {
struct VitoxTurn {
    std::mutex m;
    std::condition_variable cv;
    const void *owner = nullptr;
};
std::mutex vitox_turns_m;
std::map<uint64_t, VitoxTurn> vitox_turns;
std::map<const void *, VitoxTurn *> vitox_turn_held;
bool vitox_turn_eligible(const char *name, SceInt32 aff) {
    return std::popcount(static_cast<uint32_t>(aff)) == 1 && std::strncmp(name, "SceFios", 7) == 0;
}
void vitox_turn_release(const void *t) {
    VitoxTurn *turn = nullptr;
    {
        const std::lock_guard<std::mutex> g(vitox_turns_m);
        const auto it = vitox_turn_held.find(t);
        if (it == vitox_turn_held.end())
            return;
        turn = it->second;
        vitox_turn_held.erase(it);
    }
    {
        const std::lock_guard<std::mutex> g(turn->m);
        if (turn->owner == t)
            turn->owner = nullptr;
    }
    turn->cv.notify_all();
}
template <typename F>
void vitox_turn_acquire(const void *t, const char *name, SceInt32 aff, int prio, F &&should_stop) {
    if (!vitox_turn_eligible(name, aff))
        return;
    VitoxTurn *turn;
    {
        const std::lock_guard<std::mutex> g(vitox_turns_m);
        if (vitox_turn_held.count(t))
            return;
        turn = &vitox_turns[(static_cast<uint64_t>(static_cast<uint32_t>(aff)) << 32) | static_cast<uint32_t>(prio)];
    }
    std::unique_lock<std::mutex> l(turn->m);
    while (turn->owner && turn->owner != t) {
        turn->cv.wait_for(l, std::chrono::milliseconds(5));
        if (turn->owner && turn->owner != t) {
            l.unlock();
            const bool stop = should_stop();
            l.lock();
            if (stop)
                return; // ending: run without the turn rather than wait on it
        }
    }
    turn->owner = t;
    l.unlock();
    const std::lock_guard<std::mutex> g(vitox_turns_m);
    vitox_turn_held[t] = turn;
}
} // namespace]=]
[=[    vfp_area.save(cpu->get_context());
    update_status(ThreadStatus::waiting);]=]
[=[    vfp_area.save(cpu->get_context());
    update_status(ThreadStatus::waiting);
    vitox_turn_release(this); // Vitox 0.3.3.30: a waiting thread hands its core turn on]=]
[=[        lock.unlock();
        const GuestExit exit = cpu->run(step]=]
[=[        lock.unlock();
        vitox_turn_acquire(this, name, affinity_mask, priority, [&] { lock.lock(); const bool e = exiting(); lock.unlock(); return e; }); // Vitox 0.3.3.30
        const GuestExit exit = cpu->run(step]=]
[=[        cv.wait(lock, [&] { return status == ThreadStatus::running || exiting(); });]=]
[=[        if (status != ThreadStatus::running)
            vitox_turn_release(this); // Vitox 0.3.3.30: parked (dormant or busy elsewhere)
        cv.wait(lock, [&] { return status == ThreadStatus::running || exiting(); });]=]
[=[    } while (finish_run(lock));]=]
[=[    } while (finish_run(lock));
    vitox_turn_release(this); // Vitox 0.3.3.30]=]
[=[    thread.host_waiting = true;]=]
[=[    thread.host_waiting = true;
    vitox_turn_release(&thread); // Vitox 0.3.3.30: a host wait hands the core turn on]=]
[=[        case GuestExit::Kind::stopped:
            after_kernel_call = false;
            break;]=]
[=[        case GuestExit::Kind::stopped:
            after_kernel_call = false;
            vitox_turn_release(this); // Vitox 0.3.3.30
            break;]=]
[=[        if (exit.kind == GuestExit::Kind::returned)
            return exit.value;]=]
[=[        if (exit.kind == GuestExit::Kind::returned) {
            vitox_turn_release(this); // Vitox 0.3.3.30
            return exit.value;
        }]=])
# 0.5.0.85 PERF: FAST IMPORTS. A system call left the CPU emulator, went through the thread's run loop (its lock twice, the
# core turn, the exclusive monitor) and entered the emulator again: 0.7 us on the Xbox One, and a game makes 350 000 calls a
# second. Calls that only touch their arguments (vitox_import_dispatch.cpp has the list) now run inside the SVC callback and
# the guest code just goes on; everything else takes the normal way.
vitox_substitute(vita3k/cpu/src/dynarmic_cpu.cpp vx_dynarmic_cpu.cpp
[=[class ArmDynarmicCallback : public Dynarmic::A32::UserCallbacks {]=]
[=[bool (*vitox_fast_import)(CPUState &cpu, uint32_t nid) = nullptr; // Vitox 0.5.0.85 (vitox_import_dispatch.cpp)

class ArmDynarmicCallback : public Dynarmic::A32::UserCallbacks {]=]
[=[    void CallSVC(uint32_t) override {
]=]
[=[    void CallSVC(uint32_t) override {
        // Vitox 0.5.0.85: the PC is the stub's return instruction, the NID is the word after it (as in run())
        if (vitox_fast_import && vitox_fast_import(cpu, *Ptr<uint32_t>(cpu.jit->Regs()[arm::REG_PC] + arm::ARM_INSTRUCTION_SIZE).get(cpu.mem)))
            return;
]=])
list(REMOVE_ITEM VITOX_CORE_VITA3K_SOURCES vita3k/kernel/src/load_self.cpp vita3k/kernel/src/thread.cpp vita3k/kernel/src/sync_primitives.cpp vita3k/cpu/src/dynarmic_cpu.cpp)
list(TRANSFORM VITOX_CORE_VITA3K_SOURCES PREPEND "${VITA3K}/" OUTPUT_VARIABLE _vitox_core_abs)
list(APPEND _vitox_core_abs "${CMAKE_BINARY_DIR}/vitox-patched/load_self.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/thread.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/sync_primitives.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_dynarmic_cpu.cpp")
list(APPEND VITOX_CORE_VITA3K_SOURCES "vita3k/cpu/src/dynarmic_cpu.cpp(shimmed:fast imports)" "vita3k/kernel/src/load_self.cpp(shimmed:dump->std::filesystem)" "vita3k/kernel/src/thread.cpp(shimmed:stack fill 0)")
string(REPLACE ";" " " _vitox_src_str "${VITOX_CORE_VITA3K_SOURCES}")
string(REPLACE ";" "; " _vitox_exc_str "${VITOX_CORE_EXCLUDED}")
file(WRITE "${CMAKE_BINARY_DIR}/vitox-core/vitox_core_sources.h.tmp"
    "// Generated by Vitox-M3 core-build. Do not edit.\n#pragma once\n"
    "#define VITOX_CORE_SOURCES \"${_vitox_src_str}\"\n#define VITOX_CORE_EXCLUDED \"${_vitox_exc_str}\"\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-core/vitox_core_sources.h.tmp" "${CMAKE_BINARY_DIR}/vitox-core/vitox_core_sources.h" ONLY_IF_DIFFERENT)

add_library(vitox_core STATIC
    ${_vitox_core_abs}
    "${VITOX_M3}/compat/vitox_compat.cpp"
    "${VITOX_M3}/sdl-shim/vitox_sdl_shim.cpp"
    "${VITOX_M3}/core-probe/vitox_core_probe.cpp")
# 0.0.10.0: core-probe/vitox_import_dispatch.cpp moved to vitox_hle (it now references SceLibKernel /
# SceIofilemgr exports); the app links both libraries.
set_target_properties(vitox_core PROPERTIES FOLDER vitox)
# SDL core shim FIRST and the real SDL include dir never added: any SDL header or symbol
# outside the shim is a compile error.
target_include_directories(vitox_core BEFORE PRIVATE "${VITOX_M3}/sdl-shim")
target_include_directories(vitox_core PRIVATE
    "${VITOX_M3}/compat" "${VITOX_M3}/core-probe" "${CMAKE_BINARY_DIR}/vitox-core"
    "${VITA3K}/vita3k/mem/include" "${VITA3K}/vita3k/cpu/include" "${VITA3K}/vita3k/kernel/include"
    "${VITA3K}/vita3k/util/include" "${VITA3K}/vita3k/rtc/include" "${VITA3K}/vita3k/nids/include"
    "${VITA3K}/vita3k/emuenv/include"
    "${VITA3K}/vita3k/module/include" "${VITA3K}/vita3k/config/include" "${VITA3K}/vita3k/input/include"
    "${VITA3K}/vita3k/modules/include" "${VITA3K}/vita3k/packages/include" "${VITA3K}/vita3k/io/include"
    "${VITA3K}/external/vita-toolchain/src")
target_compile_definitions(vitox_core PRIVATE VITOX_UWP)
target_compile_options(vitox_core PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/FI${VITOX_M3}/compat/vitox_compat.h>")
set_source_files_properties("${VITOX_M3}/compat/vitox_compat.cpp" PROPERTIES COMPILE_DEFINITIONS VITOX_COMPAT_IMPL)
# WindowsStore projects default to /sdl, which turns C4146 into an error. SceSysmemForDriver.cpp uses
# `size & -size` (lowest set bit of an unsigned SceSize: well-defined). Vita3K's desktop build has no
# /sdl, so this TU gets the same flags as upstream.
set_source_files_properties("${VITA3K}/vita3k/modules/SceSysmem/SceSysmemForDriver.cpp" PROPERTIES COMPILE_OPTIONS "/sdl-")
target_link_libraries(vitox_core PUBLIC dynarmic merry::mcl capstone fmt::fmt spdlog::spdlog vitox_boost_headers miniz)
message(STATUS "Vitox M3 core link: ${_vitox_src_str}")

# ---- M3.1 inventory (compile-only, never linked): emuenv / config / io / module dispatch / loader.
# Every Vita3K include root plus in-tree third-party headers; the SDL core shim is searched first and
# the REAL SDL headers after it, so a TU that needs more SDL than the shim hits SDL's UWP #error.
file(GLOB _vitox_v3k_inc LIST_DIRECTORIES true "${VITA3K}/vita3k/*/include")
add_library(vitox_inv_l2 STATIC EXCLUDE_FROM_ALL
    "${VITA3K}/vita3k/emuenv/src/emuenv.cpp"
    "${VITA3K}/vita3k/config/src/config.cpp"
    "${VITA3K}/vita3k/config/src/settings.cpp"
    "${VITA3K}/vita3k/io/src/device.cpp"
    "${VITA3K}/vita3k/io/src/filesystem.cpp"
    "${VITA3K}/vita3k/io/src/io.cpp"
    "${VITA3K}/vita3k/io/src/state_functions.cpp"
    "${VITA3K}/vita3k/modules/module_parent.cpp"
    "${VITA3K}/vita3k/modules/SceDriverUser/SceRtcUser.cpp"
    "${VITA3K}/vita3k/modules/SceRtc/SceRtc.cpp"
    "${VITA3K}/vita3k/kernel/src/load_self.cpp"
    "${VITA3K}/vita3k/kernel/src/relocation.cpp"
    "${VITA3K}/vita3k/nids/src/nids.cpp")
set_target_properties(vitox_inv_l2 PROPERTIES FOLDER vitox)
target_include_directories(vitox_inv_l2 BEFORE PRIVATE "${VITOX_M3}/sdl-shim")
target_include_directories(vitox_inv_l2 PRIVATE ${_vitox_v3k_inc} "${VITA3K}/vita3k" "${VITOX_M3}/compat"
    "${VITA3K}/external/sdl/include" "${VITA3K}/external/dirent/include" "${VITA3K}/external/yaml-cpp/include"
    "${VITA3K}/external/pugixml/src" "${VITA3K}/external/cli11" "${VITA3K}/external/miniz"
    "${VITA3K}/external/vita-toolchain/src" "${VITA3K}/external/xxHash" "${VITA3K}/external/stb"
    "${VITA3K}/external/VulkanMemoryAllocator-Hpp/Vulkan-Headers/include" "${VITA3K}/external/VulkanMemoryAllocator-Hpp/include"
    "${VITA3K}/external/VulkanMemoryAllocator-Hpp/VulkanMemoryAllocator/include")
target_compile_definitions(vitox_inv_l2 PRIVATE VITOX_UWP)
target_compile_options(vitox_inv_l2 PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
target_link_libraries(vitox_inv_l2 PRIVATE fmt::fmt spdlog::spdlog vitox_boost_headers capstone dynarmic merry::mcl)

# ---- M4 inventory: EmuEnvState construction closure (compile + LINK, never packaged) ----------
# One generated TU per EmuEnvState-owned member does exactly what EmuEnvState does with it
# (construct + destroy, or destroy an empty unique_ptr). Each is linked as its own WindowsStore DLL
# against vitox_core, so its unresolved externals are that member's construction closure.
# SDL: the Vitox type-only shim is the ONLY SDL include path (real SDL3 is never added).
file(GLOB _vitox_ext_inc LIST_DIRECTORIES true "${VITA3K}/external/*/include")
list(FILTER _vitox_ext_inc EXCLUDE REGEX "/sdl/")
set(VITOX_M4_INCLUDES ${_vitox_v3k_inc} "${VITA3K}/vita3k" ${_vitox_ext_inc}
    "${VITA3K}/external/cli11" "${VITA3K}/external/pugixml/src" "${VITA3K}/external/miniz" "${VITA3K}/external/stb"
    "${VITA3K}/external/xxHash" "${VITA3K}/external/vita-toolchain/src" "${VITA3K}/external/concurrentqueue"
    "${VITA3K}/external/ddspp" "${VITA3K}/external/printf" "${VITA3K}/external/LibAtrac9/C/src"
    "${VITA3K}/external/VulkanMemoryAllocator-Hpp/Vulkan-Headers/include"
    "${VITA3K}/external/VulkanMemoryAllocator-Hpp/VulkanMemoryAllocator/include")
set(VITOX_M4_MEMBERS
    "sfo|packages/sfo.h|make:sfo::SfoAppInfo"
    "config|config/state.h|make:Config"
    "mem|mem/state.h|make:MemState"
    "ctrl|ctrl/state.h|make:CtrlState"
    "touch|touch/state.h|make:TouchState"
    "kernel|kernel/state.h|make:KernelState"
    "app|app/state.h|make:AppState"
    "audio|audio/state.h|make:AudioState"
    "gxm|gxm/state.h|make:GxmState"
    "io|io/state.h|make:IOState"
    "motion|motion/state.h|make:MotionState"
    "net|net/state.h|make:NetState"
    "netctl|net/state.h|make:NetCtlState"
    "ngs|ngs/state.h|make:ngs::State"
    "np|np/state.h|make:NpState"
    "display|display/state.h|make:DisplayState"
    "dialog|dialog/state.h|make:DialogState"
    "ime|ime/state.h|make:Ime"
    "license|packages/license.h|make:License"
    "regmgr|regmgr/state.h|make:RegMgrState"
    "sfofile|packages/sfo.h|make:SfoFile"
    "gdb|gdbstub/state.h|make:GDBState"
    "http|http/state.h|make:HTTPState"
    "camera|camera/state.h|make:CameraState"
    "compat|compat/state.h|make:CompatState"
    "renderer|renderer/state.h|null:renderer::State"
    "vkinfo|renderer/functions.h|null:renderer::VulkanDeviceInfo"
    "overlay|overlay/display_manager.h|null:overlay::display_manager"
    # narrow variant: gdbstub/state.h includes desktop-only <winsock.h>; measure app-partition <winsock2.h>
    "gdb_ws2|gdbstub/state.h|make:GDBState|winsock2.h"
)
set(_m4_all "")
foreach (entry ${VITOX_M4_MEMBERS})
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 key)
    list(GET parts 1 header)
    list(GET parts 2 how)
    string(FIND "${how}" ":" _colon)
    string(SUBSTRING "${how}" 0 ${_colon} mode)
    math(EXPR _tstart "${_colon} + 1")
    string(SUBSTRING "${how}" ${_tstart} -1 type) # keeps namespace '::' intact
    set(pre "")
    list(LENGTH parts _np)
    if (_np GREATER 3)
        list(GET parts 3 _pre_h)
        set(pre "#include <${_pre_h}> // narrow variant\n")
    endif()
    # Construction and destruction live in separate exported functions so the optimizer cannot prove
    # the members null and drop destructor references (EmuEnvState's real dtor keeps them all).
    if (mode STREQUAL "make")
        set(body "extern \"C\" __declspec(dllexport) void *vitox_m4_new_${key}() { return new ${type}(); }\nextern \"C\" __declspec(dllexport) void vitox_m4_delete_${key}(void *p) { delete static_cast<${type} *>(p); }\n")
    else()
        set(body "// as EmuEnvState: owned through unique_ptr, empty by default, destroyed\nextern \"C\" __declspec(dllexport) void vitox_m4_delete_${key}(void *p) { std::unique_ptr<${type}> u(static_cast<${type} *>(p)); }\n")
    endif()
    set(tu "${CMAKE_BINARY_DIR}/vitox-m4/inv_${key}.cpp")
    file(WRITE "${tu}.tmp" "// Generated (Vitox M4 inventory): construct/destroy one EmuEnvState member.\n${pre}#include <emuenv/state.h> // emuenv.cpp includes this first\n#include <${header}>\n#include <memory>\n${body}")
    file(COPY_FILE "${tu}.tmp" "${tu}" ONLY_IF_DIFFERENT)
    add_library(vitox_m4_${key} SHARED EXCLUDE_FROM_ALL "${tu}")
    set_target_properties(vitox_m4_${key} PROPERTIES FOLDER vitox-m4)
    target_include_directories(vitox_m4_${key} BEFORE PRIVATE "${VITOX_M3}/sdl-shim")
    target_include_directories(vitox_m4_${key} PRIVATE ${VITOX_M4_INCLUDES})
    target_compile_definitions(vitox_m4_${key} PRIVATE VITOX_UWP)
    target_compile_options(vitox_m4_${key} PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
    target_link_libraries(vitox_m4_${key} PRIVATE vitox_core)
    list(APPEND _m4_all vitox_m4_${key})
endforeach()
set(VITOX_M4_TARGETS ${_m4_all} CACHE INTERNAL "")

# gdbstub/state.h includes desktop-only <winsock.h> (SOCKET/WSADATA undefined on WindowsStore).
# Guarded header substitution: same header with the app-partition <winsock2.h>, searched first.
vitox_substitute(vita3k/gdbstub/include/gdbstub/state.h include/gdbstub/state.h
[=[#include <winsock.h>]=]
[=[#include <winsock2.h> // Vitox shim: app-partition WinSock (was <winsock.h>, desktop-only)]=])

# EmuEnvState itself: real emuenv.cpp + a TU that constructs/destroys it in separate functions.
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m4/inv_emuenv.cpp.tmp"
"// Generated (Vitox M4 inventory): construct/destroy a real EmuEnvState.\n#include <emuenv/state.h>\n\
extern \"C\" __declspec(dllexport) void *vitox_m4_new_emuenv() { return new EmuEnvState(); }\n\
extern \"C\" __declspec(dllexport) void vitox_m4_delete_emuenv(void *p) { delete static_cast<EmuEnvState *>(p); }\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m4/inv_emuenv.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m4/inv_emuenv.cpp" ONLY_IF_DIFFERENT)
set(VITOX_M4_EMUENV_EXTRA "" CACHE STRING "Extra Vita3K sources (relative) linked into the emuenv probe")
set(_m4_extra "")
foreach (s ${VITOX_M4_EMUENV_EXTRA})
    list(APPEND _m4_extra "${VITA3K}/${s}")
endforeach()
add_library(vitox_m4_emuenv SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m4/inv_emuenv.cpp" "${VITA3K}/vita3k/emuenv/src/emuenv.cpp" ${_m4_extra})
set_target_properties(vitox_m4_emuenv PROPERTIES FOLDER vitox-m4)
target_include_directories(vitox_m4_emuenv BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
target_include_directories(vitox_m4_emuenv PRIVATE ${VITOX_M4_INCLUDES})
target_compile_definitions(vitox_m4_emuenv PRIVATE VITOX_UWP)
target_compile_options(vitox_m4_emuenv PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
target_link_libraries(vitox_m4_emuenv PRIVATE vitox_core)

# ---- 0.0.6.0: vitox_emuenv - a legitimately constructible EmuEnvState (M4 A-list) -------------
# Real emuenv.cpp + the light closure TUs + two approved inert items (camera, SDL_CloseSensor).
# Drift guard for the inert camera substitute: upstream camera.h / camera.cpp are pinned by hash.
set(_vitox_cam_pins
    "vita3k/camera/include/camera/camera.h|b875d86960a8d2557b3dcc5fcd1d1657f1334dfb88677e0b79352e90157f41e6"
    "vita3k/camera/src/camera.cpp|3dfd27e94b97915293d461b8102cf1683136b27e792570b86564596f7c8618b5")
foreach (pin ${_vitox_cam_pins})
    string(REPLACE "|" ";" pp "${pin}")
    list(GET pp 0 f)
    list(GET pp 1 want)
    file(SHA256 "${VITA3K}/${f}" got)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VITA3K}/${f}")
    if (NOT got STREQUAL want)
                vitox_guard_fail( "Vitox inert camera: upstream ${f} changed (sha256 ${got} != ${want}); re-check compat/vitox_camera_inert.cpp")
    endif()
endforeach()
add_library(vitox_emuenv STATIC
    "${VITA3K}/vita3k/emuenv/src/emuenv.cpp"
    "${VITA3K}/vita3k/motion/src/motion_input.cpp"
    "${VITA3K}/vita3k/overlay/src/display_manager.cpp"
    "${VITA3K}/vita3k/overlay/src/input.cpp"
    "${VITA3K}/vita3k/overlay/src/overlay.cpp"
    "${VITOX_M3}/compat/vitox_camera_inert.cpp"
    "${VITOX_M3}/sdl-shim/vitox_sdl_sensor.cpp")
set_target_properties(vitox_emuenv PROPERTIES FOLDER vitox)
target_include_directories(vitox_emuenv BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
target_include_directories(vitox_emuenv PRIVATE ${VITOX_M4_INCLUDES} "${VITOX_M3}/compat")
target_compile_definitions(vitox_emuenv PRIVATE VITOX_UWP)
target_compile_options(vitox_emuenv PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
target_link_libraries(vitox_emuenv PUBLIC vitox_core)
message(STATUS "Vitox emuenv: emuenv.cpp motion_input.cpp overlay/{display_manager,input,overlay}.cpp + inert camera + SDL_CloseSensor shim")

# ---- M4.1 inventory: IO init + programmatic Config (compile + LINK probes, never packaged) ------
# Boost.Filesystem compiled from the in-tree sources with the definitions of its own CMakeLists
# (Vita3K builds it with b2 inside external/boost, which would write into the read-only tree).
set(_bfs "${VITA3K}/external/boost/libs/filesystem")
set(_bfs_src codecvt_error_category exception operations directory path path_traits portability unique_path utf8_codecvt_facet windows_file_codecvt)
list(TRANSFORM _bfs_src PREPEND "${_bfs}/src/")
list(TRANSFORM _bfs_src APPEND ".cpp")
# 0.0.8.0: the substitutes are instrumented functions (compat/vitox_bfs_compat.cpp, in this library)
add_library(vitox_boost_filesystem STATIC ${_bfs_src} "${VITOX_M3}/compat/vitox_bfs_compat.cpp")
set_target_properties(vitox_boost_filesystem PROPERTIES FOLDER vitox-m41)
target_include_directories(vitox_boost_filesystem PRIVATE "${_bfs}/src")
target_compile_definitions(vitox_boost_filesystem
    PUBLIC BOOST_FILESYSTEM_NO_LIB BOOST_FILESYSTEM_STATIC_LINK=1
    PRIVATE BOOST_FILESYSTEM_SOURCE _SCL_SECURE_NO_WARNINGS _SCL_SECURE_NO_DEPRECATE BOOST_USE_WINDOWS_H _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN
        BOOST_FILESYSTEM_HAS_BCRYPT VITOX_UWP) # HAS_BCRYPT: what Boost's own CMake check sets when BCrypt is available
# App-partition substitutes for the four remaining desktop-only APIs (see the header).
target_compile_options(vitox_boost_filesystem PRIVATE "/FI${VITOX_M3}/compat/vitox_bfs_compat.h")
target_link_libraries(vitox_boost_filesystem PUBLIC vitox_boost_headers bcrypt)

# yaml-cpp / pugixml: in-tree, configured as in Vita3K's external/CMakeLists.txt
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${VITA3K}/external/yaml-cpp" ext/yaml-cpp EXCLUDE_FROM_ALL)
add_subdirectory("${VITA3K}/external/pugixml" ext/pugixml EXCLUDE_FROM_ALL)

# config.cpp without its CLI11 command line: CLI11's Windows path needs CommandLineToArgvW
# (shellapi.h, desktop partition). Guarded substitution: drop the CLI11 include, compile out
# init_config(), and expose the file-static parse() as config::vitox_parse_config().
vitox_substitute(vita3k/config/src/config.cpp config.cpp
[=[#include <CLI11.hpp>
]=]
[=[// Vitox shim: <CLI11.hpp> removed (CommandLineToArgvW is desktop-partition only)
]=]
[=[ExitCode init_config(Config &cfg, int argc, char **argv, const Root &root_paths, bool portable) {]=]
[=[#if 0 // Vitox shim: CLI11 command-line front end compiled out
ExitCode init_config(Config &cfg, int argc, char **argv, const Root &root_paths, bool portable) {]=]
[=[    return Success;
}

} // namespace config]=]
[=[    return Success;
}
#endif // Vitox shim

// Vitox shim: programmatic entry to the YAML load path init_config() used (no command line)
ExitCode vitox_parse_config(Config &cfg, const fs::path &load_path, const fs::path &root_vita_fs_path) {
    return parse(cfg, load_path, root_vita_fs_path);
}

} // namespace config]=])

# util/src/fs_utils.cpp: SDL is used only by read_data() (SDL_IOFromFile/GetIOSize/ReadIO/CloseIO,
# plain whole-file reads). Guarded substitution: same semantics with std::ifstream (empty file or
# short read -> false, data cleared), no SDL. Everything else in the TU is unchanged.
vitox_substitute(vita3k/util/src/fs_utils.cpp fs_utils.cpp
[=[#include <SDL3/SDL_iostream.h>]=]
[=[#include <fstream> // Vitox shim: was <SDL3/SDL_iostream.h>]=]
[=[    SDL_IOStream *file = SDL_IOFromFile(fs_utils::path_to_utf8(path).c_str(), "rb");
    if (!file) {
        return false;
    }

    // Get the size of the file
    const Sint64 size = SDL_GetIOSize(file);
    if (size <= 0) {
        SDL_CloseIO(file);
        return false;
    }

    // Resize the vector to fit the file content
    data.resize(size);

    // Read the content of the file
    if (SDL_ReadIO(file, data.data(), size) != size) {
        SDL_CloseIO(file);
        data.clear();
        return false;
    }

    SDL_CloseIO(file);
    return true;]=]
[=[    // Vitox shim: std::ifstream instead of SDL_IOStream (same results)
    std::ifstream file(path.native(), std::ios::binary | std::ios::ate);
    if (!file) {
        return false;
    }

    const std::streamoff size = file.tellg();
    if (size <= 0) {
        return false;
    }

    data.resize(static_cast<size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(data.data()), size)) {
        data.clear();
        return false;
    }
    return true;]=]
# 0.0.9.0 (M5A, U3): copy_directory_contents' fs::relative (canonicalises: ACCESS_DENIED on Xbox) ->
# containment-checked lexical relative path; any path not strictly inside src_path aborts the copy.
[=[#include <util/string_utils.h>]=]
[=[#include <util/string_utils.h>

#include <util/log.h>
#include <vitox_lexical_relative.h> // Vitox shim (U3)]=]
[=[            const auto relative_path = fs::relative(src.path(), src_path);]=]
[=[            // Vitox shim (U3): lexical, containment-checked; fs::relative canonicalises (fails on Xbox)
            fs::path relative_path;
            std::string vitox_why;
            if (!vitox::lexical_relative(src.path(), src_path, relative_path, &vitox_why)) {
                LOG_ERROR("copy_directory_contents: refusing {} (base {}): {}", fs_utils::path_to_utf8(src.path()), fs_utils::path_to_utf8(src_path), vitox_why);
                return false;
            }]=])

# packages/src/sce_utils.cpp (content install): the same U3 substitution, PREPARED only. The TU is
# not linked (package install is out of scope and it needs OpenSSL); target vitox_m5a_sce_utils
# compiles the patched copy to show where it stands.
vitox_substitute(vita3k/packages/src/sce_utils.cpp sce_utils.cpp
[=[#include <util/string_utils.h>]=]
[=[#include <util/string_utils.h>

#include <vitox_lexical_relative.h> // Vitox shim (U3)]=]
[=[            const auto output_file_path = output_path / fs::relative(entry.path(), input_path);]=]
[=[            // Vitox shim (U3): lexical, containment-checked; fs::relative canonicalises (fails on Xbox)
            fs::path vitox_rel;
            std::string vitox_why;
            if (!vitox::lexical_relative(entry.path(), input_path, vitox_rel, &vitox_why)) {
                LOG_ERROR("Refusing {} (base {}): {}", fs_utils::path_to_utf8(entry.path()), fs_utils::path_to_utf8(input_path), vitox_why);
                continue;
            }
            const auto output_file_path = output_path / vitox_rel;]=]
[=[            const auto out_rel = fs::relative(output_file_path, cache_path);]=]
[=[            // Vitox shim (U3): log-only path; fall back to the full path if it is not under cache_path
            fs::path out_rel;
            if (!vitox::lexical_relative(output_file_path, cache_path, out_rel))
                out_rel = output_file_path;]=])
add_library(vitox_m5a_sce_utils STATIC EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-patched/sce_utils.cpp")
set_target_properties(vitox_m5a_sce_utils PROPERTIES FOLDER vitox-m5a)
target_include_directories(vitox_m5a_sce_utils BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
target_include_directories(vitox_m5a_sce_utils PRIVATE ${VITOX_M4_INCLUDES} "${VITOX_M3}/compat" "${VITA3K}/vita3k/packages/src")
target_compile_definitions(vitox_m5a_sce_utils PRIVATE VITOX_UWP)
target_compile_options(vitox_m5a_sce_utils PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")

set(VITOX_M41_IO_SOURCES vita3k/io/src/device.cpp vita3k/io/src/filesystem.cpp vita3k/io/src/io.cpp vita3k/io/src/state_functions.cpp)
list(TRANSFORM VITOX_M41_IO_SOURCES PREPEND "${VITA3K}/" OUTPUT_VARIABLE _m41_io_abs)
# Each probe is linked twice: without and with Boost.Filesystem, so the closure is measured in layers.
foreach (variant nobfs bfs)
    add_library(vitox_m41_io_${variant} SHARED EXCLUDE_FROM_ALL "${VITOX_M3}/inv-io-config/inv_io.cpp" ${_m41_io_abs})
    add_library(vitox_m41_config_${variant} SHARED EXCLUDE_FROM_ALL "${VITOX_M3}/inv-io-config/inv_config.cpp"
        "${CMAKE_BINARY_DIR}/vitox-patched/config.cpp" "${VITA3K}/vita3k/config/src/settings.cpp")
    if (variant STREQUAL "bfs") # second layer: + fs_utils (shimmed) + input key names
        target_sources(vitox_m41_io_${variant} PRIVATE "${CMAKE_BINARY_DIR}/vitox-patched/fs_utils.cpp" "${VITOX_M3}/compat/vitox_lexical_relative.cpp")
        target_sources(vitox_m41_config_${variant} PRIVATE "${CMAKE_BINARY_DIR}/vitox-patched/fs_utils.cpp" "${VITOX_M3}/compat/vitox_lexical_relative.cpp"
            "${VITA3K}/vita3k/input/src/physical_key.cpp")
    endif()
    foreach (t vitox_m41_io_${variant} vitox_m41_config_${variant})
        set_target_properties(${t} PROPERTIES FOLDER vitox-m41)
        target_include_directories(${t} BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
        target_include_directories(${t} PRIVATE ${VITOX_M4_INCLUDES} "${VITA3K}/external/yaml-cpp/include" "${VITOX_M3}/compat")
        target_compile_definitions(${t} PRIVATE VITOX_UWP)
        target_compile_options(${t} PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
        target_link_libraries(${t} PRIVATE vitox_core)
        if (variant STREQUAL "bfs")
            target_link_libraries(${t} PRIVATE vitox_boost_filesystem)
        endif()
    endforeach()
    target_link_libraries(vitox_m41_config_${variant} PRIVATE yaml-cpp::yaml-cpp pugixml::pugixml)
endforeach()

# ---- 0.0.8.0 (M4.2): vitox_hostio - real IO + CLI-free config, linked into the app -------------
# The M4.1 inventory closure, now packaged: real io/*.cpp, settings.cpp, physical_key.cpp; guarded
# shims of config.cpp (CLI11 compiled out) and fs_utils.cpp (read_data without SDL); Boost.Filesystem
# built out-of-tree with the instrumented WindowsStore compat layer; yaml-cpp + pugixml.
# M8C.3 (approved): device.cpp construct_emulated_path gets a VITOX_UWP branch - only while a separate firmware root is
# set (compat/vitox_firmware_root.h; staged-firmware probes), os0/vs0/sa0/pd0 resolve under it. Unset = upstream.
vitox_substitute(vita3k/io/src/device.cpp m8c_device.cpp
[=[#include <io/device.h>
]=]
[=[#include <io/device.h>
#ifdef VITOX_UWP
#include <vitox_firmware_root.h> // Vitox M8C.3
#include <vitox_game_root.h> // Vitox 0.5.0.65
#endif
]=]
[=[    return fs_utils::construct_file_name(base_path, get_device_string(dev, false), path, ext);
}]=]
[=[#ifdef VITOX_UWP
    // Vitox M8C.3: firmware devices from the separate (staged) firmware root, only while one is set
    if (const std::filesystem::path *fw = vitox_firmware_root();
        fw && (dev == VitaIoDevice::os0 || dev == VitaIoDevice::vs0 || dev == VitaIoDevice::sa0 || dev == VitaIoDevice::pd0))
        return fs_utils::construct_file_name(fs::path(fw->native()), get_device_string(dev, false), path, ext);
    // Vitox 0.5.0.65: the running title's app and DLC folders on a USB drive, only while they are set
    if (std::filesystem::path host; dev == VitaIoDevice::ux0 && vitox_map_game_path(path.generic_string(), host))
        return fs_utils::construct_file_name(fs::path(host.native()), fs::path(), fs::path(), ext);
#endif
    return fs_utils::construct_file_name(base_path, get_device_string(dev, false), path, ext);
}]=])
# Vitox 0.2.0.29 (Killzone Mercenary corrupted streamed textures): upstream io has no locking and sceIoPread is
# tell + seek + read + seek back on the shared host FILE. Concurrent preads on one archive fd (the game's streaming
# threads) moved each other's position, so texture data was read from the wrong file offset. One recursive mutex now
# serializes the descriptor functions, and sceIoPread/sceIoPwrite hold it across the whole sequence.
vitox_substitute(vita3k/io/src/io.cpp vx_io.cpp
[=[#include <string>
]=]
[=[#include <string>
#include <mutex>
std::recursive_mutex vitox_io_mutex; // Vitox 0.2.0.29
]=]
[=[SceUID open_file(IOState &io, const char *path, const int flags, const fs::path &vita_fs_path, const char *export_name) {
]=]
[=[SceUID open_file(IOState &io, const char *path, const int flags, const fs::path &vita_fs_path, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=]
[=[int read_file(void *data, IOState &io, const SceUID fd, const SceSize size, const char *export_name) {
]=]
[=[int read_file(void *data, IOState &io, const SceUID fd, const SceSize size, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=]
[=[int write_file(SceUID fd, const void *data, const SceSize size, const IOState &io, const char *export_name) {
]=]
[=[int write_file(SceUID fd, const void *data, const SceSize size, const IOState &io, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=]
[=[SceOff seek_file(const SceUID fd, const SceOff offset, const SceIoSeekMode whence, IOState &io, const char *export_name) {
]=]
[=[SceOff seek_file(const SceUID fd, const SceOff offset, const SceIoSeekMode whence, IOState &io, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=]
[=[SceOff tell_file(IOState &io, const SceUID fd, const char *export_name) {
]=]
[=[SceOff tell_file(IOState &io, const SceUID fd, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=]
[=[int close_file(IOState &io, const SceUID fd, const char *export_name) {
]=]
[=[int close_file(IOState &io, const SceUID fd, const char *export_name) {
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex);
]=])
vitox_substitute(vita3k/modules/SceLibKernel/SceLibKernel.cpp vx_SceLibKernel.cpp
[=[#include "SceLibKernel.h"
#include <modules/module_parent.h>
#include <v3kprintf.h>

#include <../SceIofilemgr/SceIofilemgr.h>
#include <../SceKernelModulemgr/SceModulemgr.h>
#include <../SceKernelThreadMgr/SceThreadmgr.h>
]=]
[=[#include "@VITA3K@/vita3k/modules/SceLibKernel/SceLibKernel.h" // Vitox 0.2.0.29: the patched copy lives in vitox-patched
#include <modules/module_parent.h>
#include <v3kprintf.h>

#include "@VITA3K@/vita3k/modules/SceIofilemgr/SceIofilemgr.h"
#include "@VITA3K@/vita3k/modules/SceKernelModulemgr/SceModulemgr.h"
#include "@VITA3K@/vita3k/modules/SceKernelThreadMgr/SceThreadmgr.h"
]=]
[=[EXPORT(SceSSize, sceIoPread, SceUID fd, Ptr<void> buf, SceSize nbyte, SceOff offset) {
    TRACY_FUNC(sceIoPread, fd, buf, nbyte, offset);
]=]
[=[#include <mutex>
extern std::recursive_mutex vitox_io_mutex; // Vitox 0.2.0.29 (vx_io.cpp)
EXPORT(SceSSize, sceIoPread, SceUID fd, Ptr<void> buf, SceSize nbyte, SceOff offset) {
    TRACY_FUNC(sceIoPread, fd, buf, nbyte, offset);
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex); // atomic tell/seek/read/seek
]=]
[=[EXPORT(SceSSize, sceIoPwrite, SceUID fd, Ptr<const void> buf, SceSize nbyte, SceOff offset) {
    TRACY_FUNC(sceIoPwrite, fd, buf, nbyte, offset);
]=]
[=[EXPORT(SceSSize, sceIoPwrite, SceUID fd, Ptr<const void> buf, SceSize nbyte, SceOff offset) {
    TRACY_FUNC(sceIoPwrite, fd, buf, nbyte, offset);
    std::lock_guard<std::recursive_mutex> vitox_lock(vitox_io_mutex); // atomic tell/seek/write/seek
]=])
set(VITOX_HOSTIO_VITA3K_SOURCES
    vita3k/io/src/filesystem.cpp vita3k/io/src/state_functions.cpp
    vita3k/config/src/settings.cpp vita3k/input/src/physical_key.cpp
    vita3k/util/src/logging.cpp) # 0.0.9.0 (M5A): real logging::init
list(TRANSFORM VITOX_HOSTIO_VITA3K_SOURCES PREPEND "${VITA3K}/" OUTPUT_VARIABLE _hostio_abs)
add_library(vitox_hostio STATIC ${_hostio_abs}
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_io.cpp" # Vitox 0.2.0.29: io.cpp with the descriptor lock
    "${CMAKE_BINARY_DIR}/vitox-patched/m8c_device.cpp" "${VITOX_M3}/compat/vitox_firmware_root.cpp"
    "${VITOX_M3}/compat/vitox_game_root.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/config.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/fs_utils.cpp"
    "${VITOX_M3}/compat/vitox_lexical_relative.cpp"
    "${VITOX_M3}/core-probe/vitox_io_probe.cpp")
set_target_properties(vitox_hostio PROPERTIES FOLDER vitox)
# M3 B5 (approved): logging.cpp calls SetConsoleTitle("...") with a narrow literal; WindowsStore
# projects define UNICODE/_UNICODE, so this one TU is compiled without them, as on desktop.
set_source_files_properties("${VITA3K}/vita3k/util/src/logging.cpp" PROPERTIES COMPILE_OPTIONS "/UUNICODE;/U_UNICODE")
target_include_directories(vitox_hostio BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
target_include_directories(vitox_hostio PRIVATE ${VITOX_M4_INCLUDES} "${VITA3K}/external/yaml-cpp/include" "${VITOX_M3}/compat" "${VITOX_M3}/core-probe")
target_compile_definitions(vitox_hostio PRIVATE VITOX_UWP)
target_compile_options(vitox_hostio PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h")
target_link_libraries(vitox_hostio PUBLIC vitox_emuenv vitox_boost_filesystem yaml-cpp::yaml-cpp pugixml::pugixml)
message(STATUS "Vitox hostio: ${VITOX_HOSTIO_VITA3K_SOURCES} + shimmed config.cpp fs_utils.cpp + Boost.Filesystem(compat) + yaml-cpp + pugixml")

# ---- M5A inventory: init_libraries() / module_parent closure (compile + LINK probes, never packaged)
# Source list = Vita3K's own Windows SOURCE_LIST of vita3k/modules/CMakeLists.txt (215 TUs).
file(STRINGS "${VITOX_M3}/inv-modules/modules_win_sources.txt" _m5a_mod_rel)
list(TRANSFORM _m5a_mod_rel PREPEND "${VITA3K}/vita3k/modules/" OUTPUT_VARIABLE _m5a_mod_abs)
set(VITOX_M5A_MOD_INCLUDES ${VITOX_M4_INCLUDES} "${VITA3K}/vita3k/modules/taiHEN" "${VITA3K}/external/substitute"
    "${VITA3K}/external/dlmalloc" "${VITA3K}/external/xxHash" "${VITA3K}/external/LibAtrac9/C/src" "${VITA3K}/external/ffmpeg/include")
function(vitox_m5a_flags t)
    set_target_properties(${t} PROPERTIES FOLDER vitox-m5a)
    target_include_directories(${t} BEFORE PRIVATE "${VITOX_M3}/sdl-shim" "${CMAKE_BINARY_DIR}/vitox-patched/include")
    target_include_directories(${t} PRIVATE ${VITOX_M5A_MOD_INCLUDES})
    target_compile_definitions(${t} PRIVATE VITOX_UWP ONLY_MSPACES=1 USE_LOCK=0) # + dlmalloc's PUBLIC definitions (external/CMakeLists.txt)
    # /sdl- : Vita3K's desktop flags (WindowsStore defaults to /sdl, which turns C4146 & co. into errors)
    target_compile_options(${t} PRIVATE "/FI${VITOX_M3}/compat/vitox_compat.h" "/sdl-" "/bigobj")
    target_link_libraries(${t} PRIVATE vitox_hostio) # usage requirements: Boost headers, fmt (/utf-8), spdlog, ...
endfunction()
# 1) every module TU, compile-only: first WindowsStore blocker per TU (out\m5a\modules_compile.log)
add_library(vitox_m5a_modules_compile STATIC EXCLUDE_FROM_ALL ${_m5a_mod_abs})
vitox_m5a_flags(vitox_m5a_modules_compile)
# 2) stock-semantics init_libraries(): the same body as module_parent.cpp (LIBRARY() over
#    library_init_list.inc) + the TUs that define those LIBRARY_INITs. SceSysmem is in vitox_core.
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m5a/inv_init_libraries.cpp.tmp"
"// Generated (Vitox M5A inventory): Vita3K's init_libraries() body, outside module_parent.cpp.\n\
#include <emuenv/state.h>\n#include <module/bridge.h>\n\
#define LIBRARY(name) extern const LibraryInitFn import_library_init_##name;\n#include <modules/library_init_list.inc>\n#undef LIBRARY\n\
extern \"C\" __declspec(dllexport) void vitox_m5a_init_libraries(EmuEnvState &emuenv) {\n\
#define LIBRARY(name) import_library_init_##name(emuenv);\n#include <modules/library_init_list.inc>\n#undef LIBRARY\n}\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m5a/inv_init_libraries.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m5a/inv_init_libraries.cpp" ONLY_IF_DIFFERENT)
add_library(vitox_m5a_initlib SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m5a/inv_init_libraries.cpp"
    "${VITA3K}/vita3k/modules/SceAppMgr/SceSharedFb.cpp" "${VITA3K}/vita3k/modules/SceAudiodec/SceAudiodecUser.cpp"
    "${VITA3K}/vita3k/modules/SceFiber/SceFiber.cpp" "${VITA3K}/vita3k/modules/taiHEN/taiHEN.cpp")
vitox_m5a_flags(vitox_m5a_initlib)
target_link_libraries(vitox_m5a_initlib PRIVATE vitox_hostio)
# 3) module_parent.cpp itself (resolve_import / load_module / init_libraries) + every module TU,
#    minus those already in vitox_core. Set VITOX_M5A_PARENT_EXCLUDE to drop TUs that fail to compile.
set(VITOX_M5A_PARENT_EXCLUDE "" CACHE STRING "module TUs (relative to vita3k/modules) left out of the module_parent link probe")
set(_m5a_parent ${_m5a_mod_rel})
list(REMOVE_ITEM _m5a_parent SceDriverUser/SceRtcUser.cpp SceRtc/SceRtc.cpp SceSysmem/SceSysmem.cpp SceSysmem/SceSysmemForDriver.cpp ${VITOX_M5A_PARENT_EXCLUDE})
list(TRANSFORM _m5a_parent PREPEND "${VITA3K}/vita3k/modules/")
add_library(vitox_m5a_module_parent SHARED EXCLUDE_FROM_ALL ${_m5a_parent})
vitox_m5a_flags(vitox_m5a_module_parent)
target_link_libraries(vitox_m5a_module_parent PRIVATE vitox_hostio)

# ---- M5B inventory: closure of the homebrew's class-B import TUs (link probe, never packaged) ----
add_library(vitox_m5b_b_tus SHARED EXCLUDE_FROM_ALL
    "${VITA3K}/vita3k/modules/SceLibKernel/SceLibKernel.cpp" "${VITA3K}/vita3k/modules/SceIofilemgr/SceIofilemgr.cpp")
vitox_m5a_flags(vitox_m5b_b_tus)
# layer 2: + the CALL_EXPORT targets (SceThreadmgr, SceModulemgr) + dlmalloc (external, C)
add_library(vitox_dlmalloc STATIC EXCLUDE_FROM_ALL "${VITA3K}/external/dlmalloc/dlmalloc.cc")
target_include_directories(vitox_dlmalloc PUBLIC "${VITA3K}/external/dlmalloc")
target_compile_definitions(vitox_dlmalloc PUBLIC ONLY_MSPACES=1 USE_LOCK=0)
set_target_properties(vitox_dlmalloc PROPERTIES FOLDER vitox-m5b)
add_library(vitox_m5b_b_tus2 SHARED EXCLUDE_FROM_ALL
    "${VITA3K}/vita3k/modules/SceLibKernel/SceLibKernel.cpp" "${VITA3K}/vita3k/modules/SceIofilemgr/SceIofilemgr.cpp"
    "${VITA3K}/vita3k/modules/SceKernelThreadMgr/SceThreadmgr.cpp" "${VITA3K}/vita3k/modules/SceKernelModulemgr/SceModulemgr.cpp")
vitox_m5a_flags(vitox_m5b_b_tus2)
target_link_libraries(vitox_m5b_b_tus2 PRIVATE vitox_dlmalloc)

# ---- 0.0.10.0 (M5B): vitox_hle - REAL module_parent.cpp (load_module / call_import / start_module /
# unload_module / init_exported_vars) with ONLY its NID tables narrowed to the selected subset ----
# Guarded substitution, nothing else in the TU changes:
#   - resolve_import(): Vita3K's switch over all of nids.inc -> vitox_resolve_selected_import()
#     (every selected NID is the real ImportFn; unselected -> nullptr -> Vita3K's own unknown-NID path)
#   - the extern declarations of every import_* / import_library_init_* object are dropped
#   - init_exported_vars(): variable-export table -> empty (no variable exports selected)
#   - init_libraries(): -> vitox_init_selected_libraries() (the real LIBRARY_INITs needed)
#   - call_import(): + one observation call (vitox_note_import_call) before dispatch
#   - load_module(): decrypt_fself (sce_utils.cpp, OpenSSL) -> its unencrypted-only path (compat/vitox_fself)
vitox_substitute(vita3k/modules/module_parent.cpp module_parent.cpp
[=[#include <unordered_set>
]=]
[=[#include <unordered_set>

#include <vitox_fself.h>           // Vitox shim
#include <vitox_import_dispatch.h> // Vitox shim
]=]
[=[#define LIBRARY(name) extern const LibraryInitFn import_library_init_##name;
#include <modules/library_init_list.inc>
#undef LIBRARY

#define VAR_NID(name, nid) extern const ImportVarFactory import_##name;
#define NID(name, nid) extern const ImportFn import_##name;
#include <nids/nids.inc>
#undef NID
#undef VAR_NID
]=]
[=[// Vitox shim: no extern declarations of every module's import_* objects (selected subset only)
extern int vitox_texdiag_mode; // Vitox 0.5.0.80
]=]
[=[static const ImportFn *resolve_import(uint32_t nid) {
    switch (nid) {
#define VAR_NID(name, nid)
#define NID(name, nid) \
    case nid:          \
        return &import_##name;
#include <nids/nids.inc>
#undef NID
#undef VAR_NID
    default:
        return nullptr;
    }
}]=]
[=[static const ImportFn *resolve_import(uint32_t nid) {
    // Vitox shim: selected-subset dispatcher (core-probe/vitox_import_dispatch.cpp), real ImportFns
    const VitoxSelectedImport *selected = vitox_resolve_selected_import(nid);
    return selected ? selected->fn : nullptr;
}]=]
[=[    const auto var_exports = std::to_array<VarExport>({
#define NID(name, nid)
#define VAR_NID(name, nid) \
    {                      \
        nid,               \
        import_##name      \
    },
#include <nids/nids.inc>
#undef VAR_NID
#undef NID
    });]=]
[=[    // Vitox shim: the selected variable exports only. M8C.3 (approved): Vita3K's REAL VAR_EXPORT(__stack_chk_guard)
    // (modules/SceLibKernel/SceLibKernel.cpp: a guest-allocated word, value chosen by Vita3K), needed by firmware libpgf.
    extern const ImportVarFactory import___stack_chk_guard;
    const std::vector<VarExport> var_exports{ { 0x93B8AA67 /* VAR_NID(__stack_chk_guard) in nids.inc */, import___stack_chk_guard } };]=]
[=[    const ImportFn *fn = resolve_import(nid);
    if (fn)
        return (*fn)(emuenv, cpu, thread_id);
]=]
[=[    const ImportFn *fn = resolve_import(nid);
    vitox_note_import_call(nid, thread_id, fn != nullptr); // Vitox shim: observation only
    vitox_observe_import_args(emuenv, cpu, nid); // Vitox M7B.6: read-only argument logging (diagnostic)
    if (fn) {
        if (vitox_texdiag_mode != 25) // 0.5.0.80 PERF: the two clock reads only in the mode that uses them
            return (*fn)(emuenv, cpu, thread_id);
        // Vitox 0.2.0.37 PERF DIAGNOSTIC: wall time each HLE import keeps the calling guest thread (vitox_import_time)
        struct VitoxImportTimer {
            EmuEnvState &e;
            uint32_t n;
            SceUID t;
            std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
            ~VitoxImportTimer() { vitox_import_time(e, n, t, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); }
        } vitox_import_timer{ emuenv, nid, thread_id };
        return (*fn)(emuenv, cpu, thread_id);
    }
    // M8B.1 trap / offline answers (vitox_import_dispatch.cpp): when it handles the NID it wrote r0 itself (or stopped
    // every guest thread), so nothing more is written (upsync: call_import returns a CallResult since late 2026)
    if (vitox_import_trap(emuenv, cpu, nid, thread_id))
        return {};
]=]
[=[    module_buffer = decrypt_fself(module_buffer, emuenv.license.rif[emuenv.io.title_id].key);]=]
[=[    // Vitox shim: the unencrypted-only path by default (M5B); M8C.2 (staged LLE precheck only) switches to Vita3K's REAL
    // decrypt_fself (sce_utils.cpp over the VITOX_UWP BCrypt EVP shim, vitox_m8c_firmware) - no fallback when enabled
    module_buffer = vitox_fself_real_decrypt() ? decrypt_fself(module_buffer, emuenv.license.rif[emuenv.io.title_id].key)
                                               : vitox_decrypt_fself_unencrypted_only(module_buffer);]=]
[=[#define LIBRARY(name) import_library_init_##name(emuenv);
#include <modules/library_init_list.inc>
#undef LIBRARY]=]
[=[    vitox_init_selected_libraries(emuenv); // Vitox shim: the selected modules' real LIBRARY_INITs]=])
set_target_properties(vitox_dlmalloc PROPERTIES EXCLUDE_FROM_ALL OFF)
file(GLOB _vitox_libatrac9 "${VITA3K}/external/LibAtrac9/C/src/*.c") # M9A.6: ATRAC9 decoder (plain C)
# Vitox 0.2.0.39 PERF: sceKernelDelayThread through vitox_delay_thread_hook (delay histogram; texdiag 23 = high-resolution
# timer for delays under 4 ms - Killzone polls with short delays ~18x per frame and each overslept to ~1.5 ms)
vitox_substitute(vita3k/modules/SceKernelThreadMgr/SceThreadmgr.cpp vx_SceThreadmgr.cpp
[=[#include "SceThreadmgr.h"
]=]
[=[#include "@VITA3K@/vita3k/modules/SceKernelThreadMgr/SceThreadmgr.h" // Vitox: patched copy lives in vitox-patched
bool vitox_delay_thread_hook(uint32_t us); // Vitox 0.2.0.39 (vitox_import_dispatch.cpp)
]=]
[=[static int delay_thread(KernelState &kernel, SceUID thread_id, SceUInt delay_us) {
    if (delay_us == 0)
        return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
]=]
[=[static int delay_thread(KernelState &kernel, SceUID thread_id, SceUInt delay_us) {
    if (delay_us == 0)
        return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    if (vitox_delay_thread_hook(delay_us)) // Vitox 0.2.0.39
        return SCE_KERNEL_OK;
]=])
# Vitox 0.2.0.48: 60 FPS mode pad reads (see the pair below)
vitox_substitute(vita3k/ctrl/src/ctrl.cpp vx_ctrl.cpp
[=[#include <util/log.h>
]=]
[=[#include <util/log.h>

#include <chrono>
#include <thread>
]=])
# Vitox 0.3.3.2: Vita3K-Plus ports (nckstwrt/Vita3K-Plus) outside the shader translator
#  - 43bd62e0: H.264 frames smaller than the output buffer (Hatsune Miku 512x512 videos) are copied without reading past them
#  - d4bd20ff: ATRAC9 voices count generated samples per system channel, so mono streams keep time (MGS3 audio/subtitle sync)
vitox_substitute(vita3k/codec/src/h264.cpp vx_h264.cpp
[=[#include <cassert>
]=]
[=[#include <algorithm>
#include <cassert>
]=]
[=[void copy_yuv_data_from_frame(AVFrame *frame, uint8_t *dest, const uint32_t width, const uint32_t height, bool is_p3) {
    for (size_t i = 0; i < height; i++) {
        memcpy(dest, &frame->data[0][frame->linesize[0] * i], width);
        dest += width;
    }

    if (is_p3) {
        for (size_t i = 0; i < height / 2; i++) {
            memcpy(dest, &frame->data[1][frame->linesize[1] * i], width / 2);
            dest += width / 2;
        }
        for (size_t i = 0; i < height / 2; i++) {
            memcpy(dest, &frame->data[2][frame->linesize[2] * i], width / 2);
            dest += width / 2;
        }
    } else {
        // p2 format, U and V are interleaved
        for (size_t i = 0; i < height / 2; i++) {
            const uint8_t *src_u = &frame->data[1][frame->linesize[1] * i];
            const uint8_t *src_v = &frame->data[2][frame->linesize[2] * i];
            for (size_t j = 0; j < width / 2; j++) {
                dest[0] = src_u[j];
                dest[1] = src_v[j];
                dest += 2;
            }
        }
    }
}
]=]
[=[void copy_yuv_data_from_frame(AVFrame *frame, uint8_t *dest, const uint32_t width, const uint32_t height, bool is_p3) {
    // Vitox 0.3.3.2 (port of Vita3K+ 43bd62e0, nckstwrt): the buffer can be larger than the picture (titles pass their
    // maximum size until a picture reports its own, e.g. the 512x512 Hatsune Miku videos): never read past the frame
    const uint32_t cw = std::min(width, static_cast<uint32_t>(frame->width));
    const uint32_t ch = std::min(height, static_cast<uint32_t>(frame->height));
    for (size_t i = 0; i < ch; i++)
        memcpy(dest + i * width, &frame->data[0][frame->linesize[0] * i], cw);
    dest += static_cast<size_t>(width) * height;

    if (is_p3) {
        for (size_t i = 0; i < ch / 2; i++)
            memcpy(dest + i * (width / 2), &frame->data[1][frame->linesize[1] * i], cw / 2);
        dest += static_cast<size_t>(width / 2) * (height / 2);
        for (size_t i = 0; i < ch / 2; i++)
            memcpy(dest + i * (width / 2), &frame->data[2][frame->linesize[2] * i], cw / 2);
    } else {
        // p2 format, U and V are interleaved
        for (size_t i = 0; i < ch / 2; i++) {
            const uint8_t *src_u = &frame->data[1][frame->linesize[1] * i];
            const uint8_t *src_v = &frame->data[2][frame->linesize[2] * i];
            uint8_t *row = dest + i * (2 * (width / 2));
            for (size_t j = 0; j < cw / 2; j++) {
                row[0] = src_u[j];
                row[1] = src_v[j];
                row += 2;
            }
        }
    }
}
]=])
vitox_substitute(vita3k/ngs/src/modules/atrac9.cpp vx_ngs_atrac9.cpp
[=[    state->samples_generated_since_key_on += decoded_size * params->channels;
    state->samples_generated_total += decoded_size * params->channels;]=]
[=[    state->samples_generated_since_key_on += decoded_size * SCE_NGS_MAX_SYSTEM_CHANNELS; // Vitox 0.3.3.2 (Vita3K+ d4bd20ff)
    state->samples_generated_total += decoded_size * SCE_NGS_MAX_SYSTEM_CHANNELS;]=])
# upstream-sync: upstream's vblank-rate setting replaced the FPS hack; its pad read handles faster vblanks itself
add_library(vitox_hle STATIC
    "${CMAKE_BINARY_DIR}/vitox-patched/module_parent.cpp"
    # option 2 (late 2026): module TUs of every remaining upstream-implemented export (C:/Vitox/tools/hleall/gen.py)
    "${VITA3K}/vita3k/modules/SceAppMgr/SceSharedFb.cpp"
    "${VITA3K}/vita3k/regmgr/src/regmgr.cpp" # registry exports; with no registry loaded every read returns its default
    "${VITA3K}/vita3k/modules/SceAppUtil/SceAppUtilCache.cpp"
    "${VITA3K}/vita3k/modules/SceAtrac/SceAtrac.cpp"
    "${VITA3K}/vita3k/modules/SceDriverUser/SceErrorUser.cpp"
    "${VITA3K}/vita3k/modules/SceError/SceError.cpp"
    "${VITA3K}/vita3k/modules/SceFios2Kernel/SceFios2Kernel02.cpp"
    "${VITA3K}/vita3k/modules/SceGxm/SceGxmInternal.cpp"
    "${VITA3K}/vita3k/modules/SceGxm/SceGxmInternalForVsh.cpp"
    "${VITA3K}/vita3k/modules/SceIpmi/SceIpmi.cpp"
    "${VITA3K}/vita3k/modules/SceKernelDmacMgr/SceDmacmgr.cpp"
    "${VITA3K}/vita3k/modules/SceKernelModulemgr/SceModulemgrForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceLibKernel/SceKernelForMono.cpp"
    "${VITA3K}/vita3k/modules/SceLibKernel/SceKernelForVM.cpp"
    "${VITA3K}/vita3k/modules/SceLibKernel/SceLibRng.cpp"
    "${VITA3K}/vita3k/modules/SceLibKernel/SceRtabi.cpp"
    "${VITA3K}/vita3k/modules/SceLibc/SceLibc.cpp"
    "${VITA3K}/vita3k/modules/SceLibc/SceLibm.cpp"
    "${VITA3K}/vita3k/modules/SceLibc/SceLibstdcxx.cpp"
    "${VITA3K}/vita3k/modules/ScePaf/ScePafStdc.cpp"
    "${VITA3K}/vita3k/modules/ScePower/ScePowerForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceProcessmgr/SceProcessmgrForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceRegistryMgr/SceRegMgr.cpp"
    "${VITA3K}/vita3k/modules/SceRegistryMgr/SceRegMgrForGame.cpp"
    "${VITA3K}/vita3k/modules/SceRegistryMgr/SceRegMgrForSDK.cpp"
    "${VITA3K}/vita3k/modules/SceSblSsMgr/SceSblRng.cpp"
    "${VITA3K}/vita3k/modules/SceShellSvc/SceShellSvc.cpp"
    "${VITA3K}/vita3k/modules/SceSysmem/SceCpuForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceSysmem/SceDebugForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceSysmem/SceProcEventForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceSysmem/SceSysclibForDriver.cpp"
    "${VITA3K}/vita3k/modules/SceVshBridge/SceVshBridge.cpp"
    "${VITA3K}/vita3k/module/src/load_module.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_SceLibKernel.cpp" # Vitox 0.2.0.29: atomic sceIoPread/Pwrite
    "${VITA3K}/vita3k/modules/SceIofilemgr/SceIofilemgr.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_SceThreadmgr.cpp" # Vitox 0.2.0.39
    "${VITA3K}/vita3k/modules/SceKernelModulemgr/SceModulemgr.cpp"
    "${VITOX_M3}/compat/vitox_fself.cpp"
    "${VITOX_M3}/compat/vitox_sha256.cpp"
    "${VITOX_M3}/core-probe/vitox_import_dispatch.cpp"
    "${VITOX_M3}/core-probe/vitox_homebrew_probe.cpp"
    # M8B.2 (approved): REAL SceCtrl HLE + REAL vita3k/ctrl, fed by the WGI-backed 18-function SDL3 gamepad shim
    "${VITA3K}/vita3k/modules/SceCtrl/SceCtrl.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_ctrl.cpp" # Vitox 0.2.0.48
    "${VITOX_M3}/sdl-shim/vitox_sdl_gamepad.cpp"
    # M8B.1 (VitaGraphs runtime trap 8): REAL SceTouch HLE + REAL vita3k/touch (no host touch: peek returns no reports)
    "${VITA3K}/vita3k/modules/SceTouch/SceTouch.cpp"
    "${VITA3K}/vita3k/touch/src/touch.cpp"
    # M8B.1 (trap 10): REAL SceSysmodule (VitaGraphs loads SCE_SYSMODULE_NET = HLE path: marked loaded, no LLE/firmware)
    "${VITA3K}/vita3k/modules/SceSysmodule/SceSysmodule.cpp"
    # M8B.1 (trap 11): REAL SceAppUtil (sceAppUtilInit is an upstream UNIMPLEMENTED() export: logs once, returns 0)
    "${CMAKE_BINARY_DIR}/vitox-patched/m8b_SceAppUtil.cpp"
    # M8B.1 (trap 13): REAL SceCommonDialog (sceCommonDialogSetConfigParam is an upstream UNIMPLEMENTED() export)
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_SceCommonDialog.cpp" # 0.1.1.4: patched copy (msg dialog re-init after FINISHED), see vitox_substitute below
    # M8F.2A (approved): REAL frontend-neutral IME helpers (ime_commit_text, submit/dismiss_current_ime, finish/cancel)
    "${VITA3K}/vita3k/ime/src/ime.cpp"
    "${VITA3K}/vita3k/ime/src/active_ime.cpp"
    # M8B.1 (trap 14): REAL SceShellUtil (sceShellUtilInitEvents is an upstream UNIMPLEMENTED() export)
    "${VITA3K}/vita3k/modules/SceShellSvc/SceShellUtil.cpp"
    # M9A.4 (approved single-NID closure, app-staging trap 1 in SceLibc module_start): REAL SceProcessmgr
    # (sceKernelGetProcessParam returns the registered KernelState::process_param)
    "${VITA3K}/vita3k/modules/SceProcessmgr/SceProcessmgr.cpp"
    # M9A.4 (approved single-NID closure, app-staging trap 5 at the end of SceLibc module_start): REAL sceKernelExitThread
    # (upstream thread->exit(status); this TU defines only that export)
    "${VITA3K}/vita3k/modules/SceKernelThreadMgr/SceThreadmgrCoredumpTime.cpp"
    # 0.0.24.72 (M9A.6, Gravity Rush gameplay trap): REAL SceThreadmgrForDriver - the eboot imports NID 0x01414F0B from
    # SceThreadmgr, which upstream exports as ksceKernelGetThreadCurrentPriority (CALL_EXPORT to the selected user one)
    "${VITA3K}/vita3k/modules/SceKernelThreadMgr/SceThreadmgrForDriver.cpp"
    # M9A.4 (approved single-NID closure, app-staging trap 7 in SceLibFios2 module_start): REAL SceFios2User
    # (only sceFiosOverlayGetList02 is selected; the other overlay exports stay unselected)
    "${VITA3K}/vita3k/modules/SceDriverUser/SceFios2User.cpp"
    # M9A.4J (approved A2, app-staging trap 9 on the main thread): REAL SceNet - only sceNetInit is selected.
    # The TU's other exports reference the socket/epoll backends, linked here but never exposed to the guest
    # (unselected -> fail-closed). Address helpers: compat/vitox_net_addr.cpp (net_utils.cpp stays excluded: curl).
    # M9A.4K: SceNet.cpp is the shimmed copy below (sceNetGetMacAddress: GetAdaptersInfo -> GetAdaptersAddresses).
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_SceNet.cpp"
    "${VITA3K}/vita3k/net/src/net.cpp"
    "${VITA3K}/vita3k/net/src/epoll.cpp"
    "${VITA3K}/vita3k/net/src/posixsocket.cpp"
    "${VITA3K}/vita3k/net/src/p2psocket.cpp"
    # M9A.4M: upstream net_utils.cpp (patched copy below) replaces 0.0.24.14's compat/vitox_net_addr.cpp - SceHttp.cpp
    # needs its HTTP string helpers too; curl and GetAdaptersInfo are the only two substitutions.
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_net_utils.cpp"
    # M9A.4M (autonomous boot work, app-staging trap 12 on the main thread): REAL SceSsl + SceHttp + vita3k/http, built
    # against compat/openssl-offline (no TLS implementation: SSL_CTX_new/SSL_new/SSL_connect fail, see its ssl.h).
    "${VITA3K}/vita3k/modules/SceSsl/SceSsl.cpp"
    "${VITA3K}/vita3k/modules/SceHttp/SceHttp.cpp"
    "${VITA3K}/vita3k/http/src/http.cpp"
    "${VITOX_M3}/compat/vitox_ssl_offline.cpp"
    # M9A.4K (autonomous boot work, app-staging trap 10 on the main thread): REAL SceNetCtl (init/callbacks/term).
    # sceNetCtlInit starts upstream's adhoc host thread; it only leaves its wait when sceNetCheckDialogInit(ADHOC_CONN)
    # sets adhocCondVarReady - imported by this title but never selected (M9A.5 compile-time deny list in
    # vitox_import_dispatch.cpp) - and ~NetCtlState joins it at cleanup.
    # M9A.4N: patched copy - offline sceNetCtlInetGetState (see the vitox_substitute below)
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_SceNetCtl.cpp"
    # SceNetCtl's adhoc thread calls sceNpManagerGetNpId (CALL_EXPORT): REAL SceNpManager + np/src/init.cpp (NpState)
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_SceNpManager.cpp" # 0.2.0.1: patched copy (service state delivered on change only), see vitox_substitute below
    "${VITA3K}/vita3k/np/src/init.cpp"
    # M9A.4O (autonomous boot work, app-staging trap 14 from SceLibFios2 code on the main thread): REAL SceAppMgr +
    # SceAppMgrUser (sceAppMgrIsGameProgram returns 0; _sceAppMgrGetAppState -> __sceAppMgrGetAppState zeroes the state)
    "${VITA3K}/vita3k/modules/SceAppMgr/SceAppMgr.cpp"
    "${VITA3K}/vita3k/modules/SceDriverUser/SceAppMgrUser.cpp"
    # 0.0.29.3 (user-approved Uncharted bring-up, closure UGA-2): REAL SceJpegEncUser (codec), SceDbg (assertion
    # handler), SceNpCommon (NpAuth: UNIMPLEMENTED/STUBBED upstream, no network)
    "${VITA3K}/vita3k/modules/SceJpegEnc/SceJpegEncUser.cpp"
    "${VITA3K}/vita3k/modules/SceLibDbg/SceDbg.cpp"
    "${VITA3K}/vita3k/modules/SceNpCommon/SceNpCommon.cpp"
    # M9A.4R (autonomous boot work, app-staging trap 17 sceAudioOutOpenPort on the main thread): REAL SceAudio + REAL
    # vita3k/audio AudioState (patched copy below) over the Vitox XAudio2 adapter (compat/vitox_xaudio2_audio.cpp, UWP
    # platform port: upstream's SDL3 / cubeb backends are not part of this build). SceAudioIn is not linked.
    "${VITA3K}/vita3k/modules/SceAudio/SceAudio.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_audio.cpp"
    "${VITOX_M3}/compat/vitox_xaudio2_audio.cpp"
    # M9A.4T (autonomous boot work, app-staging trap 19 sceNpBasicInit): REAL upstream NP service TUs (stub-only files:
    # every export UNIMPLEMENTED). Only the library init/term exports are selected (offline: they initialise locally).
    "${VITA3K}/vita3k/modules/SceNpBasic/SceNpBasic.cpp"
    "${VITA3K}/vita3k/modules/SceNpScore/SceNpScore.cpp"
    "${VITA3K}/vita3k/modules/SceNpTus/SceNpTus.cpp"
    "${VITA3K}/vita3k/modules/SceNpMatching2/SceNpMatching2.cpp"
    "${VITA3K}/vita3k/modules/SceNpUtility/SceNpUtility.cpp"
    # M9A.4U (autonomous boot work, app-staging trap 20 sceMotionReset): REAL SceMotion + REAL vita3k/motion/motion.cpp;
    # host sensor enumeration = sdl-shim/vitox_sdl_sensor_enum.cpp (no built-in sensors on Xbox -> no device motion support)
    "${VITA3K}/vita3k/modules/SceDriverUser/SceMotion.cpp"
    "${VITA3K}/vita3k/motion/src/motion.cpp"
    "${VITOX_M3}/sdl-shim/vitox_sdl_sensor_enum.cpp"
    # M9A.4V (autonomous boot work, app-staging trap 21 sceNpTrophyInit): REAL SceNpTrophy + REAL np/src/trophy
    # (context/collection/TRP parser; no decryption: the TRP's files are copied as-is to ux0:user/00/trophy/conf, the
    # progress file lives in ux0:user/00/trophy/data - new files only, as on desktop Vita3K)
    "${VITA3K}/vita3k/modules/SceNpTrophy/SceNpTrophy.cpp"
    "${VITA3K}/vita3k/np/src/trophy/context.cpp"
    "${VITA3K}/vita3k/np/src/trophy/collection.cpp"
    "${VITA3K}/vita3k/np/src/trophy/trp_parser.cpp"
    # M9A.6 (Gravity Rush, app-staging trap 1 sceKernelSetGPO): REAL upstream SceDebugLed (debug LED: UNIMPLEMENTED, returns 0)
    # and ScePower (power configuration / battery queries; host battery = sdl-shim/vitox_sdl_power.cpp, "no battery")
    "${VITA3K}/vita3k/modules/SceSysmem/SceDebugLed.cpp"
    "${VITA3K}/vita3k/modules/ScePower/ScePower.cpp"
    "${VITOX_M3}/sdl-shim/vitox_sdl_power.cpp"
    # M9A.6 (GR trap 2 sceScreenShotEnable): REAL upstream SceScreenShot (UNIMPLEMENTED exports), SceFiber, SceNpActivity
    "${VITA3K}/vita3k/modules/SceScreenShot/SceScreenShot.cpp"
    "${VITA3K}/vita3k/modules/SceFiber/SceFiber.cpp"
    "${VITA3K}/vita3k/modules/SceNpActivity/SceNpActivity.cpp"
    # M9A.6 (GR trap 3, libfios2 'SceFiosCallback' thread): REAL upstream SceFios2Kernel (overlay kernel API: UNIMPLEMENTED,
    # ResolveWithRangeSync = identity path copy - no overlays)
    "${VITA3K}/vita3k/modules/SceFios2Kernel/SceFios2Kernel.cpp"
    # M9A.6 (GR trap 5 sceAudiodecInitLibrary / trap 7 sceJpegInitMJpeg): REAL SceAudiodec, SceJpeg, SceVideodec and the REAL
    # vita3k/codec decoders (ATRAC9 over external/LibAtrac9; AAC, MP3, MJPEG, H264 over FFmpeg n7.1.1 built for WindowsStore:
    # toolchain/ffmpeg-n7.1.1-uwp, decoders-only, same versions as Vita3K's external/ffmpeg headers; see the app link list)
    "${VITA3K}/vita3k/modules/SceAudiodec/SceAudiodecUser.cpp"
    "${VITA3K}/vita3k/modules/SceJpeg/SceJpegUser.cpp"
    "${VITA3K}/vita3k/modules/SceVideodec/SceVideodecUser.cpp"
    "${VITA3K}/vita3k/modules/SceCodecEngine/SceCodecEngineUser.cpp"
    # M9A.6 (GR trap 9 sceMp4OpenFile, 'BackgroundFiber::Precedence'): REAL upstream SceMp4 - all 14 exports UNIMPLEMENTED (return 0)
    "${VITA3K}/vita3k/modules/SceMp4/SceMp4.cpp"
    "${VITA3K}/vita3k/codec/src/decoder.cpp"
    "${VITA3K}/vita3k/codec/src/atrac9.cpp"
    "${VITA3K}/vita3k/codec/src/aac.cpp"
    "${VITA3K}/vita3k/codec/src/mp3.cpp"
    "${VITA3K}/vita3k/codec/src/mjpeg.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_h264.cpp" # 0.3.3.2: patched copy (Vita3K+ 43bd62e0)
    # M9A.7 (Danganronpa, first trap + import batch): REAL upstream SceNgs (with the vita3k/ngs engine, which
    # upstream app_init starts with ngs::init), SceAvPlayer (over codec/player.cpp + FFmpeg), SceIme and SceLiveAreaUtil
    "${VITA3K}/vita3k/modules/SceNgsUser/SceNgs.cpp"
    "${VITA3K}/vita3k/modules/SceAvPlayer/SceAvPlayer.cpp"
    "${VITA3K}/vita3k/modules/SceIme/SceIme.cpp"
    "${VITA3K}/vita3k/modules/SceLiveArea/SceLiveAreaUtil.cpp"
    # M9A.9 (Catherine Full Body, pre-run import batch CFB-1): upstream stub TUs (UNIMPLEMENTED / STUBBED only, no host
    # sockets): online play (RUDP, adhoc matching, voice QoS, NP WebApi + invitation dialog), game update, libJson
    "${VITA3K}/vita3k/modules/SceRudp/SceLibRudp.cpp"
    # 0.2.0.71 (Run Sackboy! Run! / Ridge Racer pre-run import closure): upstream stub TUs (every export UNIMPLEMENTED
    # upstream: no host access, no network) - location, near, PS Store commerce, NP messages, Facebook
    "${VITA3K}/vita3k/modules/SceLocation/SceLibLocation.cpp"
    "${VITA3K}/vita3k/modules/SceNearUtil/SceNearUtil.cpp"
    "${VITA3K}/vita3k/modules/SceNpCommerce2/SceNpCommerce2.cpp"
    "${VITA3K}/vita3k/modules/SceNpMessage/SceNpMessage.cpp"
    "${VITA3K}/vita3k/modules/SceNpSnsFacebook/SceNpSnsFacebook.cpp"
    # 0.1.1.0 (BOOT-4: Killzone Mercenary / WipEout 2048 / Sly Cooper / Project DIVA X pre-run import closure): upstream
    # stub TUs (every export UNIMPLEMENTED upstream: no host access) - coredump handlers, NP party, photo export, shutter
    # sound, system gesture recognizers, and the libult debug/perf hooks (SceUlobjMgr / SceUlobjDbg / ScePerf)
    "${VITA3K}/vita3k/modules/SceCoredump/SceCoredump.cpp"
    "${VITA3K}/vita3k/modules/SceCoredump/SceCoredumpNounlink.cpp"
    "${VITA3K}/vita3k/modules/SceNpParty/SceNpPartyGameUtil.cpp"
    "${VITA3K}/vita3k/modules/ScePhotoExport/ScePhotoExport.cpp"
    "${VITA3K}/vita3k/modules/SceShutterSound/SceShutterSound.cpp"
    "${VITA3K}/vita3k/modules/SceSystemGesture/SceSystemGesture.cpp"
    "${VITA3K}/vita3k/modules/SceUlobjMgr/SceUlobjMgr.cpp"
    "${VITA3K}/vita3k/modules/SceUlobjDbg/SceUlobjDbg.cpp"
    "${VITA3K}/vita3k/modules/ScePerf/ScePerf.cpp"
    # 0.1.1.1 (BOOT-4, Project DIVA X): upstream SceCamera module over the inert camera backend (compat/vitox_camera_inert.cpp,
    # hash-pinned above): every camera open fails NOT_OPEN, no SDL camera, no host device
    "${VITA3K}/vita3k/modules/SceCamera/SceCamera.cpp"
    "${VITA3K}/vita3k/modules/SceNetAdhocMatching/SceNetAdhocMatching.cpp"
    "${VITA3K}/vita3k/modules/SceVoiceQoS/SceVoiceQoS.cpp"
    "${VITA3K}/vita3k/modules/SceNpWebApi/SceNpWebApi.cpp"
    "${VITA3K}/vita3k/modules/SceCommonDialog/SceNpWebApiCommonDialog.cpp"
    "${VITA3K}/vita3k/modules/SceGameUpdate/SceGameUpdate.cpp"
    "${VITA3K}/vita3k/modules/SceLibJson/SceLibJson.cpp"
    "${VITA3K}/vita3k/codec/src/player.cpp"
    "${VITA3K}/vita3k/codec/src/pcm.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_ngs_atrac9.cpp" "${VITA3K}/vita3k/ngs/src/modules/compressor.cpp" "${VITA3K}/vita3k/ngs/src/modules/delay.cpp"
    "${VITA3K}/vita3k/ngs/src/modules/distortion.cpp" "${VITA3K}/vita3k/ngs/src/modules/envelope.cpp" "${VITA3K}/vita3k/ngs/src/modules/equalizer.cpp"
    "${VITA3K}/vita3k/ngs/src/modules/filter.cpp" "${VITA3K}/vita3k/ngs/src/modules/generator.cpp" "${VITA3K}/vita3k/ngs/src/modules/mixer.cpp"
    "${VITA3K}/vita3k/ngs/src/modules/output.cpp" "${VITA3K}/vita3k/ngs/src/modules/pauser.cpp" "${VITA3K}/vita3k/ngs/src/modules/pitchshift.cpp"
    "${VITA3K}/vita3k/ngs/src/modules/player.cpp" "${VITA3K}/vita3k/ngs/src/modules/reverb.cpp" "${VITA3K}/vita3k/ngs/src/definitions.cpp"
    "${VITA3K}/vita3k/ngs/src/ngs.cpp" "${VITA3K}/vita3k/ngs/src/rate_resampler.cpp" "${VITA3K}/vita3k/ngs/src/route.cpp"
    "${VITA3K}/vita3k/ngs/src/scheduler.cpp"
    ${_vitox_libatrac9})
# M9A.5 audio.cpp: open_port returns nullptr without a backend / on a failed host stream (no null dereference).
# M9A.4R audio.cpp: the backend switch gains "XAudio2" (the only backend here; SDL/Cubeb names log an error as an
# unknown adapter does upstream), and deinit's SDL audio-in stream release is compiled out (SceAudioIn is not linked,
# so in_port is never running).
vitox_substitute(vita3k/audio/src/audio.cpp m9a4_audio.cpp
[=[#include <audio/impl/cubeb_audio.h>
#include <audio/impl/sdl_audio.h>
]=]
[=[#include <vitox_xaudio2_audio.h> // Vitox shim (M9A.4R): was cubeb_audio.h / sdl_audio.h
]=]
[=[        SDL_DestroyAudioStream(static_cast<SDL_AudioStream *>(in_port.id));
]=]
[=[        // Vitox shim (M9A.4R): no SDL audio-in stream in this build (SceAudioIn not linked; never running)
]=]
[=[    if (adapter_name == "SDL") {
        adapter = std::make_unique<SDLAudioAdapter>(*this);
    } else if (adapter_name == "Cubeb") {
        adapter = std::make_unique<CubebAudioAdapter>(*this);
    } else {]=]
[=[    if (adapter_name == "XAudio2") { // Vitox shim (M9A.4R): the UWP backend (SDL / Cubeb are not built)
        adapter = std::make_unique<VitoxXAudio2Adapter>(*this);
    } else {]=]
[=[    AudioOutPortPtr port = adapter->open_port(nb_channels, freq, nb_sample);
    set_volume(*port, port->volume);
    return port;]=]
[=[    // Vitox shim (M9A.5): no backend (init failed) or a failed host stream -> nullptr; sceAudioOutOpenPort / SetConfig
    // already turn that into SCE_AUDIO_OUT_ERROR_NOT_OPENED (upstream dereferenced both)
    if (!adapter)
        return nullptr;
    AudioOutPortPtr port = adapter->open_port(nb_channels, freq, nb_sample);
    if (port)
        set_volume(*port, port->volume);
    return port;]=])
# M9A.4N explicit OFFLINE adaptation (documented semantic change): upstream sceNetCtlInetGetState unconditionally reports
# SCE_NET_CTL_STATE_IPOBTAINED (connected). This build has no network capability and no TLS, so the honest state is
# DISCONNECTED - the same state sceNetCtlCheckCallback already delivers to registered callbacks (DISCONNECTED event).
vitox_substitute(vita3k/modules/SceNetCtl/SceNetCtl.cpp m9a4_SceNetCtl.cpp
[=[    *state = SCE_NET_CTL_STATE_IPOBTAINED;
    return STUBBED("state = SCE_NETCTL_STATE_CONNECTED");]=]
[=[    // Vitox shim (M9A.4N): offline build - report DISCONNECTED instead of upstream's unconditional IPOBTAINED
    *state = SCE_NET_CTL_STATE_DISCONNECTED;
    LOG_INFO_ONCE("Vitox offline: sceNetCtlInetGetState -> SCE_NET_CTL_STATE_DISCONNECTED");
    return 0;]=])
set_property(SOURCE "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_SceNetCtl.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${VITA3K}/vita3k/modules/SceNetCtl")
# M9A.6: FFmpeg n7.1.1 WindowsStore build (C:/Vitox/toolchain/ffmpeg-n7.1.1-uwp; build script toolchain/src/build-ffmpeg-uwp.sh)
set(VITOX_FFMPEG_UWP "C:/Vitox/toolchain/ffmpeg-n7.1.1-uwp" CACHE PATH "FFmpeg n7.1.1 static, WindowsStore x64, decoders only")
target_include_directories(vitox_hle PRIVATE "${VITA3K}/vita3k/codec/include" "${VITA3K}/external/LibAtrac9/C/src" "${VITOX_FFMPEG_UWP}/include"
    "${VITA3K}/vita3k/ngs/include") # M9A.7: ngs engine
# SceNet.cpp (patched copy) is built without UNICODE/_UNICODE as on desktop: its InetNtop/InetPton calls are the char
# forms (same treatment as logging.cpp). No behaviour change.
set_source_files_properties("${CMAKE_BINARY_DIR}/vitox-patched/m9a4_SceNet.cpp"
    PROPERTIES COMPILE_OPTIONS "/UUNICODE;/U_UNICODE")
set_property(SOURCE "${CMAKE_BINARY_DIR}/vitox-patched/m9a4_SceNet.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${VITA3K}/vita3k/modules/SceNet")
# M9A.4K UWP port (replaces the 0.0.24.14 declaration-only GetAdaptersInfo shim): GetAdaptersInfo is desktop-partition
# only on WindowsStore. Same semantics: find the adapter owning the selected IPv4 address, copy its 6-byte MAC, else EINVAL.
# (Upstream's fixed 16-entry IP_ADAPTER_INFO array fails with EINVAL when the buffer is too small; the port retries.)
vitox_substitute(vita3k/modules/SceNet/SceNet.cpp m9a4_SceNet.cpp
[=[    IP_ADAPTER_INFO AdapterInfo[16];
    DWORD dwBufLen = sizeof(AdapterInfo);
    if (GetAdaptersInfo(AdapterInfo, &dwBufLen) != ERROR_SUCCESS)
        RET_NET_ERRNO(SCE_NET_ERROR_EINVAL);
    for (auto adapter = AdapterInfo; adapter != nullptr; adapter = adapter->Next) {
        for (auto ip = &adapter->IpAddressList; ip != nullptr; ip = ip->Next) {
            if ((selected_addr.addr == ip->IpAddress.String) && (adapter->AddressLength == sizeof(addr->data))) {
                memcpy(addr->data, adapter->Address, sizeof(addr->data));
                return 0;
            }
        }
    }]=]
[=[    // Vitox shim (M9A.4K): was GetAdaptersInfo (desktop partition only on WindowsStore)
    ULONG dwBufLen = 15 * 1024;
    std::vector<uint8_t> vitox_buf;
    ULONG vitox_ret = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && vitox_ret == ERROR_BUFFER_OVERFLOW; ++attempt) {
        vitox_buf.resize(dwBufLen);
        vitox_ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(vitox_buf.data()), &dwBufLen);
    }
    if (vitox_ret != ERROR_SUCCESS)
        RET_NET_ERRNO(SCE_NET_ERROR_EINVAL);
    for (auto adapter = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(vitox_buf.data()); adapter != nullptr; adapter = adapter->Next) {
        for (auto ip = adapter->FirstUnicastAddress; ip != nullptr; ip = ip->Next) {
            if (!ip->Address.lpSockaddr || ip->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            char ip_str[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in *>(ip->Address.lpSockaddr)->sin_addr, ip_str, sizeof(ip_str));
            if ((selected_addr.addr == ip_str) && (adapter->PhysicalAddressLength == sizeof(addr->data))) {
                memcpy(addr->data, adapter->PhysicalAddress, sizeof(addr->data));
                return 0;
            }
        }
    }]=])
# M9A.4M: upstream net_utils.cpp with two substitutions (configure fails if the upstream text drifts):
#  1. curl is not part of this build: get_web_response returns {} - upstream's own result when curl_easy_init fails.
#     Its only caller is the desktop Qt updater (gui-qt/src/update_manager.cpp), which is not built.
#  2. get_all_assigned_addrs' _WIN32 branch: GetAdaptersInfo (desktop partition only on WindowsStore) -> GetAdaptersAddresses,
#     same output - one entry per IPv4 unicast address in adapter order, "0.0.0.0" and the loopback pseudo-interface skipped
#     (GetAdaptersInfo never lists it), dotted mask from the on-link prefix length, same LOG_CRITICAL + localhost fallback.
vitox_substitute(vita3k/util/src/net_utils.cpp m9a4_net_utils.cpp
[=[#include <curl/curl.h>
]=]
[=[// Vitox shim (M9A.4M): no curl in this build (see get_web_response)
#include <ws2tcpip.h>
]=]
[=[std::string get_web_response(const std::string &url) {
    auto curl = curl_easy_init();
    if (!curl)
        return {};
]=]
[=[std::string get_web_response(const std::string &url) {
    // Vitox shim (M9A.4M): no HTTP client in this build - upstream's result when curl_easy_init fails
    LOG_ERROR("Vitox: get_web_response({}) unavailable (no curl in this build)", url);
    return {};
#if 0 // upstream curl body
    auto curl = curl_easy_init();
    if (!curl)
        return {};
]=]
[=[    if (response_code / 100 == 2)
        return response_string;

    return {};
}]=]
[=[    if (response_code / 100 == 2)
        return response_string;

    return {};
#endif
}]=]
[=[    PIP_ADAPTER_INFO pAdapterInfo;
    DWORD dwRetVal = 0;
    UINT i;
    ULONG ulOutBufLen = sizeof(IP_ADAPTER_INFO);
    pAdapterInfo = (IP_ADAPTER_INFO *)malloc(sizeof(IP_ADAPTER_INFO));
    if (pAdapterInfo == nullptr) {
        LOG_CRITICAL("Error allocating memory needed to call GetAdaptersinfo");
        return ret_addrs();
    }
    // Make an initial call to GetAdaptersInfo to get the necessary size into the ulOutBufLen variable
    if (GetAdaptersInfo(pAdapterInfo, &ulOutBufLen) == ERROR_BUFFER_OVERFLOW) {
        free(pAdapterInfo);
        pAdapterInfo = (IP_ADAPTER_INFO *)malloc(ulOutBufLen);
        if (pAdapterInfo == nullptr) {
            LOG_CRITICAL("Error allocating memory needed to call GetAdaptersinfo");
            return ret_addrs();
        }
    }
    if ((dwRetVal = GetAdaptersInfo(pAdapterInfo, &ulOutBufLen)) == NO_ERROR) {
        PIP_ADAPTER_INFO pAdapter = pAdapterInfo;
        const std::string noAddress = "0.0.0.0";
        while (pAdapter) {
            IP_ADDR_STRING *pIPAddr = &pAdapter->IpAddressList;
            while (pIPAddr) {
                if (noAddress.compare(pIPAddr->IpAddress.String) != 0)
                    out_addrs.push_back({ pAdapter->Description, pIPAddr->IpAddress.String, pIPAddr->IpMask.String });
                pIPAddr = pIPAddr->Next;
            }
            pAdapter = pAdapter->Next;
        }
    } else {
        LOG_CRITICAL("GetAdaptersInfo failed with error: {}", dwRetVal);
    }]=]
[=[    // Vitox shim (M9A.4M): was GetAdaptersInfo (desktop partition only on WindowsStore)
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG ulOutBufLen = 15 * 1024; // Microsoft's recommended starting size
    PIP_ADAPTER_ADDRESSES pAddresses = nullptr;
    ULONG dwRetVal = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && dwRetVal == ERROR_BUFFER_OVERFLOW; ++attempt) {
        free(pAddresses);
        pAddresses = (IP_ADAPTER_ADDRESSES *)malloc(ulOutBufLen);
        if (pAddresses == NULL) {
            LOG_CRITICAL("Error allocating memory needed to call GetAdaptersAddresses");
            return ret_addrs();
        }
        dwRetVal = GetAdaptersAddresses(AF_INET, flags, nullptr, pAddresses, &ulOutBufLen);
    }
    if (dwRetVal == NO_ERROR) {
        const std::string noAddress = "0.0.0.0";
        for (PIP_ADAPTER_ADDRESSES pAdapter = pAddresses; pAdapter; pAdapter = pAdapter->Next) {
            if (pAdapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
                continue;
            for (PIP_ADAPTER_UNICAST_ADDRESS pUni = pAdapter->FirstUnicastAddress; pUni; pUni = pUni->Next) {
                const SOCKADDR *sa = pUni->Address.lpSockaddr;
                if (!sa || sa->sa_family != AF_INET)
                    continue;
                char addressBuffer[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in *>(sa)->sin_addr, addressBuffer, sizeof(addressBuffer));
                if (noAddress.compare(addressBuffer) == 0)
                    continue;
                const ULONG prefix = pUni->OnLinkPrefixLength;
                in_addr mask{};
                mask.s_addr = htonl(prefix == 0 ? 0u : (prefix >= 32 ? 0xFFFFFFFFu : 0xFFFFFFFFu << (32 - prefix)));
                char maskBuffer[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &mask, maskBuffer, sizeof(maskBuffer));
                std::string name;
                if (pAdapter->Description) {
                    const int n = WideCharToMultiByte(CP_UTF8, 0, pAdapter->Description, -1, nullptr, 0, nullptr, nullptr);
                    if (n > 1) {
                        name.resize(n - 1);
                        WideCharToMultiByte(CP_UTF8, 0, pAdapter->Description, -1, name.data(), n, nullptr, nullptr);
                    }
                }
                out_addrs.push_back({ name, addressBuffer, maskBuffer });
            }
        }
    } else {
        LOG_CRITICAL("GetAdaptersAddresses failed with error: {}", dwRetVal);
    }
    free(pAddresses);]=]
# upstream-sync: upstream now frees its GetAdaptersInfo buffer after the block Vitox replaced
[=[    free(pAddresses);
    free(pAdapterInfo);
]=]
[=[    free(pAddresses);
]=])
# SceSsl / SceHttp / http.cpp: <openssl/ssl.h> + <openssl/err.h> resolve to the offline stand-in (compat/openssl-offline)
set_property(SOURCE "${VITA3K}/vita3k/modules/SceSsl/SceSsl.cpp" "${VITA3K}/vita3k/modules/SceHttp/SceHttp.cpp"
    "${VITA3K}/vita3k/http/src/http.cpp" "${VITOX_M3}/compat/vitox_ssl_offline.cpp"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${VITOX_M3}/compat/openssl-offline")
set_source_files_properties("${CMAKE_BINARY_DIR}/vitox-patched/m9a4_net_utils.cpp" "${VITA3K}/vita3k/modules/SceHttp/SceHttp.cpp"
    PROPERTIES COMPILE_OPTIONS "/UUNICODE;/U_UNICODE")
# SceAppUtil.cpp: <winsock.h> is desktop-partition only on WindowsStore; <winsock2.h> declares the same gethostname
# (ws2_32) in the app partition. Include swap only - the user-name -> hostname -> "Vita3K" fallback is unchanged.
vitox_substitute(vita3k/modules/SceAppUtil/SceAppUtil.cpp m8b_SceAppUtil.cpp
[=[#ifdef _WIN32
#include <winsock.h>
#else]=]
[=[#ifdef _WIN32
#include <winsock2.h> // Vitox shim (M8B.1): was <winsock.h> (desktop partition only on WindowsStore)
#else]=]
# 0.5.0.65: the DLC check built the vita-fs path by hand; construct_emulated_path gives the same path, and the USB folder
# while the title's DLC is on a USB drive
[=[    const auto drm_content_id_path{ emuenv.vita_fs_path / "ux0" / emuenv.io.device_paths.addcont0 / reinterpret_cast<const char *>(path) };]=]
[=[    const auto drm_content_id_path{ device::construct_emulated_path(VitaIoDevice::ux0, fs::path(emuenv.io.device_paths.addcont0) / reinterpret_cast<const char *>(path), emuenv.vita_fs_path) };]=])
vitox_m5a_flags(vitox_hle)
set_target_properties(vitox_hle PROPERTIES FOLDER vitox)
target_include_directories(vitox_hle PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe" "${VITA3K}/vita3k/modules")
target_include_directories(vitox_hle PRIVATE "${VITA3K}/vita3k/ctrl/include" "${VITA3K}/vita3k/touch/include")
set_property(SOURCE "${CMAKE_BINARY_DIR}/vitox-patched/m8b_SceAppUtil.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${VITA3K}/vita3k/modules/SceAppUtil")
target_link_libraries(vitox_hle PUBLIC vitox_hostio vitox_dlmalloc)
message(STATUS "Vitox hle: module_parent.cpp(shim: selected NID tables) load_module.cpp SceLibKernel SceIofilemgr SceThreadmgr SceModulemgr + dlmalloc")

# ---- M6B part B (BUILD-ONLY): Vita3K Vulkan backend with the direct dzn ICD entry point ---------
# Guarded substitution of renderer/src/vulkan/renderer.cpp: both DispatchLoaderDynamic init sites get a
# VITOX_UWP branch next to the existing Android/adreno one, taking vk_icdGetInstanceProcAddr from the
# packaged vulkan_dzn.dll (compat/vitox_vk_entry.cpp) and logging its source. Vita3K still creates and
# owns its VkInstance/VkDevice. VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0 removes vulkan-hpp's
# vulkan-1.dll loader entirely (no global Vulkan loader dependency).
vitox_substitute(vita3k/renderer/src/vulkan/renderer.cpp vk_renderer.cpp
[=[    features.use_mask_bit = true;
]=]
[=[    features.use_mask_bit = !::vitox_mask_emulation_off; // Vitox 0.3.3.2 DIAGNOSTIC (texdiag 35): set by the launcher before renderer::init
]=]
[=[            delete callback->callback;
    }

    context = nullptr;
]=]
[=[            delete callback->callback;
    }

    // Vitox 0.2.0.78 (every game session left ~0.8 GB of GPU memory behind; the 4th or 5th game in one run of the app would
    // hit the 5 GB limit): the render context is owned by a unique_ptr inside the guest's SceGxmContext, which lives in
    // guest memory and is never destructed when a session is torn down, so its six stream/uniform ring buffers were
    // never freed (and kept their D3D12 heaps alive after the device was destroyed). A game that destroyed its context
    // itself has already set this pointer to null (handle_destroy_context).
    delete context;
    context = nullptr;
]=]
[=[    pipeline_cache.cleanup();

    for (int i = 0; i < MAX_FRAMES_RENDERING; i++)
        frames[i].destroy_queue.destroy_objects();

    screen_renderer.cleanup();

    overlay_renderer.destroy();

    surface_cache.cleanup();

    texture_cache.cleanup();
]=]
[=[    LOG_INFO("Vitox cleanup step: begin | {}", vitox_gpu_mem_text());
    pipeline_cache.cleanup();
    LOG_INFO("Vitox cleanup step: pipeline cache | {}", vitox_gpu_mem_text());

    for (int i = 0; i < MAX_FRAMES_RENDERING; i++)
        frames[i].destroy_queue.destroy_objects();
    LOG_INFO("Vitox cleanup step: destroy queues | {}", vitox_gpu_mem_text());

    screen_renderer.cleanup();

    overlay_renderer.destroy();
    LOG_INFO("Vitox cleanup step: screen + overlay renderer | {}", vitox_gpu_mem_text());

    surface_cache.cleanup();
    LOG_INFO("Vitox cleanup step: surface cache | {}", vitox_gpu_mem_text());

    texture_cache.cleanup();
    LOG_INFO("Vitox cleanup step: texture cache | {}", vitox_gpu_mem_text());

    // Vitox 0.6.0.1 (130-790 MB of GPU memory stayed behind after every game session): like the context above, a render
    // target is owned by a unique_ptr in guest memory; when the session is torn down before the game destroyed its
    // targets, nobody freed their colour, depth-stencil and mask images.
    {
        const size_t vitox_left = vitox_live_render_targets.size();
        while (!vitox_live_render_targets.empty())
            delete vitox_live_render_targets.back(); // the destructor takes it off the list
        LOG_INFO("Vitox cleanup step: {} render targets the game had left | {}", vitox_left, vitox_gpu_mem_text());
    }
]=]
[=[    mapped_memories.clear();
    buffer_trapping.trapped_buffers.clear();

    default_image.destroy();
    default_buffer.destroy();
]=]
[=[    mapped_memories.clear();
    buffer_trapping.trapped_buffers.clear();
    LOG_INFO("Vitox cleanup step: mapped memories | {}", vitox_gpu_mem_text());

    default_image.destroy();
    default_buffer.destroy();
]=]
[=[    allocator.destroy();

    vkutil::deinit();

    device.destroy();
]=]
[=[    {
        // Vitox 0.2.0.77 DIAGNOSTIC: what the allocator still holds right before it is destroyed (= never freed objects)
        const vma::TotalStatistics vitox_st = allocator.calculateStatistics();
        LOG_INFO("Vitox cleanup step: before allocator.destroy: VMA still holds {} allocations, {:.1f} MiB in {} blocks ({:.1f} MiB) | {}", vitox_st.total.statistics.allocationCount,
            vitox_st.total.statistics.allocationBytes / 1048576.0, vitox_st.total.statistics.blockCount, vitox_st.total.statistics.blockBytes / 1048576.0, vitox_gpu_mem_text());
    }
    allocator.destroy();
    LOG_INFO("Vitox cleanup step: allocator destroyed | {}", vitox_gpu_mem_text());

    vkutil::deinit();

    device.destroy();
    LOG_INFO("Vitox cleanup step: device destroyed | {}", vitox_gpu_mem_text());
]=]
[=[#include <renderer/functions.h>
]=]
[=[#include <renderer/functions.h>
#ifdef VITOX_UWP
#include <vitox_vk_entry.h> // Vitox shim (M6B)
#endif
#include <string>
std::string vitox_gpu_mem_text(); // Vitox 0.2.0.77 DIAGNOSTIC (vitox_homebrew_launcher.cpp)
#include <vector>
namespace renderer::vulkan {
struct VKRenderTarget;
extern std::vector<VKRenderTarget *> vitox_live_render_targets; // Vitox 0.6.0.1 (vulkan/creation.cpp)
} // namespace renderer::vulkan
extern "C" bool vitox_mask_emulation_off; // Vitox 0.3.3.2 DIAGNOSTIC (texdiag 35, vitox_homebrew_launcher.cpp)
]=]
[=[#else
        VULKAN_HPP_DEFAULT_DISPATCHER.init();
#endif]=]
[=[#elif defined(VITOX_UWP)
        // Vitox shim (M6B): no Vulkan loader on Xbox - direct Mesa Dozen ICD entry point
        PFN_vkGetInstanceProcAddr vk_get_instance_proc_addr = vitox_vk_get_instance_proc_addr();
        LOG_INFO("Vitox: Vulkan entry points from {}", vitox_vk_proc_addr_source());
        if (!vk_get_instance_proc_addr)
            return false;

        VULKAN_HPP_DEFAULT_DISPATCHER.init(vk_get_instance_proc_addr);
#else
        VULKAN_HPP_DEFAULT_DISPATCHER.init();
#endif]=]
[=[#else
        dispatch.init();
#endif]=]
[=[#elif defined(VITOX_UWP)
        // Vitox shim (M6B): direct Mesa Dozen ICD entry point (see vulkan::create)
        PFN_vkGetInstanceProcAddr vk_get_instance_proc_addr = vitox_vk_get_instance_proc_addr();
        if (!vk_get_instance_proc_addr)
            return info;

        dispatch.init(vk_get_instance_proc_addr);
#else
        dispatch.init();
#endif]=]
# ---- M6C external presentation (only when a presenter is registered; compat/vitox_external_present.h) ----
[=[#include <vitox_vk_entry.h> // Vitox shim (M6B)
#endif
]=]
[=[#include <vitox_vk_entry.h> // Vitox shim (M6B)
#include <vitox_external_present_vk.h> // Vitox M6C: external presentation
#endif
]=]
[=[        } else {
            instance_extensions.push_back(vk::KHRSurfaceExtensionName);]=]
[=[#ifdef VITOX_UWP
        } else if (vitox_external_presenter()) {
            // Vitox M6C: external presentation - no VkSurfaceKHR, so no surface instance extensions
            LOG_INFO("Vitox: external presentation active - no surface instance extensions");
#endif
        } else {
            instance_extensions.push_back(vk::KHRSurfaceExtensionName);]=]
[=[            && vk_state.physical_device.getSurfaceSupportKHR(i, vk_state.screen_renderer.surface)) {]=]
[=[#ifdef VITOX_UWP
            // Vitox M6C: with external presentation the host D3D12 queue presents; any graphics+transfer family works
            && (vitox_external_presenter() || vk_state.physical_device.getSurfaceSupportKHR(i, vk_state.screen_renderer.surface))) {
#else
            && vk_state.physical_device.getSurfaceSupportKHR(i, vk_state.screen_renderer.surface)) {
#endif]=]
[=[        if (!physical_device.getSurfaceSupportKHR(
                general_family_index, screen_renderer.surface)) {]=]
[=[#ifdef VITOX_UWP
        if (!vitox_external_presenter() && !physical_device.getSurfaceSupportKHR(general_family_index, screen_renderer.surface)) { // Vitox M6C
#else
        if (!physical_device.getSurfaceSupportKHR(
                general_family_index, screen_renderer.surface)) {
#endif]=]
[=[        device_info.get().setQueueCreateInfos(queue_infos);
        device_info.get().setPEnabledExtensionNames(device_extensions);]=]
[=[#ifdef VITOX_UWP
        // Vitox M6C: external-memory/semaphore + timeline extensions for the host bridge (before the pointer is taken)
        if (vitox_external_presenter() && !vitox_xp_add_device_extensions(physical_device, device_extensions))
            return false;
#endif
        device_info.get().setQueueCreateInfos(queue_infos);
        device_info.get().setPEnabledExtensionNames(device_extensions);]=]
[=[        try {
            device = physical_device.createDevice(device_info.get());]=]
[=[#ifdef VITOX_UWP
        // Vitox M6C: timeline-semaphore feature, chained after every StructureChain unlink above
        if (vitox_external_presenter())
            vitox_xp_chain_device_features(instance, physical_device, device_info.get());
#endif
        try {
            device = physical_device.createDevice(device_info.get());]=]
[=[        vk::ImageView surface_handle = surface_cache.sourcing_color_surface_for_presentation(
            frame.base, frame.pitch, viewport);
]=]
[=[        vk::ImageView surface_handle = surface_cache.sourcing_color_surface_for_presentation(
            frame.base, frame.pitch, viewport);
#ifdef VITOX_DIAG_M7B
        {
            // Vitox M7B.5 DIAGNOSTIC (read-only): checkpoint B - which source the screen renderer is fed
            static uint64_t vitox_n = 0, vitox_hits = 0, vitox_misses = 0;
            ++vitox_n;
            surface_handle ? ++vitox_hits : ++vitox_misses;
            if (vitox_n <= 3 || vitox_n == 60 || vitox_n == 600 || vitox_n == 2000 || vitox_n % 300 == 0) {
                const uint32_t *gm = static_cast<const uint32_t *>(frame.base.get(mem));
                const uint32_t gw = static_cast<uint32_t>(frame.image_size.x), gh = static_cast<uint32_t>(frame.image_size.y);
                LOG_INFO("Vitox [M7B.5] B display #{}: fb 0x{:08X} pitch {} {}x{} -> surface cache {} (view {}) | viewport off {},{} {}x{} tex {}x{} | "
                         "{} | guest memory centre 0x{:08X} corner(4,4) 0x{:08X} | totals hit {} miss {}",
                    vitox_n, frame.base.address(), frame.pitch, gw, gh, surface_handle ? "HIT" : "MISS",
                    static_cast<void *>(static_cast<VkImageView>(surface_handle)), viewport.offset_x, viewport.offset_y, viewport.width, viewport.height,
                    viewport.texture_width, viewport.texture_height,
                    surface_handle ? "GPU colour surface used directly" : "fallback: guest-memory upload into vita_surface",
                    gm ? gm[(gh / 2) * frame.pitch + gw / 2] : 0u, gm ? gm[4 * frame.pitch + 4] : 0u, vitox_hits, vitox_misses);
            }
        }
#endif
]=])
# screen_renderer.cpp (M6C): with a registered presenter, ScreenRenderer keeps its swapchain_images/views/
# framebuffers/command buffers/fences semantics but gets N exportable images (no VkSurfaceKHR, no VkSwapchainKHR,
# no acquireNextImageKHR); submit signals the exported timeline semaphore and the host presents.
vitox_substitute(vita3k/renderer/src/vulkan/screen_renderer.cpp m6c_screen_renderer.cpp
[=[#include "vkutil/vkutil.h"
]=]
[=[#include "vkutil/vkutil.h"
#ifdef VITOX_UWP
#include <vitox_external_present_vk.h> // Vitox M6C: external presentation
#endif
]=]
[=[bool ScreenRenderer::create() {
]=]
[=[bool ScreenRenderer::create() {
#ifdef VITOX_UWP
    if (vitox_external_presenter()) {
        LOG_INFO("Vitox: external presentation - no VkSurfaceKHR");
        return true;
    }
#endif
]=]
[=[    const auto surface_formats = state.physical_device.getSurfaceFormatsKHR(surface);]=]
[=[#ifdef VITOX_UWP
    const auto surface_formats = vitox_external_presenter()
        ? std::vector<vk::SurfaceFormatKHR>{ { vk::Format::eB8G8R8A8Unorm, vk::ColorSpaceKHR::eSrgbNonlinear } } // Vitox M6C: host back buffer format
        : state.physical_device.getSurfaceFormatsKHR(surface);
#else
    const auto surface_formats = state.physical_device.getSurfaceFormatsKHR(surface);
#endif]=]
[=[    const auto present_modes = state.physical_device.getSurfacePresentModesKHR(surface);]=]
[=[#ifdef VITOX_UWP
    const auto present_modes = vitox_external_presenter()
        ? std::vector<vk::PresentModeKHR>{ vk::PresentModeKHR::eFifo } // Vitox M6C: host Present(1, 0) = vsync
        : state.physical_device.getSurfacePresentModesKHR(surface);
#else
    const auto present_modes = state.physical_device.getSurfacePresentModesKHR(surface);
#endif]=]
[=[    surface_capabilities = state.physical_device.getSurfaceCapabilitiesKHR(surface);
]=]
[=[#ifdef VITOX_UWP
    surface_capabilities = vitox_external_presenter() ? vitox_xp_capabilities() : state.physical_device.getSurfaceCapabilitiesKHR(surface);
#else
    surface_capabilities = state.physical_device.getSurfaceCapabilitiesKHR(surface);
#endif
]=]
[=[    // Create Swapchain
    {]=]
[=[#ifdef VITOX_UWP
    if (!vitox_external_presenter()) // Vitox M6C: no VkSwapchainKHR with external presentation
#endif
    // Create Swapchain
    {]=]
[=[    swapchain_images = state.device.getSwapchainImagesKHR(swapchain);]=]
[=[#ifdef VITOX_UWP
    swapchain_images = vitox_external_presenter() ? vitox_xp_create_images(*this) : state.device.getSwapchainImagesKHR(swapchain);
#else
    swapchain_images = state.device.getSwapchainImagesKHR(swapchain);
#endif]=]
[=[    if (swapchain) {
        state.device.destroySwapchainKHR(swapchain);
        swapchain = nullptr;
    }
}]=]
[=[    if (swapchain) {
        state.device.destroySwapchainKHR(swapchain);
        swapchain = nullptr;
    }
#ifdef VITOX_UWP
    if (vitox_external_presenter())
        vitox_xp_destroy_images(*this);
#endif
}]=]
[=[    state.device.destroy(swapchain);
    swapchain = nullptr;
]=]
[=[    state.device.destroy(swapchain);
    swapchain = nullptr;
#ifdef VITOX_UWP
    if (vitox_external_presenter())
        vitox_xp_destroy_images(*this);
#endif
]=]
[=[void ScreenRenderer::destroy_surface() {
]=]
[=[void ScreenRenderer::destroy_surface() {
#ifdef VITOX_UWP
    if (vitox_external_presenter()) {
        surface = nullptr;
        return;
    }
#endif
]=]
[=[    if (swapchain)
        acquire_result = state.device.acquireNextImageKHR(swapchain,]=]
[=[#ifdef VITOX_UWP
    if (vitox_external_presenter()) // Vitox M6C: round-robin over the exported images, waits for the host copy
        acquire_result = vitox_xp_acquire(*this) ? vk::Result::eSuccess : vk::Result::eNotReady;
    else
#endif
    if (swapchain)
        acquire_result = state.device.acquireNextImageKHR(swapchain,]=]
[=[    // first submit the command buffer
    current_cmd_buffer.endRenderPass();
    current_cmd_buffer.end();
]=]
[=[    // first submit the command buffer
    current_cmd_buffer.endRenderPass();
    current_cmd_buffer.end();
#ifdef VITOX_UWP
    if (vitox_external_presenter()) { // Vitox M6C: signal the exported timeline semaphore, host waits + presents
        vitox_xp_submit_present(*this);
        swapchain_image_idx = ~0;
        current_cmd_buffer = nullptr;
        return;
    }
#endif
]=]
[=[    if (!need_rebuild && !need_surface_recreate && swapchain && surface_matches_window_size())]=]
[=[#ifdef VITOX_UWP
    if (!need_rebuild && !need_surface_recreate && (swapchain || (vitox_external_presenter() && !swapchain_images.empty())) && surface_matches_window_size())
#else
    if (!need_rebuild && !need_surface_recreate && swapchain && surface_matches_window_size())
#endif]=]
[=[    create_swapchain();
    return static_cast<bool>(swapchain);]=]
[=[    create_swapchain();
#ifdef VITOX_UWP
    if (vitox_external_presenter())
        return !swapchain_images.empty();
#endif
    return static_cast<bool>(swapchain);]=])
# pipeline_cache.cpp: the only SDL use in the Vulkan backend is SDL_GetNumLogicalCPUCores() (worker count
# for async pipeline compilation) -> std::thread::hardware_concurrency(), the same value on Windows.
vitox_substitute(vita3k/renderer/src/vulkan/pipeline_cache.cpp pipeline_cache.cpp
[=[#include <renderer/vulkan/pipeline_cache.h>
]=]
[=[#include <renderer/vulkan/pipeline_cache.h>
extern int vitox_texdiag_mode; // Vitox 0.3.3.9 DIAGNOSTIC (texdiag 48)
]=]
[=[    if (is_fragment_disabled && state.features.use_mask_bit) {]=]
[=[    const bool vitox_mask_test = state.features.use_mask_bit && ::vitox_texdiag_mode != 48; // Vitox 0.3.3.9 DIAGNOSTIC: 48 = depth-only draws without the mask test shader (before ea14eb2a)
    if (is_fragment_disabled && vitox_mask_test) {]=]
[=[    const uint32_t shader_stage_count = is_fragment_disabled && !state.features.use_mask_bit ? 1U : 2U;]=]
[=[    const uint32_t shader_stage_count = is_fragment_disabled && !vitox_mask_test ? 1U : 2U;]=]
# STUTTER (0.0.24.171, user-chosen option 3): upstream compiles pipelines already listed in the saved pipeline cache
# synchronously on the render thread ("creation time almost instantaneous"). On Xbox the D3D12 driver still compiles each PSO
# to GPU code, so every known pipeline stalled a frame at first use per session. Known pipelines now take the async path too
# (draws using a pipeline still compiling are skipped for a frame or two); upstream's consider_for_async exemptions remain.
[=[    const bool compile_pipeline_async = !maskupdate && !context.shader_hints.masked_framebuffer_fetch && !already_in_cache && consider_for_async && use_async_compilation;
]=]
[=[#ifdef VITOX_UWP
    const bool compile_pipeline_async = !maskupdate && !context.shader_hints.masked_framebuffer_fetch && consider_for_async && use_async_compilation; // Vitox 0.0.24.171: also when already_in_cache
#else
    const bool compile_pipeline_async = !maskupdate && !context.shader_hints.masked_framebuffer_fetch && !already_in_cache && consider_for_async && use_async_compilation;
#endif
]=]
# M9A.10 FIX (0.0.24.169): precompile_shader() loads "vk<CURRENT_VERSION>-<hash>.spv" from the disk cache and uses it directly;
# the compile path (load_spirv_shader, Vitox tag "vk13vx...") only runs when that file is missing. Gravity Rush's cache predates
# the Vitox tag, so every Vitox shader-translator change since 0.0.24.118 never reached the GPU. Use the same tagged name here.
[=[    const std::string shader_file_name = fmt::format("vk{}-{}.spv", shader::CURRENT_VERSION, hex_string(shader_hash));
]=]
[=[#ifdef VITOX_UWP
    const std::string shader_file_name = fmt::format("vk{}vx169{}-{}.spv", shader::CURRENT_VERSION, state.features.support_scaled_attribute_formats ? "" : "ns", hex_string(shader_hash)); // Vitox M9A.10 (0.0.24.169); 0.5.0.42: own cache without scaled vertex formats
#else
    const std::string shader_file_name = fmt::format("vk{}-{}.spv", shader::CURRENT_VERSION, hex_string(shader_hash));
#endif
]=]
[=[#include <SDL3/SDL_cpuinfo.h>]=]
[=[#include <thread> // Vitox shim (M6B): was <SDL3/SDL_cpuinfo.h>]=]
[=[    const int nb_logical_threads = SDL_GetNumLogicalCPUCores();]=]
[=[    const int nb_logical_threads = static_cast<int>(std::thread::hardware_concurrency()); // Vitox shim: was SDL_GetNumLogicalCPUCores()]=]
# ---- M7B.6 DIAGNOSTIC (read-only, VITOX_UWP): render-pass attachments, full pipeline create-info, converted shaders ----
[=[#include <thread> // Vitox shim (M6B): was <SDL3/SDL_cpuinfo.h>]=]
[=[#include <thread> // Vitox shim (M6B): was <SDL3/SDL_cpuinfo.h>
#ifdef VITOX_UWP
#include <vitox_m7b6_diag.h> // Vitox M7B.6 diagnostic (logging only)
#endif]=]
[=[    render_passes_map[format] = state.device.createRenderPass(pass_info);
]=]
[=[    render_passes_map[format] = state.device.createRenderPass(pass_info);
#ifdef VITOX_UWP
    vitox_m7b6_log_render_pass(render_passes_map[format], format, force_load, force_store, is_color_transient, no_color, state.deep_stencil_use,
        color_attachment, ds_attachment); // Vitox M7B.6 diagnostic
#endif
]=]
[=[    const auto result = state.device.createGraphicsPipeline(pipeline_cache, pipeline_info);
]=]
[=[    // Vitox 0.3.3.20 DIAGNOSTIC: which pipelines Dozen takes long to build (start + end with the program hashes)
    const auto vitox_pso_t0 = std::chrono::steady_clock::now();
    LOG_INFO("Vitox pso begin vs {} fs {} | frag_disabled {} fb_fetch {} interlock {} discard {} | prim {}", hex_string(vertex_program.hash).substr(0, 8),
        hex_string(fragment_program.hash).substr(0, 8), is_fragment_disabled, gxm_fragment_shader->is_frag_color_used(), use_shader_interlock,
        gxm_fragment_shader->is_discard_used(), static_cast<int>(type));
    const auto result = state.device.createGraphicsPipeline(pipeline_cache, pipeline_info);
    LOG_INFO("Vitox pso end vs {} fs {} in {:.1f} ms", hex_string(vertex_program.hash).substr(0, 8), hex_string(fragment_program.hash).substr(0, 8),
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - vitox_pso_t0).count());
#ifdef VITOX_UWP
    // Vitox M7B.6 DIAGNOSTIC: the exact create-info this pipeline got, plus the GXM inputs that chose it.
    // 0.0.24.51: formatted only when the diagnostic is enabled, and only from the record prefix (record_pipeline_len):
    // the async CompileRequest copies just that prefix, so reading the dynamic state after vertex_streams (stencil
    // values, depth bias) ran past the end of the heap request (compiler_thread access violation, 0.0.24.46).
    if (vitox_m7b6_diag_enabled())
        vitox_m7b6_log_pipeline(result.value, result.result, pipeline_info,
            fmt::format("gxm: fragment_disabled {} (front mode {} has_no_effect {}) OUTPUT_UNDEFINED {} use_shader_interlock {} | frag program_flags 0x{:X} "
                        "frag_color_used {} native_color {} discard {} depth_replace {} | frag output type {} components {} | coherent_fb_fetch {} direct_fragcolor {} "
                        "| primitive {} | two_sided {} | depth write mode {} func {}",
                is_fragment_disabled, static_cast<int>(record.front_side_fragment_program_mode), gxm_fragment_shader->has_no_effect(), frag_has_no_output,
                use_shader_interlock, gxm_fragment_shader->program_flags, gxm_fragment_shader->is_frag_color_used(), gxm_fragment_shader->is_native_color(),
                gxm_fragment_shader->is_discard_used(), gxm_fragment_shader->is_depth_replace_used(), static_cast<int>(gxm_fragment_shader->get_fragment_output_type()),
                gxm_fragment_shader->get_fragment_output_component_count(), support_coherent_framebuffer_fetch, state.features.direct_fragcolor, static_cast<int>(type),
                static_cast<int>(record.two_sided), static_cast<int>(record.front_depth_write_mode), static_cast<int>(record.front_depth_func)));
#endif
]=]
[=[#include <vitox_m7b6_diag.h> // Vitox M7B.6 diagnostic (logging only)]=]
[=[#include <vitox_m7b6_diag.h> // Vitox M7B.6 diagnostic (logging only)
#include <vitox_vertex_realign.h> // Vitox M9A.8: 4-byte aligned vertex streams]=]
# M9A.8 (0.0.24.94): the pipeline side of the aligned stream layout (vitox_vertex_realign.h; scene.cpp repacks the data)
[=[    uint32_t used_streams = 0;
]=]
[=[    uint32_t used_streams = 0;
#ifdef VITOX_UWP
    // Vitox M9A.8: 4-byte aligned stream layouts (memory mapping off: scene.cpp repacks each per-draw stream copy)
    static thread_local std::vector<uint16_t> vitox_new_offsets;
    vitox_new_offsets.assign(vertex_program.attributes.size(), 0);
    VitoxStreamLayout vitox_layouts[SCE_GXM_MAX_VERTEX_STREAMS];
    if (!state.features.enable_memory_mapping)
        for (uint32_t s = 0; s < vertex_program.streams.size() && s < SCE_GXM_MAX_VERTEX_STREAMS; s++)
            vitox_layouts[s] = vitox_realign_stream(vertex_program, s,
                [&](const SceGxmVertexAttribute &a) { return vkvert->attribute_infos.contains(a.regIndex); }, vitox_new_offsets.data());
#endif
]=]
[=[                .offset = attribute.offset + i * array_element_size });]=]
[=[#ifdef VITOX_UWP
                .offset = (vitox_layouts[attribute.streamIndex].repack ? vitox_new_offsets[&attribute - vertex_program.attributes.data()] : attribute.offset) + i * array_element_size });
#else
                .offset = attribute.offset + i * array_element_size });
#endif]=]
[=[#else
        const uint32_t stride = stream.stride;
#endif]=]
[=[#else
#ifdef VITOX_UWP
        const uint32_t stride = vitox_layouts[stream_index].repack ? vitox_layouts[stream_index].stride : stream.stride; // Vitox M9A.8
#else
        const uint32_t stride = stream.stride;
#endif
#endif]=]
# M9A.10 (0.0.24.118): the Vita3K shader cache key is "vk<CURRENT_VERSION>-<program hash>"; the gxp_parser uniform-buffer
# change alters the generated code for the same program, so the Vitox cache gets its own version tag
# (0.0.24.170: the diagnostic pairs of an M9A.10 block were removed here; the pairs below are older fixes)
[=[    const std::string shader_version = fmt::format("vk{}", shader::CURRENT_VERSION);]=]
[=[#ifdef VITOX_UWP
    const std::string shader_version = fmt::format("vk{}vx169{}", shader::CURRENT_VERSION, state.features.support_scaled_attribute_formats ? "" : "ns"); // Vitox M9A.10: bump with Vita3K-side shader changes (0.0.24.164: exact uniform copy); 0.5.0.42: "ns" = SPIR-V for devices without scaled vertex formats (One X SM 5.1)
#else
    const std::string shader_version = fmt::format("vk{}", shader::CURRENT_VERSION);
#endif]=]

# STUTTER option 1 (0.0.24.173, user-chosen): pipeline pre-warm at boot (compat/vitox_pipeline_prewarm.h). Every pipeline created
# is recorded as a recipe (its create-info inputs + render pass, under Vita3K's pipeline key), the patched dzn reports each D3D12
# variant a pipeline needs at draw time, and both are saved next to the SPIR-V cache. read_pipeline_cache() (now called at boot by
# the launcher) rebuilds all recipes with cached shaders, with their variants, on worker threads, before the game's first draw.
[=[#include <vitox_vertex_realign.h> // Vitox M9A.8: 4-byte aligned vertex streams]=]
[=[#include <vitox_vertex_realign.h> // Vitox M9A.8: 4-byte aligned vertex streams
#include <vitox_pipeline_prewarm.h> // Vitox 0.0.24.173: pipeline pre-warm]=]
[=[    const GxmRecordState *get_record() {
]=]
[=[#ifdef VITOX_UWP
    uint64_t vitox_key = 0; // Vitox 0.0.24.173: pipeline pre-warm recipe key + render pass
    vitox_prewarm::RenderPassParams vitox_rp{};
#endif
    const GxmRecordState *get_record() {
]=]
[=[        vk::Pipeline pipeline = compile_pipeline(request->type, request->render_pass, *request->vertex_program_gxm, *request->fragment_program_gxm, *request->get_record(), request->hints, mem);
]=]
[=[#ifdef VITOX_UWP
        vitox_prewarm::tl_context = { request->vitox_key, request->vitox_rp }; // Vitox 0.0.24.173
#endif
        vk::Pipeline pipeline = compile_pipeline(request->type, request->render_pass, *request->vertex_program_gxm, *request->fragment_program_gxm, *request->get_record(), request->hints, mem);
]=]
[=[        LOG_CRITICAL("Failed to create pipeline.");
        return nullptr;
    }

    return result.value;
]=]
[=[        LOG_CRITICAL("Failed to create pipeline.");
        return nullptr;
    }

#ifdef VITOX_UWP
    vitox_prewarm::record(&next_pipeline_cache_save, static_cast<VkPipeline>(result.value), *reinterpret_cast<const VkGraphicsPipelineCreateInfo *>(&pipeline_info),
        vertex_program.hash.data(), fragment_program.hash.data(), vertex_program.texture_count, fragment_program.texture_count); // Vitox 0.0.24.173
#endif
    return result.value;
]=]
[=[    const vk::RenderPass render_pass = maskupdate ? retrieve_mask_render_pass() : (use_shader_interlock ? context.current_shader_interlock_pass : context.current_render_pass);
]=]
[=[    const vk::RenderPass render_pass = maskupdate ? retrieve_mask_render_pass() : (use_shader_interlock ? context.current_shader_interlock_pass : context.current_render_pass);
#ifdef VITOX_UWP
    // Vitox 0.0.24.173: the parameters of this render pass, for the pre-warm recipe (only reached when the pipeline is not built yet)
    vitox_prewarm::RenderPassParams vitox_rp{};
    {
        const auto vitox_find = [&](const std::map<vk::Format, vk::RenderPass> &m, uint32_t transient, uint32_t load, uint32_t store, uint32_t no_color) {
            for (const auto &[fmt, pass] : m)
                if (pass == render_pass) {
                    vitox_rp = { static_cast<uint32_t>(fmt), load, store, transient, no_color, 1 };
                    return true;
                }
            return false;
        };
        bool vitox_found = vitox_find(shader_interlock_pass, 0, 0, 0, 1);
        for (uint32_t i = 0; i < 2 && !vitox_found; i++)
            for (uint32_t j = 0; j < 2 && !vitox_found; j++)
                for (uint32_t k = 0; k < 2 && !vitox_found; k++)
                    vitox_found = vitox_find(render_passes[i][j][k], i, j, k, 0);
    }
#endif
]=]
[=[        memcpy(request->record_data, &record, record_pipeline_len);
]=]
[=[        memcpy(request->record_data, &record, record_pipeline_len);
#ifdef VITOX_UWP
        request->vitox_key = key; // Vitox 0.0.24.173
        request->vitox_rp = vitox_rp;
#endif
]=]
[=[        vk::Pipeline result = compile_pipeline(type, render_pass, vertex_program_gxm, fragment_program_gxm, record, context.shader_hints, mem);
]=]
[=[#ifdef VITOX_UWP
        vitox_prewarm::tl_context = { key, vitox_rp }; // Vitox 0.0.24.173
#endif
        vk::Pipeline result = compile_pipeline(type, render_pass, vertex_program_gxm, fragment_program_gxm, record, context.shader_hints, mem);
]=]
[=[    renderer::save_shaders_cache_hashs(state, shader_cache_copy);
]=]
[=[    renderer::save_shaders_cache_hashs(state, shader_cache_copy);
#ifdef VITOX_UWP
    vitox_prewarm::save(state.shaders_path.wstring()); // Vitox 0.0.24.173
#endif
]=]
[=[void PipelineCache::read_pipeline_cache() {
]=]
[=[void PipelineCache::read_pipeline_cache() {
#ifdef VITOX_UWP
    // Vitox 0.0.24.173: pipeline pre-warm, run when this function returns (after the saved pipeline cache data, if any, is loaded)
    struct VitoxAtExit {
        std::function<void()> f;
        ~VitoxAtExit() { f(); }
    } vitox_at_exit{ [this] {
        vitox_prewarm::run(&next_pipeline_cache_save, state.device, pipeline_cache, state.shaders_path.wstring(), shader::GAMMA_CORRECTION_SPECIALIZATION_ID,
            [this](const uint8_t *h) {
                Sha256Hash hash;
                memcpy(hash.data(), h, hash.size());
                return static_cast<VkShaderModule>(precompile_shader(hash));
            },
            [this](const vitox_prewarm::RenderPassParams &p) {
                return static_cast<VkRenderPass>(retrieve_render_pass(static_cast<vk::Format>(p.format), p.force_load, p.force_store, p.is_color_transient, p.no_color));
            },
            [this](uint32_t v, uint32_t f) { return static_cast<VkPipelineLayout>(pipeline_layouts[v][f]); },
            [this](uint64_t key, VkPipeline p) {
                vk::Pipeline &slot = pipelines[key];
                if (slot)
                    state.device.destroy(vk::Pipeline(p)); // already built (not expected at boot)
                else
                    slot = vk::Pipeline(p);
            });
    } };
#endif
]=])
# ---- 0.0.24.51 (M9A.6) DIAGNOSTIC (logging only): a failed texture image creation throws vk::SystemError out of
# VKTextureCache, which ended the process with SIGABRT and no record (Gravity Rush, 0.0.24.50). Log the create-info, the
# result and what the device reports for that format, then rethrow: the behaviour stays upstream's.
# 0.0.24.53 (M9A.6) COMPAT: dzn (Vulkan on D3D12) has no A2R10G10B10 (D3D12 has only R10G10B10A2 = Vulkan A2B10G10R10),
# so GXM U2U10U10U10 textures (0.0.24.51: ErrorFormatNotSupported) and colour surfaces (0.0.24.52: init_image throw) failed
# to create (Gravity Rush). When the device cannot sample AND render A2R10G10B10, vitox_a2rgb10_fallback makes both format
# translations return A2B10G10R10: the same logical RGBA, so shaders, attachments, swizzles and surface/texture matching
# are unchanged. Only the packed bit order differs, which matters where guest bytes meet the image: texture upload
# converts it (texture/cache.cpp below). Surface-to-guest-memory sync needs memory mapping, which is disabled here.
# Devices with A2R10G10B10 keep upstream's path exactly. Upstream never produces A2B10G10R10 itself.
vitox_substitute(vita3k/renderer/src/vulkan/texture.cpp m9a6_vk_texture.cpp
[=[    if (lookup_result.has_value()) {
        // get the sampler now
]=]
[=[    if (::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0) // Vitox 0.2.0.59 DIAGNOSTIC window
        LOG_INFO("Vitox scenediag: TEX scene {} unit {} addr 0x{:08X} {}x{} format 0x{:08X} type 0x{:X} mips {} -> {} | uaddr {} vaddr {} min {} mag {} mipf {} bias {} lod {},{}", context.scene_timestamp, index,
            texture.data_addr << 2, gxm::get_width(texture), gxm::get_height(texture), static_cast<uint32_t>(format), static_cast<uint32_t>(texture.texture_type()),
            texture.true_mip_count(), !lookup_result.has_value() ? "guest memory" : is_depth_surface ? "depth-stencil surface" : "colour surface",
            static_cast<uint32_t>(texture.uaddr_mode), static_cast<uint32_t>(texture.vaddr_mode), static_cast<uint32_t>(texture.min_filter), static_cast<uint32_t>(texture.mag_filter),
            static_cast<uint32_t>(texture.mip_filter), static_cast<uint32_t>(texture.lod_bias), static_cast<uint32_t>(texture.lod_min0), static_cast<uint32_t>(texture.lod_min1)); // 0.2.0.66: sampler state
    if (lookup_result.has_value()) {
        // get the sampler now
]=]
[=[void sync_texture(VKContext &context, MemState &mem, std::size_t index, SceGxmTexture texture, const Config &config) {
]=]
[=[// Vitox 0.2.0.56 macrotile replay (m7b6_context.cpp): while a scene is replayed per macrotile, most draws fall outside
// the current macrotile and are skipped. A texture set for a skipped draw must not cost a render-target copy, so the
// sync is deferred until a draw is really executed (vulkan::draw calls vitox_mt_flush_textures).
} // namespace renderer::vulkan
extern bool vitox_mt_active;
extern uint32_t vitox_mt_deferred_mask;
#include <atomic>
extern std::atomic<int> vitox_scene_diag_frames; // Vitox 0.2.0.53 DIAGNOSTIC (m6c_transfer.cpp)
namespace renderer::vulkan {
static SceGxmTexture vitox_mt_deferred[SCE_GXM_MAX_TEXTURE_UNITS * 2];
static bool vitox_mt_flushing = false;
void vitox_mt_flush_textures(VKContext &context, MemState &mem, const Config &config, uint32_t vertex_count, uint32_t fragment_count) {
    if (!::vitox_mt_deferred_mask)
        return;
    vitox_mt_flushing = true;
    for (std::size_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS * 2; i++) {
        const bool used = i < SCE_GXM_MAX_TEXTURE_UNITS ? i < fragment_count : (i - SCE_GXM_MAX_TEXTURE_UNITS) < vertex_count;
        if (used && (::vitox_mt_deferred_mask & (1u << i))) {
            sync_texture(context, mem, i, vitox_mt_deferred[i], config);
            ::vitox_mt_deferred_mask &= ~(1u << i);
        }
    }
    vitox_mt_flushing = false;
}

void sync_texture(VKContext &context, MemState &mem, std::size_t index, SceGxmTexture texture, const Config &config) {
    if (::vitox_mt_active && !vitox_mt_flushing && index < SCE_GXM_MAX_TEXTURE_UNITS * 2) {
        vitox_mt_deferred[index] = texture;
        ::vitox_mt_deferred_mask |= 1u << index;
        return;
    }
]=]
[=[void VKTextureCache::configure_texture(const SceGxmTexture &gxm_texture) {
]=]
[=[void VKTextureCache::configure_texture(const SceGxmTexture &gxm_texture) {
    ::vitox_tex_generation++; // Vitox 0.2.0.49: a new image/view may reuse a freed handle value; scene.cpp rewrites descriptors once
]=]
# (0.0.24.170: the diagnostic pairs of an M9A.10 block were removed here; the pairs below are older fixes)
[=[    support_a2rgb10 = static_cast<bool>(a2rgb10_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);
]=]
[=[    support_a2rgb10 = static_cast<bool>(a2rgb10_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);
    {
        // Vitox M9A.6 compat (see core-build/CMakeLists.txt)
        const vk::FormatFeatureFlags vitox_need = vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eColorAttachment;
        const vk::FormatProperties vitox_b10 = state.physical_device.getFormatProperties(vk::Format::eA2B10G10R10UnormPack32);
        const bool vitox_r10_ok = (a2rgb10_support.optimalTilingFeatures & vitox_need) == vitox_need;
        const bool vitox_b10_ok = (vitox_b10.optimalTilingFeatures & vitox_need) == vitox_need;
        vitox_a2rgb10_fallback = !vitox_r10_ok && vitox_b10_ok;
        LOG_INFO("Vitox [M9A.6] A2R10G10B10 sampled+attachment {} | A2B10G10R10 {} -> U2U10U10U10 uses {}", vitox_r10_ok, vitox_b10_ok,
            vitox_a2rgb10_fallback ? "A2B10G10R10 (bit order converted on upload)" : "A2R10G10B10 (upstream)");
    }
]=]
[=[    std::tie(image.image, image.allocation) = state.allocator.createImage(image_info, vkutil::vma_auto_alloc);
]=]
[=[    try {
        std::tie(image.image, image.allocation) = state.allocator.createImage(image_info, vkutil::vma_auto_alloc);
    } catch (const vk::SystemError &e) {
        // Vitox M9A.6 diagnostic: what failed, then the upstream exception continues unchanged
        std::string vitox_props;
        try {
            const vk::ImageFormatProperties p = state.physical_device.getImageFormatProperties(image_info.format, image_info.imageType,
                image_info.tiling, image_info.usage, image_info.flags);
            vitox_props = fmt::format("format query: supported maxExtent {}x{} maxMips {} maxLayers {} maxBytes {}", p.maxExtent.width,
                p.maxExtent.height, p.maxMipLevels, p.maxArrayLayers, p.maxResourceSize);
        } catch (const vk::SystemError &q) {
            vitox_props = fmt::format("format query: {} (code {})", q.what(), q.code().value());
        }
        LOG_CRITICAL("Vitox [M9A.6] texture createImage failed: {} (code {}) | format {} ({}) extent {}x{} mips {} layers {} flags 0x{:X} usage 0x{:X} | {}",
            e.what(), e.code().value(), vk::to_string(image_info.format), static_cast<int>(image_info.format), image_info.extent.width, image_info.extent.height,
            image_info.mipLevels, image_info.arrayLayers, static_cast<uint32_t>(image_info.flags), static_cast<uint32_t>(image_info.usage), vitox_props);
        throw;
    }
]=]
[=[#include <vkutil/vkutil.h>
]=]
[=[#include <vkutil/vkutil.h>

extern bool vitox_a2rgb10_fallback; // Vitox M9A.6 compat, defined in m9a6_gxm_to_vulkan.cpp
#include <mutex> // Vitox 0.1.1.10
#include <unordered_map> // Vitox 0.1.1.10
]=]
# ---- 0.1.1.10 COMPAT (Killzone Mercenary campaign abort): textures in formats Dozen cannot sample (R8/R8G8 sRGB,
# R4G4B4A4, and A1R5G5B5/R5G6B5 if absent) are created as RGBA8 and expanded on upload.
[=[    if (gxm_texture.gamma_mode)
        vk_format = linear_to_srgb(vk_format);
]=]
[=[    if (gxm_texture.gamma_mode)
        vk_format = linear_to_srgb(vk_format);
    {
        // Vitox 0.1.1.10 compat (Killzone Mercenary campaign): Dozen on the Xbox GPU cannot sample some small formats that
        // D3D12 has no equivalent for (R8 sRGB, R8G8 sRGB, R4G4B4A4; createImage -> ErrorOutOfDeviceMemory, the render thread
        // aborted). Such textures are created as RGBA8 (sRGB when the original was) and expanded on upload (upload_texture_impl
        // below), keeping the same logical channels, so the view swizzle and the shaders are unchanged. Supported formats keep
        // upstream's path exactly.
        const vk::Format vitox_orig = vk_format;
        vk::Format vitox_sub = vk::Format::eUndefined;
        switch (vk_format) {
        case vk::Format::eR8Srgb:
        case vk::Format::eR8G8Srgb:
            vitox_sub = vk::Format::eR8G8B8A8Srgb;
            break;
        case vk::Format::eR4G4B4A4UnormPack16:
        case vk::Format::eA1R5G5B5UnormPack16:
        case vk::Format::eR5G6B5UnormPack16:
            vitox_sub = vk::Format::eR8G8B8A8Unorm; // upstream has no sRGB variant of these either
            break;
        default:
            break;
        }
        if (vitox_sub != vk::Format::eUndefined && !vitox_can_sample(state.physical_device, vk_format)) {
            vk_format = vitox_sub;
            static uint32_t vitox_logged_mask = 0;
            const uint32_t bit = 1u << (static_cast<uint32_t>(vitox_orig) & 31);
            if (!(vitox_logged_mask & bit)) {
                vitox_logged_mask |= bit;
                LOG_INFO("Vitox [0.1.1.10] texture format {} not sampleable on this device -> {} (expanded on upload)",
                    vk::to_string(vitox_orig), vk::to_string(vk_format));
            }
        }
    }
]=]
[=[void VKTextureCache::upload_texture_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height,
]=]
[=[// Vitox 0.1.1.10 compat: expand a small-format texel row block to RGBA8 (the image was substituted in configure_texture).
// Vulkan packings: R4G4B4A4 R=15..12 G=11..8 B=7..4 A=3..0; A1R5G5B5 A=15 R=14..10 G=9..5 B=4..0; R5G6B5 R=15..11 G=10..5 B=4..0.
// Missing channels read as G=B=0, A=1, as the original single/dual-channel image would.
static const void *vitox_expand_to_rgba8(SceGxmTextureBaseFormat base_format, const void *pixels, uint32_t count, std::vector<uint8_t> &data) {
    data.resize(static_cast<size_t>(count) * 4);
    uint8_t *dst = data.data();
    const uint8_t *s8 = static_cast<const uint8_t *>(pixels);
    const uint16_t *s16 = static_cast<const uint16_t *>(pixels);
    for (uint32_t i = 0; i < count; i++, dst += 4) {
        switch (base_format) {
        case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
            dst[0] = s8[i], dst[1] = 0, dst[2] = 0, dst[3] = 255;
            break;
        case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8:
            dst[0] = s8[2 * i], dst[1] = s8[2 * i + 1], dst[2] = 0, dst[3] = 255;
            break;
        case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4: {
            const uint16_t v = s16[i];
            dst[0] = static_cast<uint8_t>(((v >> 12) & 0xF) * 17), dst[1] = static_cast<uint8_t>(((v >> 8) & 0xF) * 17);
            dst[2] = static_cast<uint8_t>(((v >> 4) & 0xF) * 17), dst[3] = static_cast<uint8_t>((v & 0xF) * 17);
            break;
        }
        case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5: {
            const uint16_t v = s16[i];
            const auto x5 = [](uint32_t c) { return static_cast<uint8_t>((c << 3) | (c >> 2)); };
            dst[0] = x5((v >> 10) & 31), dst[1] = x5((v >> 5) & 31), dst[2] = x5(v & 31), dst[3] = (v & 0x8000) ? 255 : 0;
            break;
        }
        case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5: {
            const uint16_t v = s16[i];
            const uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
            dst[0] = static_cast<uint8_t>((r << 3) | (r >> 2)), dst[1] = static_cast<uint8_t>((g << 2) | (g >> 4));
            dst[2] = static_cast<uint8_t>((b << 3) | (b >> 2)), dst[3] = 255;
            break;
        }
        default:
            dst[0] = dst[1] = dst[2] = 0, dst[3] = 255;
            break;
        }
    }
    return data.data();
}

void VKTextureCache::upload_texture_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height,
]=]
[=[        base_format = (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8) ? SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 : SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8S8;
    }
]=]
[=[        base_format = (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8) ? SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 : SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8S8;
    }
    // Vitox 0.1.1.10 compat: the image was created as RGBA8 in place of a format the device cannot sample (configure_texture)
    if ((image.format == vk::Format::eR8G8B8A8Unorm || image.format == vk::Format::eR8G8B8A8Srgb)
        && (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U8 || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8
            || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4 || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5
            || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5)) {
        text_data = vitox_expand_to_rgba8(base_format, pixels, pixels_per_stride * height, temp_data);
        base_format = SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8;
    }
]=]
[=[static vk::Format linear_to_srgb(const vk::Format format) {
]=]
[=[// Vitox 0.1.1.10 compat: can the device sample this format with optimal tiling? (cached per format)
static bool vitox_can_sample(vk::PhysicalDevice pd, vk::Format f) {
    static std::mutex m;
    static std::unordered_map<int, bool> cache;
    std::lock_guard<std::mutex> lock(m);
    const auto it = cache.find(static_cast<int>(f));
    if (it != cache.end())
        return it->second;
    const bool ok = static_cast<bool>(pd.getFormatProperties(f).optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);
    cache.emplace(static_cast<int>(f), ok);
    return ok;
}

static vk::Format linear_to_srgb(const vk::Format format) {
]=]
[=[#include <vkutil/vkutil.h>
]=]
[=[#include <vkutil/vkutil.h>
uint32_t vitox_lod_skip_levels(const SceGxmTexture &t); // Vitox 0.2.0.5, m9a6_texture_cache.cpp
extern int vitox_texdiag_mode; // Vitox 0.2.0.13 DIAGNOSTIC (m9a6_texture_cache.cpp)
#include <atomic>
extern std::atomic<uint64_t> vitox_tex_generation; // Vitox 0.2.0.49 (m7b6_vk_scene.cpp)
extern bool vitox_cur_streamed; // Vitox 0.2.0.27 DIAGNOSTIC mode 16 (m9a6_texture_cache.cpp)
extern uint32_t vitox_cur_basefmt; // Vitox 0.2.0.30 DIAGNOSTIC modes 18-21
extern "C" bool vitox_lbp_compat; // Vitox 0.3.1.9: LittleBigPlanet PS Vita page-table workaround (set by the launcher)
extern "C" bool vitox_lbp_compat_off; // Vitox 0.3.2.8: texdiag 38 turns the workaround off (diagnostic)
]=]
[=[    const uint16_t mip_count = renderer::texture::get_upload_mip(gxm_texture.true_mip_count(), width, height);
]=]
[=[    // Vitox 0.2.0.5 (Killzone Mercenary streamed textures): the image starts at the first loaded level (lod_min)
    const uint32_t vitox_skip = vitox_lod_skip_levels(gxm_texture);
    const uint16_t mip_count = static_cast<uint16_t>(renderer::texture::get_upload_mip(gxm_texture.true_mip_count(), width, height) - vitox_skip);
    width = std::max(width >> vitox_skip, 1U);
    height = std::max(height >> vitox_skip, 1U);
]=]
[=[        .minLod = static_cast<float>(texture.true_lod_min()),
]=]
[=[        // Vitox 0.2.0.24: the levels above lod_min are already cut from the image (vitox_lod_skip_levels)
        .minLod = std::max(0.0f, static_cast<float>(texture.true_lod_min()) - static_cast<float>(vitox_lod_skip_levels(texture))),
]=]
[=[    current_texture->memory_needed = align(memory_needed, 16);
]=]
[=[    // Vitox 0.2.0.13 DIAGNOSTIC mode 9: room for the D3D12-aligned upload layout (512-byte offsets, 256-byte row pitch)
    if (::vitox_texdiag_mode == 9)
        memory_needed += (is_cube ? 6u : 1u) * (2u * height * 256u + (mip_count + 1u) * 512u);
    current_texture->memory_needed = align(memory_needed, 16);
]=]
[=[    if (staging_buffer.used_so_far + upload_size > staging_buffer.buffer.size) {
        LOG_ERROR("Staging buffer size left ({}) is too small for texture size {}!", staging_buffer.buffer.size - staging_buffer.used_so_far, upload_size);
        return;
    }

    memcpy(static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far, text_data, upload_size);
]=]
[=[    { // Vitox 0.3.0.8 (Persona 5 Dancing in Starlight crash in 60 FPS mode): the game copies the frame into a buffer, samples it
      // as a texture and frees the buffer; with the guest running ahead of the render thread the block is already unmapped when
      // the texture is uploaded -> read access violation in this memcpy. An unreadable source uploads black instead.
        extern bool vitox_host_readable(const void *p, size_t n);
        if (upload_size && !vitox_host_readable(text_data, upload_size)) {
            static thread_local std::vector<uint8_t> vitox_zero;
            vitox_zero.assign(upload_size, 0);
            text_data = vitox_zero.data();
            static int vitox_logged = 0;
            if (vitox_logged < 8 && ++vitox_logged)
                LOG_WARN("Vitox 0.3.0.8: texture source {} ({} bytes) is not mapped any more (freed by the guest) - uploaded black", pixels, upload_size);
        }
    }
    // Vitox 0.2.0.13 DIAGNOSTIC mode 9 (was the 0.1.1.14 experiment): stage in the D3D12 layout so Dozen issues one direct
    // CopyTextureRegion (512-byte aligned offset, 256-byte aligned row pitch) instead of its emulated copy
    uint32_t vitox_row_length = pixels_per_stride;
    bool vitox_padded = false;
    if (::vitox_texdiag_mode == 9) {
        const bool vitox_bc = gxm::is_bcn_format(base_format);
        uint32_t unit = 0, unit_w = 1, rows = height, row_bytes = 0;
        if (vitox_bc) {
            unit = gxm::bits_per_pixel(base_format) * 16 / 8;
            unit_w = 4;
            rows = buffer_height / 4;
            row_bytes = pixels_per_stride / 4 * unit;
        } else if (!renderer::texture::is_astc_format(base_format)) {
            unit = (gxm::bits_per_pixel(base_format) + 7) >> 3;
            rows = height;
            row_bytes = pixels_per_stride * unit;
        }
        if (unit && (256u % unit) == 0 && row_bytes && static_cast<vk::DeviceSize>(row_bytes) * rows == upload_size) {
            const uint32_t pitch = align(row_bytes, 256u);
            const vk::DeviceSize start = align(staging_buffer.used_so_far, static_cast<vk::DeviceSize>(512));
            const vk::DeviceSize padded = static_cast<vk::DeviceSize>(pitch) * rows;
            if (start + padded <= staging_buffer.buffer.size) {
                staging_buffer.used_so_far = start;
                uint8_t *dst = static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + start;
                const uint8_t *src = static_cast<const uint8_t *>(text_data);
                for (uint32_t r = 0; r < rows; r++)
                    memcpy(dst + static_cast<size_t>(r) * pitch, src + static_cast<size_t>(r) * row_bytes, row_bytes);
                upload_size = padded;
                vitox_row_length = pitch / unit * unit_w;
                vitox_padded = true;
            }
        }
    }
    if (!vitox_padded) {
    if (staging_buffer.used_so_far + upload_size > staging_buffer.buffer.size) {
        LOG_ERROR("Staging buffer size left ({}) is too small for texture size {}!", staging_buffer.buffer.size - staging_buffer.used_so_far, upload_size);
        return;
    }

    memcpy(static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far, text_data, upload_size);
    }
    if (::vitox_texdiag_mode == 11 || (::vitox_texdiag_mode == 16 && ::vitox_cur_streamed)) // Vitox 0.2.0.17/0.2.0.27 DIAGNOSTIC: flat constant (mode 16: streamed textures only)
        memset(static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far, 0x80, upload_size);
    if (::vitox_lbp_compat && !::vitox_lbp_compat_off && (::vitox_cur_basefmt & 0xFF000000u) == 0x0C000000u && upload_size == 256u * 256u * 4u) {
        // Vitox 0.3.1.9 WORKAROUND (LittleBigPlanet PS Vita): the game draws its materials through a virtual-texture page table
        // (256x256 U8U8U8U8: tile column, tile row, 0xFF, 0xFF per resident page) and only ever marks the sticker pages
        // resident here, so every other material - the paper backdrop - read "not resident" and drew black (the request
        // path that should stream them is not understood yet). Empty entries are filled with a resident entry that points
        // outside the atlas, which shows the plain material without a sticker. Only applied when every filled entry looks
        // like a page entry, so other 256x256 RGBA textures are left alone.
        uint32_t *vitox_t = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far);
        bool vitox_table = true;
        uint32_t vitox_filled = 0;
        for (uint32_t i = 0; i < 256u * 256u && vitox_table; ++i) {
            const uint32_t v = vitox_t[i];
            if (!v)
                continue;
            // guest order is B G R A (column, row, 0xFF, 0xFF); the upload may already be swizzled to R G B A
            const uint32_t b0 = v & 0xFFu, b1 = (v >> 8) & 0xFFu, b2 = (v >> 16) & 0xFFu, b3 = v >> 24;
            vitox_table = b3 == 0xFFu && b1 < 16u && ((b2 == 0xFFu && b0 < 16u) || (b0 == 0xFFu && b2 < 16u));
            ++vitox_filled;
        }
        if (vitox_table && vitox_filled) {
            for (uint32_t i = 0; i < 256u * 256u; ++i)
                if (!vitox_t[i])
                    vitox_t[i] = 0xFFFF00FFu; // bytes FF 00 FF FF (the same in both channel orders)
            static int vitox_logged = 0;
            if (vitox_logged < 4 && ++vitox_logged)
                LOG_INFO("Vitox 0.3.1.9 LBP page table: {} resident entries, the empty ones filled", vitox_filled);
        }
    }
    if (::vitox_texdiag_mode >= 18 && ::vitox_texdiag_mode <= 21) { // Vitox 0.2.0.30 DIAGNOSTIC: paint one texture class magenta
        const uint32_t vitox_of = ::vitox_cur_basefmt & 0xFF000000u;
        const bool vitox_bc = vitox_of >= 0x85000000u && vitox_of <= 0x8B000000u;
        const bool vitox_pvr = vitox_of >= 0x80000000u && vitox_of <= 0x83000000u;
        const bool vitox_hit = ::vitox_texdiag_mode == 18 ? ::vitox_cur_streamed
            : ::vitox_texdiag_mode == 19 ? (vitox_bc && !::vitox_cur_streamed)
            : ::vitox_texdiag_mode == 20 ? vitox_pvr
                                         : (!vitox_bc && !vitox_pvr);
        if (vitox_hit) {
            uint8_t *vitox_dst = static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far;
            const uint32_t vitox_uf = static_cast<uint32_t>(base_format) & 0xFF000000u;
            static const uint8_t vitox_bc1[8] = { 0x1F, 0xF8, 0x1F, 0xF8, 0, 0, 0, 0 };
            static const uint8_t vitox_bc2[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0xF8, 0x1F, 0xF8, 0, 0, 0, 0 };
            static const uint8_t vitox_bc3[16] = { 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0x1F, 0xF8, 0x1F, 0xF8, 0, 0, 0, 0 };
            static const uint8_t vitox_rgba[4] = { 0xFF, 0x00, 0xFF, 0xFF };
            const uint8_t *vitox_pat = nullptr;
            size_t vitox_n = 0;
            if (vitox_uf == 0x85000000u) { vitox_pat = vitox_bc1; vitox_n = 8; }
            else if (vitox_uf == 0x86000000u) { vitox_pat = vitox_bc2; vitox_n = 16; }
            else if (vitox_uf == 0x87000000u) { vitox_pat = vitox_bc3; vitox_n = 16; }
            else if (vitox_uf == 0x0C000000u) { vitox_pat = vitox_rgba; vitox_n = 4; }
            if (vitox_pat) {
                for (size_t i = 0; i + vitox_n <= upload_size; i += vitox_n)
                    memcpy(vitox_dst + i, vitox_pat, vitox_n);
            } else
                memset(vitox_dst, 0xFF, upload_size);
        }
    }
]=]
[=[        .bufferRowLength = pixels_per_stride,
]=]
[=[        .bufferRowLength = vitox_row_length, // Vitox 0.2.0.13 (mode 9)
]=]
[=[    if (renderer::texture::convert_base_texture_format_to_base_color_format(base_format, format_target_of_texture)) {
]=]
[=[    // Vitox 0.2.0.16 DIAGNOSTIC mode 10: never serve a texture from the surface cache (always guest memory)
    const bool vitox_skip_surface = ::vitox_texdiag_mode == 10 || (::vitox_texdiag_mode == 12 && gxm::get_width(texture) * gxm::get_height(texture) <= 32768u); // Vitox 0.2.0.18: mode 12 = small textures from memory only
    if (!vitox_skip_surface && renderer::texture::convert_base_texture_format_to_base_color_format(base_format, format_target_of_texture)) {
]=]
[=[    if (!lookup_result.has_value() && is_depth_stencil_compatible_format(base_format, is_depth_surface)) {
]=]
[=[    if (!vitox_skip_surface && !lookup_result.has_value() && is_depth_stencil_compatible_format(base_format, is_depth_surface)) {
]=]
[=[    if (gxm::is_bcn_format(base_format) && !support_dxt)
]=]
[=[    if (gxm::is_bcn_format(base_format) && (!support_dxt || ::vitox_texdiag_mode == 13 || ::vitox_texdiag_mode == 14)) // Vitox 0.2.0.23: modes 13/14 decode BC on the CPU
]=]
)
vitox_substitute(vita3k/renderer/src/vulkan/gxm_to_vulkan.cpp m9a6_gxm_to_vulkan.cpp # upstream-sync: fans keep eTriangleFan (draw() turns expanded fans into lists itself)
[=[    case SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4:
        return vk::Format::eR4G4B4A4UnormPack16;
]=]
[=[    case SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4:
        // Vitox 0.1.1.3 (Killzone Mercenary): Dozen on the Xbox GPU cannot render to R4G4B4A4 (vkCreateImage with
        // COLOR_ATTACHMENT -> ErrorOutOfDeviceMemory), so 4444 colour surfaces are stored as RGBA8 (as upstream does for
        // U8U8U8); their CPU write-back is skipped (format_support_surface_sync, m6c_surface_cache.cpp)
        return vk::Format::eR8G8B8A8Unorm;
]=]
[=[#include <util/log.h>
]=]
[=[#include <util/log.h>

// Vitox M9A.6 compat (see core-build/CMakeLists.txt): set by VKTextureCache::init when the device lacks A2R10G10B10
bool vitox_a2rgb10_fallback = false;
]=]
[=[        return vk::Format::eA2R10G10B10UnormPack32;
]=]
[=[        return vitox_a2rgb10_fallback ? vk::Format::eA2B10G10R10UnormPack32 : vk::Format::eA2R10G10B10UnormPack32; // Vitox M9A.6 compat
]=]
[=[#include "../texture/astc_formats.inc"]=]
"#include \"${VITA3K}/vita3k/renderer/src/texture/astc_formats.inc\" // Vitox: patched copy lives elsewhere")
vitox_substitute(vita3k/renderer/src/texture/cache.cpp m9a6_texture_cache.cpp
[=[#include <xxhash.h>
]=]
[=[#include <xxhash.h>
// Vitox 0.2.0.42 PERF DIAGNOSTIC: render-thread time per category, logged every 5 s by vitox_prof_report()
#include <atomic>
#include <chrono>
struct VitoxProfSlot { std::atomic<uint64_t> ns{ 0 }, n{ 0 }, bytes{ 0 }; };
VitoxProfSlot vitox_prof[9]; // 0 draw, 1 texture bind, 2 texture hash, 3 texture upload, 4 pipeline, 5 descriptors, 6 vertex streams, 7 drawIndexed, 8 index upload
struct VitoxProfScope {
    int s;
    uint64_t b;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    ~VitoxProfScope() {
        vitox_prof[s].ns += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        vitox_prof[s].n++;
        vitox_prof[s].bytes += b;
    }
};
void vitox_prof_add_draw(uint64_t ns) {
    vitox_prof[0].ns += ns;
    vitox_prof[0].n++;
}
void vitox_prof_add(int slot, uint64_t ns) {
    vitox_prof[slot].ns += ns;
    vitox_prof[slot].n++;
}
void vitox_prof_report() {
    static auto next = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto now = std::chrono::steady_clock::now();
    if (now < next)
        return;
    next = now + std::chrono::seconds(5);
    static const char *names[9] = { "draw", "tex bind", "tex hash", "tex upload", "pipeline", "descriptors", "vertex streams", "drawIndexed", "indices" };
    std::string r;
    for (int i = 0; i < 9; i++)
        r += fmt::format(" | {} {:.0f}ms/{} {:.1f}MB", names[i], vitox_prof[i].ns.exchange(0) / 1e6, vitox_prof[i].n.exchange(0), vitox_prof[i].bytes.exchange(0) / 1048576.0);
    LOG_INFO("Vitox renderprof 5s{}", r);
}
]=]
[=[uint64_t hash_texture_data(const SceGxmTexture &texture, uint32_t texture_size, const MemState &mem) {
]=]
[=[uint64_t hash_texture_data(const SceGxmTexture &texture, uint32_t texture_size, const MemState &mem) {
    VitoxProfScope vitox_ps{ 2, texture_size }; // Vitox 0.2.0.42 PERF
]=]
[=[void TextureCache::cache_and_bind_texture(const SceGxmTexture &gxm_texture, MemState &mem) {
    R_PROFILE(__func__);
]=]
[=[void TextureCache::cache_and_bind_texture(const SceGxmTexture &gxm_texture, MemState &mem) {
    R_PROFILE(__func__);
    VitoxProfScope vitox_ps{ 1, 0 }; // Vitox 0.2.0.42 PERF
]=]
[=[            upload_texture(gxm_texture, mem);
]=]
[=[            { VitoxProfScope vitox_ps{ 3, 0 }; // Vitox 0.2.0.42 PERF
            const auto vitox_up0 = std::chrono::steady_clock::now(); // 0.2.0.75 DIAGNOSTIC: which uploads are slow
            upload_texture(gxm_texture, mem);
            const double vitox_up_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - vitox_up0).count();
            static int vitox_up_logged = 0;
            if (vitox_up_ms > 3.0 && vitox_up_logged < 400 && ++vitox_up_logged)
                LOG_INFO("Vitox slowupload {:.1f} ms a{:08X} {}x{} f{:X} type {:X} mips {}", vitox_up_ms, gxm_texture.data_addr << 2, gxm::get_width(gxm_texture), gxm::get_height(gxm_texture),
                    static_cast<uint32_t>(gxm::get_format(gxm_texture)), static_cast<uint32_t>(gxm_texture.texture_type()), gxm_texture.true_mip_count());
            }
]=]
[=[#include <util/log.h>
]=]
[=[#include <util/log.h>

extern bool vitox_a2rgb10_fallback; // Vitox M9A.6 compat, defined in m9a6_gxm_to_vulkan.cpp
// Vitox 0.2.0.2 DIAGNOSTIC (Killzone Mercenary texture corruption): set per session by the launcher from homebrewitox-texdiag.txt
// 0 = upstream; 1 = re-upload a cached texture on every bind; 2 = change detection hashes all mips (not only the first)
int vitox_texdiag_mode = 0;
bool vitox_cur_streamed = false; // Vitox 0.2.0.27: the texture being uploaded starts at level lod_min > 0
uint32_t vitox_cur_basefmt = 0; // Vitox 0.2.0.30: guest base format of the texture being uploaded
extern "C" bool vitox_lbp_compat = false; // Vitox 0.3.1.9 (see the upload workaround in texture.cpp)
extern "C" bool vitox_lbp_compat_off = false; // Vitox 0.3.2.8: texdiag 38 (C linkage: set from the extern "C" launcher)
// Vitox 0.2.0.3 DIAGNOSTIC mode 3: every newly uploaded texture's first mip is appended once to vitox_texdump_path:
// "VTXD" v1, 16 B SceGxmTexture, u32 base_format, upload_format, width, height, pixels_per_stride, memory_height, bpp,
// raw_size, out_size, then the raw guest bytes (first mip) and the converted bytes handed to upload_texture_impl
#include <cstdio>
#include <set>
#include <string>
std::string vitox_texdump_path;
// Vitox 0.2.0.5/0.2.0.24 (Killzone Mercenary corrupted textures): lod_min (lod_min0 | lod_min1 << 2) is the first mip
// level the game has loaded. It streams its textures: the levels above lod_min hold other data until they arrive, then
// lod_min is lowered. Upstream only clamped the sampler (not honoured here: level 0 garbage was sampled, different every
// run). Textures now start at level lod_min (0.2.0.5 wrongly read lod_min as 2.2 fixed point: gameplay textures whose
// level 1 was not loaded yet stayed garbage). Mode 4 = upstream, for comparison.
// Vitox 0.2.0.64: lod_min is (lod_min0 << 2) | lod_min1 - lod_min1 holds the LOW two bits (as in the Vita3K+ fork, nckstwrt,
// commit 98d04579 "LOD Fixes"). Upstream and 0.2.0.24 read it the other way round, so Killzone's partly streamed
// textures (true lod_min 1: everything but the top level is resident) were shown from level 4, at 1/16 resolution, for
// the ~10 s until the top level arrived ("textures take a while to load"). Checked on the console with a mip-chain
// consistency test (0.2.0.63 "Vitox texlev"): level 0 unrelated to level 1, levels 1.. consistent.
uint32_t vitox_lod_min_levels(const SceGxmTexture &t) { return static_cast<uint32_t>((t.lod_min0 << 2) | t.lod_min1); }
uint32_t vitox_lod_skip_levels(const SceGxmTexture &t) {
    if (vitox_texdiag_mode == 4 || vitox_lod_min_levels(t) == 0 || t.mip_count == 0xF)
        return 0;
    const SceGxmTextureType type = t.texture_type();
    if (type == SCE_GXM_TEXTURE_CUBE || type == SCE_GXM_TEXTURE_CUBE_ARBITRARY || type == SCE_GXM_TEXTURE_LINEAR_STRIDED)
        return 0;
    const SceGxmTextureBaseFormat bf = gxm::get_base_format(gxm::get_format(t));
    if (gxm::bits_per_pixel(bf) < 8 && !gxm::is_block_compressed_format(bf))
        return 0; // P4: no byte-sized texel, keep upstream
    const uint32_t mips = renderer::texture::get_upload_mip(static_cast<uint16_t>(t.true_mip_count()), static_cast<uint16_t>(gxm::get_width(t)), static_cast<uint16_t>(gxm::get_height(t)));
    if (mips <= 1)
        return 0;
    return std::min<uint32_t>(vitox_lod_min_levels(t), mips - 1);
}
// byte offset of level `skip` (and that level's size), with the layout rules of TextureCache::upload_texture
uint32_t vitox_lod_skip_offset(const SceGxmTexture &t, uint32_t skip, uint32_t *level_size) {
    const SceGxmTextureBaseFormat bf = gxm::get_base_format(gxm::get_format(t));
    const uint32_t bpp = gxm::bits_per_pixel(bf);
    const auto [bw, bh] = gxm::get_block_size(bf);
    const uint32_t block_size = (bw * bh * bpp) / 8;
    const uint32_t block_shift = std::bit_width(bw * bh) - 1;
    uint32_t aw = bw, ah = bh;
    const SceGxmTextureType type = t.texture_type();
    if (type == SCE_GXM_TEXTURE_LINEAR)
        aw = std::max(aw, 8U);
    else if (type == SCE_GXM_TEXTURE_TILED) {
        aw = std::max(aw, 32U);
        ah = std::max(ah, 32U);
    }
    uint32_t lw = next_power_of_two(gxm::get_width(t)), lh = next_power_of_two(gxm::get_height(t));
    uint32_t off = 0;
    for (uint32_t m = 0; m < skip; m++) {
        off += ((align(lw, aw) * align(lh, ah)) >> block_shift) * block_size;
        lw = std::max(lw / 2, 1U);
        lh = std::max(lh / 2, 1U);
    }
    if (level_size)
        *level_size = ((align(lw, aw) * align(lh, ah)) >> block_shift) * block_size;
    // Vitox 0.2.0.26: data_addr is a virtual level 0 (texdump mip-chain check: level-0-based offset consistent 352x,
    // offset 0 only 90x; the resident tails from 64x64 down are packed 5488 B apart). Mode 15 = offset 0 (0.2.0.25).
    return vitox_texdiag_mode == 15 ? 0 : off;
}
// Vitox 0.2.0.26: bytes of the whole mip chain from level `skip` on. Change detection hashes all of it: Killzone keeps
// moving its streamed textures inside the pool, and lower levels caught mid-move stayed garbage because only the first
// level was hashed.
uint32_t vitox_chain_size(const SceGxmTexture &t, uint32_t skip) {
    const SceGxmTextureType type = t.texture_type();
    if (t.mip_count == 0xF || type == SCE_GXM_TEXTURE_CUBE || type == SCE_GXM_TEXTURE_CUBE_ARBITRARY || type == SCE_GXM_TEXTURE_LINEAR_STRIDED)
        return 0;
    const SceGxmTextureBaseFormat bf = gxm::get_base_format(gxm::get_format(t));
    if (gxm::bits_per_pixel(bf) < 8 && !gxm::is_block_compressed_format(bf))
        return 0;
    const uint32_t mips = renderer::texture::get_upload_mip(static_cast<uint16_t>(t.true_mip_count()), static_cast<uint16_t>(gxm::get_width(t)), static_cast<uint16_t>(gxm::get_height(t)));
    uint32_t total = 0;
    for (uint32_t m = skip; m < mips; m++) {
        uint32_t sz = 0;
        vitox_lod_skip_offset(t, m, &sz);
        total += sz;
    }
    return total;
}
static SceGxmTexture vitox_hash_view(const SceGxmTexture &t) {
    SceGxmTexture v = t;
    if (const uint32_t s = vitox_lod_skip_levels(t))
        v.data_addr += vitox_lod_skip_offset(t, s, nullptr) >> 2;
    return v;
}
static void vitox_texdump(const SceGxmTexture &t, uint32_t base_format, uint32_t upload_format, uint32_t w, uint32_t h, uint32_t stride,
    uint32_t mem_h, uint32_t bpp, const void *raw, uint32_t raw_size, const void *out, uint32_t out_size) {
    static std::set<uint64_t> seen;
    static uint64_t written = 0;
    static FILE *f = nullptr;
    static std::string opened;
    if (vitox_texdump_path.empty() || written > (200ull << 20) || seen.size() > 4000)
        return;
    if (opened != vitox_texdump_path) {
        if (f)
            fclose(f);
        f = fopen(vitox_texdump_path.c_str(), "wb");
        opened = vitox_texdump_path;
        seen.clear();
        written = 0;
    }
    if (!f)
        return;
    // 0.2.0.6: re-uploads too (key includes lod_min and a sample of the converted bytes)
    uint64_t vitox_sample = 1469598103934665603ull;
    for (uint32_t i = 0; i < out_size && i < 8192; i += 7)
        vitox_sample = (vitox_sample ^ static_cast<const uint8_t *>(out)[i]) * 1099511628211ull;
    const uint64_t key = (static_cast<uint64_t>(t.data_addr) << 32) ^ (static_cast<uint64_t>(base_format) << 8) ^ (w << 20) ^ h ^ (static_cast<uint64_t>(t.lod_min1) << 30) ^ vitox_sample;
    if (!seen.insert(key).second)
        return;
    const uint32_t hdr[10] = { 0x44585456u, 1u, base_format, upload_format, w, h, stride, mem_h, bpp, raw_size };
    fwrite(hdr, 4, 2, f);
    fwrite(&t, 1, 16, f);
    fwrite(hdr + 2, 4, 8, f);
    fwrite(&out_size, 4, 1, f);
    fwrite(raw, 1, raw_size, f);
    fwrite(out, 1, out_size, f);
    fflush(f);
    written += 60 + raw_size + out_size;
}
]=]
[=[        info->texture_size = gxm::texture_size_first_mip(gxm_texture);
]=]
[=[        info->texture_size = gxm::texture_size_first_mip(gxm_texture);
        if (vitox_texdiag_mode == 2 && gxm_texture.true_mip_count() > 1)
            info->texture_size += info->texture_size / 2; // Vitox 0.2.0.2 DIAGNOSTIC: cover the mip chain too (upper bound)
        if (const uint32_t vitox_s = vitox_lod_skip_levels(gxm_texture)) // Vitox 0.2.0.5: hash the first loaded level
            vitox_lod_skip_offset(gxm_texture, vitox_s, &info->texture_size);
        if (const uint32_t vitox_chain = vitox_chain_size(gxm_texture, vitox_lod_skip_levels(gxm_texture))) // 0.2.0.26: + all lower levels
            info->texture_size = std::max(info->texture_size, vitox_chain);
]=]
[=[            upload = previous_hash != info->hash;
]=]
[=[            upload = previous_hash != info->hash || vitox_texdiag_mode == 1; // Vitox 0.2.0.2 DIAGNOSTIC mode 1: always re-upload
]=]
[=[        if (info->use_hash && info->hashed_generation == hash_generation) {]=]
[=[        if (info->use_hash && info->hashed_generation == hash_generation && vitox_texdiag_mode != 37 && vitox_texdiag_mode != 1) { // Vitox 0.3.2.9 DIAGNOSTIC: 37/1 re-hash on every bind]=]
[=[        case SCE_GXM_TEXTURE_BASE_FORMAT_U2F10F10F10:
            if (is_vulkan && support_a2rgb10) {]=]
[=[        case SCE_GXM_TEXTURE_BASE_FORMAT_U2U10U10U10:
            // Vitox M9A.6 compat: the image is A2B10G10R10, so exchange the bit fields 0-9 and 20-29 of each texel
            if (!is_vulkan || !vitox_a2rgb10_fallback)
                break;
            texture_data_decompressed.resize(pixels_per_stride * memory_height * 4);
            {
                const uint32_t *vitox_src = static_cast<const uint32_t *>(pixels);
                uint32_t *vitox_dst = reinterpret_cast<uint32_t *>(texture_data_decompressed.data());
                for (size_t i = 0; i < static_cast<size_t>(pixels_per_stride) * memory_height; i++) {
                    const uint32_t t = vitox_src[i];
                    vitox_dst[i] = (t & 0xC00FFC00u) | ((t & 0x3FFu) << 20) | ((t >> 20) & 0x3FFu);
                }
            }
            pixels = texture_data_decompressed.data();
            break;
        case SCE_GXM_TEXTURE_BASE_FORMAT_U2F10F10F10:
            if (is_vulkan && support_a2rgb10) {]=]
[=[                info->hash = hash_texture_data(gxm_texture, info->texture_size, mem) ^ 1;
]=]
[=[                info->hash = hash_texture_data(vitox_hash_view(gxm_texture), info->texture_size, mem) ^ 1; // Vitox 0.2.0.5
]=]
[=[static constexpr TextureGxmDataRepr default_texture_mask = {
    0x981E0000,
    0xFFFFFFFF,
    0xFFFFFFFC,
    0xF3FFFFFF
};]=]
[=[static constexpr TextureGxmDataRepr default_texture_mask = {
    0x981E0000,
    0xFFFFFFFF,
    0xFFFFFFFF, // Vitox 0.2.0.24: keep lod_min0 too
    0xFFFFFFFF // Vitox 0.2.0.5: keep lod_min in the key, the image starts at that level
};]=]
[=[            decompress_compressed_texture(base_format, texture_data_decompressed.data(), pixels, pixels_per_stride, memory_height);
            bytes_per_pixel = 4;
            bpp = 32;
            upload_format = SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8;
]=]
[=[            {
                // Vitox 0.2.0.76 (a runner game dropped from 60 to ~30 FPS in bursts): the game keeps rewriting one 1024x1024
                // PVRTC texture, and every rewrite cost a 45 ms software decode on the render thread. Decoded images of large
                // PVRTC levels are kept (keyed by a hash of the compressed bytes), so contents that come back are not decoded
                // again. Up to 16 images / 64 MB, least recently used first out.
                struct VitoxPvrtEntry {
                    uint64_t key = 0, used = 0;
                    std::vector<uint8_t> px;
                };
                static std::vector<VitoxPvrtEntry> vitox_pc;
                static uint64_t vitox_pc_tick = 0, vitox_pc_hits = 0, vitox_pc_misses = 0;
                const size_t vitox_out = static_cast<size_t>(pixels_per_stride) * memory_height * 4;
                const bool vitox_big = static_cast<uint64_t>(pixels_per_stride) * memory_height >= 256u * 256u;
                VitoxPvrtEntry *vitox_hit = nullptr;
                uint64_t vitox_key = 0;
                if (vitox_big) {
                    const size_t vitox_src = std::max<size_t>(static_cast<size_t>(pixels_per_stride) * memory_height * gxm::bits_per_pixel(base_format) / 8, 32);
                    vitox_key = XXH3_64bits(pixels, vitox_src) ^ (static_cast<uint64_t>(base_format) << 1) ^ (static_cast<uint64_t>(pixels_per_stride) << 40) ^ (static_cast<uint64_t>(memory_height) << 52);
                    for (VitoxPvrtEntry &e : vitox_pc)
                        if (e.key == vitox_key && e.px.size() == vitox_out)
                            vitox_hit = &e;
                }
                if (vitox_hit) {
                    memcpy(texture_data_decompressed.data(), vitox_hit->px.data(), vitox_out);
                    vitox_hit->used = ++vitox_pc_tick;
                    ++vitox_pc_hits;
                } else {
                    decompress_compressed_texture(base_format, texture_data_decompressed.data(), pixels, pixels_per_stride, memory_height);
                    if (vitox_big) {
                        ++vitox_pc_misses;
                        size_t vitox_total = vitox_out;
                        for (const VitoxPvrtEntry &e : vitox_pc)
                            vitox_total += e.px.size();
                        while (!vitox_pc.empty() && (vitox_pc.size() >= 16 || vitox_total > (64u << 20))) {
                            size_t vitox_old = 0;
                            for (size_t i = 1; i < vitox_pc.size(); i++)
                                if (vitox_pc[i].used < vitox_pc[vitox_old].used)
                                    vitox_old = i;
                            vitox_total -= vitox_pc[vitox_old].px.size();
                            vitox_pc.erase(vitox_pc.begin() + vitox_old);
                        }
                        VitoxPvrtEntry e;
                        e.key = vitox_key;
                        e.used = ++vitox_pc_tick;
                        e.px.assign(texture_data_decompressed.data(), texture_data_decompressed.data() + vitox_out);
                        vitox_pc.push_back(std::move(e));
                    }
                }
                if (vitox_big && vitox_texdiag_mode == 25 && (vitox_pc_hits + vitox_pc_misses) % 16 == 0)
                    LOG_INFO("Vitox pvrtcache: hits {} misses {} entries {}", vitox_pc_hits, vitox_pc_misses, vitox_pc.size());
            }
            if (vitox_texdiag_mode == 6) // Vitox 0.2.0.8 DIAGNOSTIC: PVRTC textures as flat neutral grey
                std::fill(reinterpret_cast<uint32_t *>(texture_data_decompressed.data()), reinterpret_cast<uint32_t *>(texture_data_decompressed.data()) + texture_data_decompressed.size() / 4, 0xFF808080u);
            bytes_per_pixel = 4;
            bpp = 32;
            upload_format = SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8;
]=]
[=[        // only hash the first mips, assume no game would modify other mips (and faces) without modifying the first one
]=]
[=[        { // Vitox 0.2.0.11 DIAGNOSTIC: texture cache churn (new entries / evictions)
            static uint64_t vitox_created = 0, vitox_evicted_seen = 0;
            ++vitox_created;
            if (texture_lookup.size() >= TextureCacheSize)
                ++vitox_evicted_seen;
            if (vitox_created % 500 == 0)
                LOG_INFO("Vitox texcache: {} entries created, {} while full (cache size {})", vitox_created, vitox_evicted_seen, TextureCacheSize);
            if (vitox_texdiag_mode == 25 && gxm_texture.data_addr && gxm_texture.mip_count != 0xF && gxm_texture.mip_count > 5 && gxm::get_width(gxm_texture) >= 128) {
                // Vitox 0.2.0.62 DIAGNOSTIC: identity of a streamed texture = hash of the start of its level 4 (present both in
                // the 1/16 stub, lod_min 4, and in the full version, lod_min 0), to time the stub -> full switch
                uint32_t vitox_l4 = 0;
                const uint32_t vitox_off = vitox_lod_skip_offset(gxm_texture, 4, &vitox_l4);
                const Ptr<const uint8_t> vitox_p((gxm_texture.data_addr << 2) + vitox_off);
                LOG_INFO("Vitox texid a{:08X} {}x{} f{:X} m{} l{} k{:016X}", gxm_texture.data_addr << 2, gxm::get_width(gxm_texture), gxm::get_height(gxm_texture),
                    static_cast<uint32_t>(gxm::get_base_format(gxm::get_format(gxm_texture))), static_cast<uint32_t>(gxm_texture.mip_count),
                    vitox_lod_min_levels(gxm_texture), hash_data(vitox_p.get(mem), std::min<uint32_t>(vitox_l4, 256)));
            }
            if (vitox_texdiag_mode == 25 && gxm_texture.data_addr && gxm_texture.mip_count != 0xF && gxm_texture.mip_count > 5 && (gxm_texture.lod_min0 | gxm_texture.lod_min1)
                && gxm::get_width(gxm_texture) == gxm::get_height(gxm_texture) && gxm::get_width(gxm_texture) >= 128 && (static_cast<uint32_t>(gxm_texture.texture_type()) >> 29) == 0) {
                // Vitox 0.2.0.63 DIAGNOSTIC: which mip levels of a streamed (lod_min != 0) swizzled DXT texture really hold its
                // data? For each level pair (i, i+1): mean difference between the average endpoint colour of a level i+1 block
                // and of its four level i blocks (Morton order: blocks 4j..4j+3). Small = both levels belong to this texture.
                static uint32_t vitox_n = 0;
                const uint32_t vitox_bf = static_cast<uint32_t>(gxm::get_base_format(gxm::get_format(gxm_texture)));
                const uint32_t vitox_bs = vitox_bf == 0x85000000 ? 8 : (vitox_bf == 0x86000000 || vitox_bf == 0x87000000) ? 16 : 0;
                if (vitox_bs && vitox_n++ < 400) {
                    const auto vitox_col = [&](const uint8_t *b, int *rgb) {
                        const uint8_t *c = b + (vitox_bs - 8);
                        const uint32_t c0 = c[0] | (c[1] << 8), c1 = c[2] | (c[3] << 8);
                        rgb[0] = (((c0 >> 11) & 31) + ((c1 >> 11) & 31)) * 4;
                        rgb[1] = (((c0 >> 5) & 63) + ((c1 >> 5) & 63)) * 2;
                        rgb[2] = ((c0 & 31) + (c1 & 31)) * 4;
                    };
                    std::string vitox_r;
                    const uint32_t vitox_w = gxm::get_width(gxm_texture);
                    for (uint32_t vitox_i = 0; (vitox_w >> (vitox_i + 1)) >= 8 && vitox_i < 7; vitox_i++) {
                        uint32_t vitox_sa = 0, vitox_sb = 0;
                        const uint32_t vitox_oa = vitox_lod_skip_offset(gxm_texture, vitox_i, &vitox_sa), vitox_ob = vitox_lod_skip_offset(gxm_texture, vitox_i + 1, &vitox_sb);
                        if (!is_valid_addr_range(mem, (gxm_texture.data_addr << 2) + vitox_oa, (gxm_texture.data_addr << 2) + vitox_ob + vitox_sb)) {
                            vitox_r += fmt::format(" {}:unmapped", vitox_i);
                            continue;
                        }
                        const uint8_t *vitox_a = Ptr<const uint8_t>((gxm_texture.data_addr << 2) + vitox_oa).get(mem);
                        const uint8_t *vitox_b = Ptr<const uint8_t>((gxm_texture.data_addr << 2) + vitox_ob).get(mem);
                        const uint32_t vitox_blocks = vitox_sb / vitox_bs;
                        uint64_t vitox_d = 0;
                        for (uint32_t vitox_j = 0; vitox_j < vitox_blocks; vitox_j++) {
                            int vitox_p[3] = { 0, 0, 0 }, vitox_c[3], vitox_q[3];
                            for (uint32_t vitox_k = 0; vitox_k < 4; vitox_k++) {
                                vitox_col(vitox_a + (vitox_j * 4 + vitox_k) * vitox_bs, vitox_c);
                                for (int vitox_x = 0; vitox_x < 3; vitox_x++)
                                    vitox_p[vitox_x] += vitox_c[vitox_x];
                            }
                            vitox_col(vitox_b + vitox_j * vitox_bs, vitox_q);
                            for (int vitox_x = 0; vitox_x < 3; vitox_x++)
                                vitox_d += std::abs(vitox_p[vitox_x] / 4 - vitox_q[vitox_x]);
                        }
                        vitox_r += fmt::format(" {}:{}", vitox_i, vitox_blocks ? vitox_d / (vitox_blocks * 3) : 0);
                    }
                    LOG_INFO("Vitox texlev a{:08X} {}x{} f{:X} m{} lod0={} lod1={} |{}", gxm_texture.data_addr << 2, vitox_w, vitox_w, vitox_bf, static_cast<uint32_t>(gxm_texture.mip_count),
                        static_cast<uint32_t>(gxm_texture.lod_min0), static_cast<uint32_t>(gxm_texture.lod_min1), vitox_r);
                }
            }
            if (vitox_created % 50 == 0 && vitox_created <= 20000) // 0.2.0.21: what is being created
                LOG_INFO("Vitox texnew #{}: addr 0x{:08X} fmt 0x{:X} type {} {}x{} mipf {} lodmin {} gamma {} swz {}", vitox_created, gxm_texture.data_addr << 2,
                    static_cast<uint32_t>(gxm::get_base_format(gxm::get_format(gxm_texture))), static_cast<uint32_t>(gxm_texture.texture_type()) >> 29,
                    gxm::get_width(gxm_texture), gxm::get_height(gxm_texture), static_cast<uint32_t>(gxm_texture.mip_count),
                    vitox_lod_min_levels(gxm_texture), static_cast<uint32_t>(gxm_texture.gamma_mode), static_cast<uint32_t>(gxm_texture.swizzle_format));
        }
        // only hash the first mips, assume no game would modify other mips (and faces) without modifying the first one
]=]
[=[    if (gxm_texture.data_addr == 0) {
        upload = false;
    }
]=]
[=[    if (gxm_texture.data_addr == 0 && !configure) { // Vitox 0.2.0.15: a NEW image is always written (zeros when there is no data)
        upload = false;
    }
]=]
[=[    if (!texture_data) {
        return;
    }
]=]
[=[    // Vitox 0.2.0.15 (Killzone Mercenary random wrong textures): a texture without data (address 0) used to leave its new
    // image unwritten, so the GPU sampled leftover memory (other textures' old data, different every run). Upload zeros.
    static std::vector<uint8_t> vitox_zero_data;
    if (!texture_data) {
        const bool vitox_cube = gxm_texture.texture_type() == SCE_GXM_TEXTURE_CUBE || gxm_texture.texture_type() == SCE_GXM_TEXTURE_CUBE_ARBITRARY;
        const size_t vitox_need = static_cast<size_t>(gxm::texture_size_first_mip(gxm_texture)) * 2 * (vitox_cube ? 6 : 1) + 65536;
        if (vitox_zero_data.size() < vitox_need)
            vitox_zero_data.assign(vitox_need, 0);
        texture_data = vitox_zero_data.data();
        static uint32_t vitox_zero_logs = 0;
        if (vitox_zero_logs++ < 20)
            LOG_INFO("Vitox texcache: texture without data uploaded as zeros (format {}, {} x {})", fmt::underlying(base_format), width, height);
    }
]=]
[=[    const uint32_t org_layout_width = layout_width;
]=]
[=[    // Vitox 0.2.0.5: start at the first level the game loaded (see vitox_lod_skip_levels)
    vitox_cur_streamed = vitox_lod_skip_levels(gxm_texture) > 0;
    vitox_cur_basefmt = static_cast<uint32_t>(gxm::get_base_format(gxm::get_format(gxm_texture)));
    if (const uint32_t vitox_skip = vitox_lod_skip_levels(gxm_texture)) {
        texture_data += vitox_lod_skip_offset(gxm_texture, vitox_skip, nullptr);
        width = std::max(width >> vitox_skip, 1U);
        height = std::max(height >> vitox_skip, 1U);
        layout_width = std::max(layout_width >> vitox_skip, 1U);
        layout_height = std::max(layout_height >> vitox_skip, 1U);
        total_mip -= vitox_skip;
    }
    const uint32_t org_layout_width = layout_width;
]=])
# ---- M7B.6 DIAGNOSTIC (read-only, VITOX_UWP): scene setup (context.cpp) and the guest draw inputs (vulkan/scene.cpp) ----
vitox_substitute(vita3k/renderer/src/vulkan/context.cpp m7b6_context.cpp
[=[        const float initial_mask = context.record.depth_stencil_surface.mask ? 1.0f : 0.0f;]=]
[=[        const float initial_mask = (context.record.depth_stencil_surface.mask || ::vitox_texdiag_mode == 42) ? 1.0f : 0.0f; // Vitox 0.3.3.3 DIAGNOSTIC: 42 = mask accepts every pixel]=]
[=[#include <renderer/vulkan/types.h>
]=]
[=[#include <renderer/vulkan/types.h>
extern int vitox_texdiag_mode; // Vitox 0.3.3.3 DIAGNOSTIC (texdiag 42)
]=]
[=[        pending_submissions.push_back({ fence, ring_heads() });]=]
[=[        pending_submissions.push_back({ fence, ring_heads() });
    if (fence && ::vitox_texdiag_mode == 43) { // Vitox 0.3.3.4 DIAGNOSTIC: 43 = wait for the GPU after every submission (ring data never contended)
        while (wait_oldest_submission()) {
        }
    }]=]
[=[void VKContext::stop_recording(const SceGxmNotification &notif1, const SceGxmNotification &notif2, bool submit) {
]=]
[=[#ifdef VITOX_UWP
} // namespace renderer::vulkan
#include <vulkan/vulkan_format_traits.hpp> // vk::blockSize
extern "C" bool vitox_gpu_readback_game; // set per game by the launcher (option 3)
extern "C" bool vitox_gpu_readback_game = false;
namespace renderer::vulkan {
// Vitox 0.3.2.4 (option 3, EXPERIMENTAL, per game: vitox-games.txt gpu_readback=on): without memory mapping (Dozen has no
// bufferDeviceAddress) rendered pixels never reach guest memory, so a game that reads a render target back on the CPU
// (feedback buffers, luminance, picking) sees zeros or stale data. Upstream's OpenGL backend reads back every scene; this
// is the Vulkan equivalent, synchronous (it waits for the scene, so the guest's notification only follows the data):
// after each submitted scene its colour surface is copied to guest memory, nearest-sampled down from the resolution
// multiplier (IDs and packed values must not blend). Only formats whose image texels have the guest layout are copied.
static void vitox_gpu_readback(VKState &state, MemState &mem, SceGxmColorSurface &color) {
    if (!color.data)
        return;
    const SceGxmColorBaseFormat base = gxm::get_base_format(color.colorFormat);
    const uint32_t bpp = gxm::bits_per_pixel(base) / 8;
    const uint32_t gw = color.width, gh = color.height;
    if ((bpp != 4 && bpp != 2 && bpp != 8) || gw == 0 || gh == 0 || gw > 2048 || gh > 2048)
        return;
    const SurfaceRetrieveResult res = state.surface_cache.retrieve_color_surface_for_framebuffer(mem, &color);
    vkutil::Image *img = res.base_image;
    if (!img || !img->image || img->width < gw || img->height < gh || img->width > 8192 || img->height > 8192)
        return;
    if (vk::blockSize(img->format) != bpp) {
        static int vitox_skip_logs = 0;
        if (vitox_skip_logs < 8 && ++vitox_skip_logs)
            LOG_INFO("Vitox gpu readback: surface 0x{:08X} skipped (image texel {} B, guest {} B)", color.data.address(), vk::blockSize(img->format), bpp);
        return;
    }
    const uint32_t mul = std::max<uint32_t>(1, img->width / gw);
    const uint32_t iw = img->width, ih = img->height;
    vkutil::Buffer buf(static_cast<vk::DeviceSize>(iw) * ih * bpp);
    buf.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_mapped_alloc);
    vk::CommandBuffer cmd = vkutil::create_single_time_command(state.device, state.general_command_pool);
    const vk::BufferImageCopy region{ .bufferOffset = 0, .bufferRowLength = iw, .bufferImageHeight = ih, .imageSubresource = vkutil::color_subresource_layer,
        .imageOffset = { 0, 0, 0 }, .imageExtent = { iw, ih, 1 } };
    cmd.copyImageToBuffer(img->image, vk::ImageLayout::eGeneral, buf.buffer, region);
    {
        std::lock_guard<std::mutex> vitox_lock(state.queue_mutex); // upstream serialises queue submissions
        vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd); // waits for the scene
    }
    uint8_t *dst = static_cast<uint8_t *>(color.data.get(mem));
    const uint8_t *src = static_cast<const uint8_t *>(buf.mapped_data);
    const uint32_t guest_stride = color.strideInPixels * bpp;
    for (uint32_t y = 0; y < gh; y++) {
        uint8_t *d = dst + static_cast<size_t>(y) * guest_stride;
        const uint8_t *srow = src + static_cast<size_t>(std::min(y * mul, ih - 1)) * iw * bpp;
        if (mul == 1)
            memcpy(d, srow, static_cast<size_t>(gw) * bpp);
        else
            for (uint32_t x = 0; x < gw; x++)
                memcpy(d + static_cast<size_t>(x) * bpp, srow + static_cast<size_t>(std::min(x * mul, iw - 1)) * bpp, bpp);
    }
    static uint64_t vitox_count = 0;
    if (++vitox_count <= 8 || vitox_count % 3000 == 0)
        LOG_INFO("Vitox gpu readback #{}: surface 0x{:08X} {}x{} x{} fmt 0x{:X}", vitox_count, color.data.address(), gw, gh, mul, static_cast<uint32_t>(color.colorFormat));
}
#endif
void VKContext::stop_recording(const SceGxmNotification &notif1, const SceGxmNotification &notif2, bool submit) {
]=]
[=[    {
        std::lock_guard<std::mutex> lock(state.queue_mutex);
        state.general_queue.submit(submit_info, fence);
    }
    cmdbuffers_to_submit.clear();
]=]
[=[    {
        std::lock_guard<std::mutex> lock(state.queue_mutex);
        state.general_queue.submit(submit_info, fence);
    }
    cmdbuffers_to_submit.clear();
#ifdef VITOX_UWP
    if (::vitox_gpu_readback_game && !state.features.enable_memory_mapping) // Vitox 0.3.2.4 option 3 (experimental, per game)
        vitox_gpu_readback(state, mem, record.color_surface);
#endif
]=]
[=[#include <util/log.h>
]=]
[=[#include <util/log.h>
#ifdef VITOX_UWP
#include <vitox_m7b6_diag.h> // Vitox M7B.6 diagnostic (logging only)
#endif
]=]
[=[    context.current_color_base_image = framebuffer.base_image;
]=]
[=[    context.current_color_base_image = framebuffer.base_image;
#ifdef VITOX_UWP
    {
        // Vitox M7B.6 DIAGNOSTIC: what this guest scene renders into (read-only)
        const uint64_t vitox_scene = vitox_m7b6_begin_scene();
        if (vitox_m7b6_sampled()) {
            const SceGxmDepthStencilSurface &ds = context.record.depth_stencil_surface;
            LOG_INFO("Vitox [M7B.6] scene {} set_context: rt {}x{} macroblock_sync {} | colour data 0x{:08X} gxm format 0x{:X} vk format {} (null colour {}) | "
                     "record depth-stencil: depth_data 0x{:08X} stencil_data 0x{:08X} force_load {} force_store {} background_depth {} stencil {} mask {} -> {} | "
                     "pass force_load {} force_store {} | renderPass {} framebuffer {} colour view {} ds view {} colour image {}",
                vitox_scene, rt->width, rt->height, rt->has_macroblock_sync, context.record.color_surface.data.address(),
                static_cast<uint32_t>(context.record.color_surface.colorFormat), static_cast<int>(vk_format), color_surface_fin == nullptr,
                ds.depth_data.address(), ds.stencil_data.address(), static_cast<int>(ds.force_load), static_cast<int>(ds.force_store), ds.background_depth,
                static_cast<int>(ds.stencil), static_cast<int>(ds.mask), ds_surface_fin ? "memory-backed ds" : "transient ds (not backed by guest memory)",
                force_load, force_store, static_cast<void *>(static_cast<VkRenderPass>(context.current_render_pass)),
                static_cast<void *>(static_cast<VkFramebuffer>(context.current_framebuffer)), static_cast<void *>(static_cast<VkImageView>(context.current_color_view)),
                static_cast<void *>(static_cast<VkImageView>(context.current_ds_view)),
                context.current_color_base_image ? static_cast<void *>(static_cast<VkImage>(context.current_color_base_image->image)) : nullptr);
        }
    }
#endif
]=]
[=[    render_cmd.beginRenderPass(curr_renderpass_info, vk::SubpassContents::eInline);
]=]
[=[    render_cmd.beginRenderPass(curr_renderpass_info, vk::SubpassContents::eInline);
#ifdef VITOX_UWP
    if (vitox_m7b6_sampled()) // Vitox M7B.6 DIAGNOSTIC: begin info as recorded
        LOG_INFO("Vitox [M7B.6] scene {} beginRenderPass: renderPass {} framebuffer {} renderArea {},{} {}x{} | clearValueCount {} | clear[1] depth {} stencil {} "
                 "(clear[0] unused: colour loadOp LOAD)",
            vitox_m7b6_scene(), static_cast<void *>(static_cast<VkRenderPass>(curr_renderpass_info.renderPass)),
            static_cast<void *>(static_cast<VkFramebuffer>(curr_renderpass_info.framebuffer)), curr_renderpass_info.renderArea.offset.x,
            curr_renderpass_info.renderArea.offset.y, curr_renderpass_info.renderArea.extent.width, curr_renderpass_info.renderArea.extent.height,
            curr_renderpass_info.clearValueCount, curr_clear_values[1].depthStencil.depth, curr_clear_values[1].depthStencil.stencil);
#endif
]=]
[=[void VKContext::check_for_macroblock_change(bool is_draw) {
]=]
[=[// Vitox 0.2.0.56 MACROTILE REPLAY (idea from Vita3K+ b83577c6 "Draw macrotiles in the same order as a real Vita",
// nckstwrt). A render target created with MACROTILE_SYNC is rendered by the Vita one macrotile at a time, in column
// order, and each macrotile is written to memory before the next one starts. Killzone Mercenary packs its whole
// post-processing chain (depth of field, bloom, light shafts) into one 384x512 atlas scene: each pass draws into one
// macrotile and samples regions written by earlier macrotiles of the SAME scene, and the draws are not submitted in
// macrotile order. Rendering in submission order gave passes a cleared (black) or one-frame-old input: blocky depth of
// field, garbage along the top and left screen edges. The scene's commands are now executed once per macrotile, in the
// Vita's order, with the scissor clipped to that macrotile; each pass is its own recording, so the copies used to
// sample the render target are taken again at the start of every macrotile.
} // namespace renderer::vulkan
bool vitox_mt_active = false; // a macrotile pass is being recorded
int32_t vitox_mt_rect[4] = { 0, 0, 0, 0 }; // x0, y0, x1, y1 of that macrotile (render target pixels)
uint32_t vitox_mt_deferred_mask = 0; // texture units set since the last executed draw (m9a6_vk_texture.cpp)
bool vitox_mt_pass_drew = false; // the current pass executed at least one draw (vulkan/scene.cpp)
namespace renderer::vulkan {
namespace {
struct VitoxMtSaved {
    GxmRecordState record;
    shader::Hints hints;
    vk::Viewport viewport;
    vk::Rect2D scissor;
    shader::RenderVertUniformBlockExtended vert_ublock;
    shader::RenderFragUniformBlockExtended frag_ublock;
    vk::DescriptorImageInfo vertex_textures[SCE_GXM_MAX_TEXTURE_UNITS];
    vk::DescriptorImageInfo fragment_textures[SCE_GXM_MAX_TEXTURE_UNITS];
    uint32_t grid_x = 0, grid_y = 0;
};
VitoxMtSaved *vitox_mt_saved = nullptr;
} // namespace

// returns the number of macrotile passes for the scene that set_context just started (0 = render it the usual way)
uint32_t vitox_macrotile_begin(renderer::Context *ctx) {
    VKContext &context = *static_cast<VKContext *>(ctx);
    const VKRenderTarget *rt = context.render_target;
    if (!rt || !rt->has_macroblock_sync || !rt->macroblock_width || !rt->macroblock_height || rt->multisample_mode != SCE_GXM_MULTISAMPLE_NONE
        || !context.record.color_surface.data || context.current_query_idx != -1 || context.is_in_query || !context.is_recording)
        return 0;
    const uint32_t grid_x = (rt->width + rt->macroblock_width - 1u) / rt->macroblock_width;
    const uint32_t grid_y = (rt->height + rt->macroblock_height - 1u) / rt->macroblock_height;
    if (grid_x * grid_y < 2 || grid_x > 4 || grid_y > 4)
        return 0;
    if (!vitox_mt_saved)
        vitox_mt_saved = new VitoxMtSaved;
    VitoxMtSaved &s = *vitox_mt_saved;
    s.record = context.record;
    s.hints = context.shader_hints;
    s.viewport = context.viewport;
    s.scissor = context.scissor;
    s.vert_ublock = context.curr_vert_ublock;
    s.frag_ublock = context.curr_frag_ublock;
    std::copy(std::begin(context.vertex_textures), std::end(context.vertex_textures), std::begin(s.vertex_textures));
    std::copy(std::begin(context.fragment_textures), std::end(context.fragment_textures), std::begin(s.fragment_textures));
    s.grid_x = grid_x;
    s.grid_y = grid_y;
    static bool logged = false;
    if (!logged) {
        logged = true;
        LOG_INFO("Vitox macrotile replay: render target {}x{} macrotile {}x{} -> {} x {} passes per scene", rt->width, rt->height, rt->macroblock_width,
            rt->macroblock_height, grid_x, grid_y);
    }
    return grid_x * grid_y;
}

void vitox_macrotile_pass(renderer::Context *ctx, uint32_t pass) {
    VKContext &context = *static_cast<VKContext *>(ctx);
    const VitoxMtSaved &s = *vitox_mt_saved;
    const VKRenderTarget *rt = context.render_target;
    const uint32_t px = pass / s.grid_y, py = pass % s.grid_y; // column order
    ::vitox_mt_rect[0] = static_cast<int32_t>(px * rt->macroblock_width);
    ::vitox_mt_rect[1] = static_cast<int32_t>(py * rt->macroblock_height);
    ::vitox_mt_rect[2] = ::vitox_mt_rect[0] + rt->macroblock_width;
    ::vitox_mt_rect[3] = ::vitox_mt_rect[1] + rt->macroblock_height;
    ::vitox_mt_active = true;
    ::vitox_mt_deferred_mask = 0;
    // start_render_pass limits the render area (and so the depth-stencil clear) to this macrotile
    context.last_macroblock_x = static_cast<uint16_t>(px);
    context.last_macroblock_y = static_cast<uint16_t>(py);
    context.ignore_macroblock = false;
    const bool prev_drew = ::vitox_mt_pass_drew;
    ::vitox_mt_pass_drew = false;
    if (pass == 0)
        return; // state and recording are those set_context just made
    // every pass starts from the state the scene started with
    context.record = s.record;
    context.shader_hints = s.hints;
    context.viewport = s.viewport;
    context.scissor = s.scissor;
    context.curr_vert_ublock = s.vert_ublock;
    context.curr_vert_ublock.changed = true;
    context.curr_frag_ublock = s.frag_ublock;
    context.curr_frag_ublock.changed = true;
    std::copy(std::begin(s.vertex_textures), std::end(s.vertex_textures), std::begin(context.vertex_textures));
    std::copy(std::begin(s.fragment_textures), std::end(s.fragment_textures), std::begin(context.fragment_textures));
    context.vertex_uniform_storage_allocated = false;
    context.fragment_uniform_storage_allocated = false;
    context.last_vert_texture_count = ~0;
    context.last_frag_texture_count = ~0;
    context.refresh_pipeline = true;
    // a new recording: its pre-render commands (the copies used to sample this render target) run after the previous
    // macrotile's draws. start_recording sets the dynamic state from the restored context.
    if (prev_drew) {
        SceGxmNotification empty_notification{};
        context.stop_recording(empty_notification, empty_notification, false);
        context.start_recording();
        context.scene_timestamp++;
    } else {
        // the previous macrotile was empty: same recording, only the dynamic state goes back to the scene start
        context.render_cmd.setViewport(0, context.viewport);
        context.render_cmd.setScissor(0, context.scissor);
        sync_depth_bias(context);
        sync_point_line_width(context, true);
        sync_stencil_func(context, false);
        if (context.record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
            sync_stencil_func(context, true);
    }
}

void vitox_macrotile_end(renderer::Context *ctx) {
    (void)ctx;
    ::vitox_mt_active = false;
    ::vitox_mt_deferred_mask = 0;
}

void VKContext::check_for_macroblock_change(bool is_draw) {
    if (::vitox_mt_active)
        return; // Vitox 0.2.0.56: the scene is replayed per macrotile, no restart per draw
    if (is_draw && ::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0) // Vitox 0.2.0.53 DIAGNOSTIC window
        LOG_INFO("Vitox scenediag: DRAW scene {} scissor {},{} {}x{} viewport {:.0f},{:.0f} {:.0f}x{:.0f} | last mb {},{}", scene_timestamp, scissor.offset.x, scissor.offset.y,
            scissor.extent.width, scissor.extent.height, viewport.x, viewport.y, viewport.width, viewport.height, last_macroblock_x, last_macroblock_y);
]=]
[=[    state.frame_timestamp++;
    state.current_frame_idx = state.frame_timestamp % MAX_FRAMES_RENDERING;
]=]
[=[    state.frame_timestamp++;
    state.current_frame_idx = state.frame_timestamp % MAX_FRAMES_RENDERING;
    if (::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0) { // Vitox 0.2.0.53 DIAGNOSTIC window
        if (::vitox_scene_diag_frames.fetch_sub(1, std::memory_order_relaxed) == 2 && !::vitox_surfdump_path.empty())
            state.surface_cache.vitox_dump_surfaces(::vitox_surfdump_path.c_str());
        LOG_INFO("Vitox scenediag: FRAME {}", state.frame_timestamp);
    }
]=]
[=[#include <util/log.h>
#ifdef VITOX_UWP
]=]
[=[#include <util/log.h>
#include <atomic>
extern std::atomic<int> vitox_scene_diag_frames; // Vitox 0.2.0.53 DIAGNOSTIC (m6c_transfer.cpp)
#include <string>
extern std::string vitox_surfdump_path; // Vitox 0.2.0.55 DIAGNOSTIC (m6c_transfer.cpp)
extern int vitox_texdiag_mode; // Vitox 0.3.2.9 DIAGNOSTIC (texdiag 34)
#ifdef VITOX_UWP
]=]
[=[    if (!maskupdate && state.features.use_mask_bit && render_target->has_macroblock_sync && !ignore_macroblock) {]=]
[=[    if (!maskupdate && state.features.use_mask_bit && render_target->has_macroblock_sync && !ignore_macroblock && ::vitox_texdiag_mode != 34) { // Vitox 0.3.2.9 DIAGNOSTIC]=])
vitox_substitute(vita3k/renderer/src/vulkan/scene.cpp m7b6_vk_scene.cpp # upstream-sync (late 2026): rewritten - macrotile replay, fan expansion (upstream's, enabled for Dozen), M9A.8 realign, descriptor fix; perf/diagnostic patches dropped; vertex range copy is upstream's (min_index)
# 0.6.0.4 (Catherine: black blocks around the highlight of its question boxes): a fragment program that reads the colour it blends with
# sees every earlier primitive on a Vita, also those of the same draw. D3D12 has no such order inside a draw, so an overlapping
# quad blended with the picture from before the draw. 2D triangle lists are cut where a quad overlaps an earlier one.
[=[static void framebuffer_fetch_barrier(VKContext &context) {
]=]
[=[// Vitox 0.6.0.4: the first index of each part after the first; empty = nothing overlaps (or not a flat 2D triangle list)
static std::vector<uint32_t> vitox_overlap_cuts(const SceGxmVertexProgram &vp, const VKContext &context, SceGxmIndexFormat format, const void *indices, size_t count, MemState &mem) {
    std::vector<uint32_t> cuts;
    if (count < 12 || count > 1536 || count % 3 || vp.streams.empty() || !context.record.vertex_streams[0].data)
        return cuts;
    const SceGxmVertexAttribute *pos = nullptr;
    for (const auto &a : vp.attributes)
        if (a.streamIndex == 0 && a.offset == 0 && a.format == SCE_GXM_ATTRIBUTE_FORMAT_F32 && a.componentCount >= 2)
            pos = &a;
    const uint32_t stride = vp.streams[0].stride;
    if (!pos || stride < 4u * std::min<uint32_t>(pos->componentCount, 3))
        return cuts;
    const uint8_t *data = context.record.vertex_streams[0].data.get(mem);
    const auto index = [&](size_t i) { return format == SCE_GXM_INDEX_FORMAT_U16 ? uint32_t{ static_cast<const uint16_t *>(indices)[i] } : static_cast<const uint32_t *>(indices)[i]; };
    struct Box {
        float x0, y0, x1, y1;
        uint32_t first;
    };
    std::vector<Box> boxes;
    float z0 = 0;
    for (size_t i = 0; i < count; i += 3) {
        Box b{ FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX, static_cast<uint32_t>(i) };
        for (size_t k = 0; k < 3; ++k) {
            float v[3] = {};
            memcpy(v, data + static_cast<size_t>(index(i + k)) * stride, pos->componentCount >= 3 ? 12 : 8);
            if (i + k == 0)
                z0 = v[2];
            if (v[2] != z0 || !std::isfinite(v[0]) || !std::isfinite(v[1]))
                return {}; // not flat: 3D geometry keeps its single draw
            b.x0 = std::min(b.x0, v[0]), b.x1 = std::max(b.x1, v[0]);
            b.y0 = std::min(b.y0, v[1]), b.y1 = std::max(b.y1, v[1]);
        }
        int shared = 0; // the second triangle of a quad does not overlap the first
        for (size_t k = 0; i && k < 3; ++k)
            for (size_t m = 0; m < 3; ++m)
                shared += index(i + k) == index(i - 3 + m);
        if (shared >= 2 && !boxes.empty() && boxes.back().first + 3 == i) {
            Box &q = boxes.back();
            q.x0 = std::min(q.x0, b.x0), q.x1 = std::max(q.x1, b.x1), q.y0 = std::min(q.y0, b.y0), q.y1 = std::max(q.y1, b.y1);
        } else {
            boxes.push_back(b);
        }
    }
    size_t part = 0;
    for (size_t n = 1; n < boxes.size() && cuts.size() < 63; ++n) {
        const Box &b = boxes[n];
        const float ex = (b.x1 - b.x0) * 1e-3f, ey = (b.y1 - b.y0) * 1e-3f; // quads that only touch do not count
        for (size_t m = part; m < n; ++m) {
            if (boxes[m].x0 < b.x1 - ex && b.x0 + ex < boxes[m].x1 && boxes[m].y0 < b.y1 - ey && b.y0 + ey < boxes[m].y1) {
                cuts.push_back(b.first);
                part = n;
                break;
            }
        }
    }
    return cuts;
}

static void framebuffer_fetch_barrier(VKContext &context) {
]=]
[=[    // bind the vertex streams
    if (!draw_fits || !bind_vertex_streams(]=]
[=[    std::vector<uint32_t> vitox_cuts;
    if (uses_framebuffer_fetch && !masked_fetch && context.state.features.direct_fragcolor && !context.state.features.enable_memory_mapping && !context.record.skip_color_output
        && type == SCE_GXM_PRIMITIVE_TRIANGLES && !is_fan && instance_count == 1 && base_vertex == 0 && !(::vitox_texdiag_mode >= 60 && ::vitox_texdiag_mode % 10 == 7)) // texdiag 67/77 = off
        vitox_cuts = vitox_overlap_cuts(*context.record.vertex_program.get(mem), context, format, indices_ptr, count, mem);

    // bind the vertex streams
    if (!draw_fits || !bind_vertex_streams(]=]
[=[    } else {
        context.render_cmd.drawIndexed(count, instance_count, 0, base_vertex, 0);
    }
]=]
[=[    } else if (!vitox_cuts.empty()) { // Vitox 0.6.0.4: each part reads what the parts before it have drawn
        static std::atomic<uint64_t> vitox_split_draws{ 0 }, vitox_split_parts{ 0 };
        const uint64_t vitox_d = ++vitox_split_draws, vitox_p = vitox_split_parts += vitox_cuts.size() + 1;
        if (vitox_d == 1 || vitox_d % 20000 == 0)
            LOG_INFO("Vitox colour-reading 2D draws cut at overlaps: {} draws -> {} parts (frame {})", vitox_d, vitox_p, context.state.frame_timestamp);
        vitox_cuts.push_back(static_cast<uint32_t>(count));
        uint32_t vitox_first = 0;
        for (const uint32_t vitox_end : vitox_cuts) {
            if (vitox_first)
                framebuffer_fetch_barrier(context);
            context.render_cmd.drawIndexed(vitox_end - vitox_first, 1, vitox_first, base_vertex, 0);
            vitox_first = vitox_end;
        }
    } else {
        context.render_cmd.drawIndexed(count, instance_count, 0, base_vertex, 0);
    }
]=]
[=[    const bool ordered_fetch = masked_fetch && !context.state.support_rasterized_order_access;
]=]
[=[    const bool ordered_fetch = masked_fetch && !context.state.support_rasterized_order_access;
    if (::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0) { // Vitox 0.6.0.3 DIAGNOSTIC window: blending, programs, first vertices
        const auto &vitox_b = reinterpret_cast<const VKFragmentProgram *>(gxm_fragment_program.renderer_data.get())->blending;
        const auto &vitox_vp = *context.record.vertex_program.get(mem);
        LOG_INFO("Vitox scenediag: PROG scene {} fp 0x{:08X} size {} native {} reads colour {} maskupdate {} | blend {} rgb {}*{} {} | a {}*{} {} | write {} | vp 0x{:08X} | prim {:X} count {} textures {} | skip colour {}",
            context.scene_timestamp, gxm_fragment_program.program.address(), fragment_program_gxp.size, fragment_program_gxp.is_native_color(), fragment_program_gxp.is_frag_color_used(), maskupdate,
            vitox_b.blendEnable, vk::to_string(vitox_b.srcColorBlendFactor), vk::to_string(vitox_b.dstColorBlendFactor), vk::to_string(vitox_b.colorBlendOp),
            vk::to_string(vitox_b.srcAlphaBlendFactor), vk::to_string(vitox_b.dstAlphaBlendFactor), vk::to_string(vitox_b.alphaBlendOp), vk::to_string(vitox_b.colorWriteMask),
            vitox_vp.program.address(), static_cast<uint32_t>(type), count, gxm_fragment_program.renderer_data->texture_count, context.record.skip_color_output);
        const uint8_t *vitox_v = context.record.vertex_streams[0].data ? context.record.vertex_streams[0].data.get(mem) : nullptr;
        const uint32_t vitox_stride = vitox_vp.streams.empty() ? 0 : vitox_vp.streams[0].stride;
        for (uint32_t vitox_i = 0; vitox_v && vitox_stride && vitox_stride <= 64 && vitox_i < std::min<uint32_t>(count, 48); vitox_i++) {
            const uint32_t vitox_n = format == SCE_GXM_INDEX_FORMAT_U16 ? static_cast<const uint16_t *>(indices_ptr)[vitox_i] : static_cast<const uint32_t *>(indices_ptr)[vitox_i];
            const uint8_t *vitox_p = vitox_v + static_cast<size_t>(vitox_n) * vitox_stride;
            LOG_INFO("Vitox scenediag: VTX {} #{} {:n}", vitox_i, vitox_n, spdlog::to_hex(vitox_p, vitox_p + vitox_stride, 64));
        }
        static std::unordered_map<uint32_t, bool> vitox_gxp_seen;
        for (const Ptr<const SceGxmProgram> vitox_prog : { Ptr<const SceGxmProgram>(gxm_fragment_program.program.address()), Ptr<const SceGxmProgram>(vitox_vp.program.address()) }) {
            const uint8_t *vitox_g = reinterpret_cast<const uint8_t *>(vitox_prog.get(mem));
            const uint32_t vitox_size = vitox_prog.get(mem)->size;
            if (vitox_size > 16384 || !vitox_gxp_seen.emplace(vitox_prog.address(), true).second)
                continue;
            for (uint32_t vitox_o = 0; vitox_o < vitox_size; vitox_o += 256)
                LOG_INFO("Vitox scenediag: GXP 0x{:08X} +{} {:n}", vitox_prog.address(), vitox_o, spdlog::to_hex(vitox_g + vitox_o, vitox_g + std::min(vitox_size, vitox_o + 256), 256));
        }
    }
]=]
[=[static bool bind_vertex_streams(VKContext &context, MemState &mem, uint32_t instance_count, uint32_t max_index, uint32_t base_index = 0) {]=]
[=[} // namespace renderer::vulkan
#include <nmmintrin.h>
extern unsigned vitox_frame_no; // vitox_external_present_vk.cpp
extern int vitox_texdiag_mode;
// 0.5.0.86 DIAGNOSTIC (texdiag >= 60): how much of the copied vertex data is the same range again
static void vitox_vertex_stats(const void *p, uint32_t size) {
    static std::unordered_map<uint64_t, std::pair<unsigned, uint64_t>> seen; // range -> frame, hash
    static uint64_t bytes, same_frame, prev_same, prev_changed, copies, dup_copies;
    static unsigned last_log = 0;
    const uint64_t key = reinterpret_cast<uint64_t>(p) * 0x9E3779B97F4A7C15ull ^ size;
    auto &e = seen[key];
    bytes += size;
    copies++;
    if (e.first == vitox_frame_no) {
        same_frame += size;
        dup_copies++;
    } else {
        uint64_t h = size;
        for (uint32_t i = 0; i + 8 <= size; i += 8)
            h = _mm_crc32_u64(h, *reinterpret_cast<const uint64_t *>(static_cast<const uint8_t *>(p) + i));
        (e.second == h ? prev_same : prev_changed) += size;
        e = { vitox_frame_no, h };
    }
    if (vitox_frame_no >= last_log + 300) {
        const double f = vitox_frame_no - last_log;
        LOG_INFO("Vitox vertex stats per frame: {:.0f} copies {:.2f} MB | again in the frame {:.0f} copies {:.2f} MB | same as before {:.2f} MB | new or changed {:.2f} MB", copies / f,
            bytes / f / 1e6, dup_copies / f, same_frame / f / 1e6, prev_same / f / 1e6, prev_changed / f / 1e6);
        bytes = same_frame = prev_same = prev_changed = copies = dup_copies = 0;
        last_log = vitox_frame_no;
        if (seen.size() > 100000)
            seen.clear();
    }
}
namespace renderer::vulkan {
static bool bind_vertex_streams(VKContext &context, MemState &mem, uint32_t instance_count, uint32_t max_index, uint32_t base_index = 0) {]=]
[=[                    if (context.vertex_stream_ring_buffer.allocate(context.prerender_cmd, stream_size, stream, false)) {]=]
[=[                    if (::vitox_texdiag_mode >= 60 && ::vitox_texdiag_mode % 10 == 6)
                        ::vitox_vertex_stats(stream, stream_size);
                    if (context.vertex_stream_ring_buffer.allocate(context.prerender_cmd, stream_size, stream, false)) {]=]
[=[static void framebuffer_fetch_barrier(VKContext &context) {
    const vk::MemoryBarrier barrier{]=]
[=[static void framebuffer_fetch_barrier(VKContext &context) {
    if (::vitox_texdiag_mode != 50 && context.current_color_base_image) { // Vitox 0.3.3.12 (Uncharted sky holes/white blotches): Dozen needs an IMAGE barrier on the colour attachment before a
        // programmable-blending draw reads it (as before upstream ea14eb2a); the global memory barrier left the lighting pass reading stale colour. texdiag 50 = upstream barrier
        const vk::ImageMemoryBarrier image_barrier{
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eInputAttachmentRead,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = context.current_color_base_image->image,
            .subresourceRange = vkutil::color_subresource_range
        };
        context.render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eFragmentShader,
            vk::DependencyFlagBits::eByRegion, {}, {}, image_barrier);
        return;
    }
    const vk::MemoryBarrier barrier{]=]
[=[    if (uses_framebuffer_fetch && (masked_fetch || (context.state.features.direct_fragcolor && !context.record.skip_color_output)))]=]
[=[    if ((uses_framebuffer_fetch && (masked_fetch || (context.state.features.direct_fragcolor && !context.record.skip_color_output)))
        || (::vitox_texdiag_mode != 50 && context.state.features.direct_fragcolor && fragment_program_gxp.is_frag_color_used())) // Vitox 0.3.3.12: and on every colour-reading draw, as before]=]
[=[    const bool maskupdate = gxm_fragment_program.is_maskupdate;
]=]
[=[    const bool maskupdate = gxm_fragment_program.is_maskupdate;
    if (maskupdate && ::vitox_texdiag_mode == 42) { // Vitox 0.3.3.3 DIAGNOSTIC: 42 = mask-update draws dropped (mask stays all-accept)
        for (auto &stream : context.record.vertex_streams) {
            stream.data = nullptr;
            stream.size = 0;
        }
        context.vertex_uniform_storage_allocated = false;
        context.fragment_uniform_storage_allocated = false;
        return;
    }
]=]
[=[#ifdef __APPLE__
#include <renderer/vulkan/triangle_fan.h>
#endif
]=]
[=[#if defined(__APPLE__) || defined(VITOX_UWP) // Vitox 0.3.0.6: fans expanded on Dozen too
#include <renderer/vulkan/triangle_fan.h>
#endif
]=]
[=[#include <util/log.h>
]=]
[=[#include <util/log.h>
#ifdef VITOX_UWP
#include <vitox_vertex_realign.h> // Vitox M9A.8: 4-byte aligned vertex streams
#include <unordered_map>
#endif
]=]
[=[namespace renderer::vulkan {

void set_uniform_buffer(]=]
[=[extern bool vitox_mt_active; // Vitox 0.2.0.56 macrotile replay (m7b6_context.cpp)
extern int32_t vitox_mt_rect[4];
extern bool vitox_mt_pass_drew;
namespace renderer::vulkan {
void vitox_mt_flush_textures(VKContext &context, MemState &mem, const Config &config, uint32_t vertex_count, uint32_t fragment_count); // m9a6_vk_texture.cpp

void set_uniform_buffer(]=]
[=[    void *indices_ptr = indices.get(mem);

    context.check_for_macroblock_change(true);
]=]
[=[    vk::Rect2D vitox_mt_scissor{};
    if (::vitox_mt_active) { // Vitox 0.2.0.56 macrotile replay (m7b6_context.cpp): only the part inside the current macrotile
        const int32_t x0 = std::max<int32_t>(context.scissor.offset.x, ::vitox_mt_rect[0]);
        const int32_t y0 = std::max<int32_t>(context.scissor.offset.y, ::vitox_mt_rect[1]);
        const int32_t x1 = std::min<int32_t>(context.scissor.offset.x + static_cast<int32_t>(context.scissor.extent.width), ::vitox_mt_rect[2]);
        const int32_t y1 = std::min<int32_t>(context.scissor.offset.y + static_cast<int32_t>(context.scissor.extent.height), ::vitox_mt_rect[3]);
        if (x1 <= x0 || y1 <= y0) {
            // nothing of this draw is in the macrotile; the next draw allocates its own uniform storage, as after a draw
            context.vertex_uniform_storage_allocated = false;
            context.fragment_uniform_storage_allocated = false;
            return;
        }
        vitox_mt_scissor = vk::Rect2D{ { x0, y0 }, { static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0) } };
        ::vitox_mt_pass_drew = true;
        // textures set for this draw, or for skipped draws on units this draw's programs read
        vitox_mt_flush_textures(context, mem, config, context.record.vertex_program.get(mem)->renderer_data->texture_count,
            context.record.fragment_program.get(mem)->renderer_data->texture_count);
    }
    void *indices_ptr = indices.get(mem);

    context.check_for_macroblock_change(true);
]=]
[=[context.state.features.use_mask_bit || context.ignore_macroblock)) {]=]
[=[context.state.features.use_mask_bit || context.ignore_macroblock || ::vitox_mt_active) && ::vitox_texdiag_mode != 34) { // Vitox 0.2.0.56: + macrotile replay; 0.3.2.9 DIAGNOSTIC texdiag 34]=]
[=[            if (instance_count == 1 && !index_used) {]=]
[=[            if (instance_count == 1 && !index_used && ::vitox_texdiag_mode != 23) { // Vitox 0.3.2.9 DIAGNOSTIC: 23 = no vertex-range rebasing]=]
[=[    Ptr<void> indices, size_t count, uint32_t instance_count, MemState &mem, const Config &config, int32_t base_vertex) {
]=]
[=[    Ptr<void> indices, size_t count, uint32_t instance_count, MemState &mem, const Config &config, int32_t base_vertex) {
    if (base_vertex != 0) { // Vitox 0.3.3.1 DIAGNOSTIC: upstream 2c38e34a reads a vitaGL base vertex from the low 24 bits of indexType
        static uint32_t vitox_bv_logged = 0;
        if (vitox_bv_logged < 8 && ++vitox_bv_logged)
            LOG_INFO("Vitox base vertex: draw with base_vertex {} (type {} count {}){}", base_vertex, fmt::underlying(type), count, ::vitox_texdiag_mode == 17 ? " -> forced to 0 (texdiag 17)" : "");
        if (::vitox_texdiag_mode == 17)
            base_vertex = 0;
    }
]=]
[=[    if (ordered_fetch) {
        if (ordered_indices) {]=]
[=[    if (::vitox_mt_active)
        context.render_cmd.setScissor(0, vitox_mt_scissor); // Vitox 0.2.0.56 macrotile replay
    if (ordered_fetch) {
        if (ordered_indices) {]=]
[=[#ifdef __APPLE__
    // Metal has no native triangle-fan support.]=]
[=[#if defined(__APPLE__) || defined(VITOX_UWP) // Vitox 0.3.0.6 (MGS3 menus): Dozen also rewrites every fan on the GPU (D3D12 has no fans)
    // Metal has no native triangle-fan support.]=]
[=[#ifdef __APPLE__
        // Expand a triangle fan into a triangle list and stream that instead]=]
[=[#if defined(__APPLE__) || defined(VITOX_UWP) // Vitox 0.3.0.6
        // Expand a triangle fan into a triangle list and stream that instead]=]
[=[#endif
                if (stream_size > context.vertex_stream_ring_buffer.max_request()) {]=]
[=[#endif
#ifdef VITOX_UWP
                // Vitox M9A.8: repack a stream with an unaligned attribute offset/stride (vitox_vertex_realign.h); the
                // pipeline's vertex input (get_vertex_input_state) uses the same layout
                uint8_t *vitox_repacked = nullptr;
                {
                    // 0.2.0.49 PERF: the layout depends only on the vertex program and stream, so it is computed once per
                    // (program renderer data, stream) instead of every draw (it allocated a vector per stream per draw)
                    struct VitoxLayoutEntry {
                        const void *program;
                        size_t attrs;
                        VitoxStreamLayout layout;
                    };
                    static thread_local std::unordered_map<uint64_t, VitoxLayoutEntry> vitox_layouts;
                    const uint64_t vitox_key = (reinterpret_cast<uint64_t>(vkvert) << 4) ^ static_cast<uint64_t>(i);
                    auto vitox_it = vitox_layouts.find(vitox_key);
                    if (vitox_it == vitox_layouts.end() || vitox_it->second.program != vkvert || vitox_it->second.attrs != vertex_program.attributes.size()) {
                        static thread_local std::vector<uint16_t> vitox_new_offsets;
                        vitox_new_offsets.assign(vertex_program.attributes.size(), 0);
                        const VitoxStreamLayout vitox_l = vitox_realign_stream(vertex_program, i,
                            [&](const SceGxmVertexAttribute &a) { return vkvert->attribute_infos.contains(a.regIndex); }, vitox_new_offsets.data());
                        if (vitox_layouts.size() > 8192)
                            vitox_layouts.clear();
                        vitox_it = vitox_layouts.insert_or_assign(vitox_key, VitoxLayoutEntry{ vkvert, vertex_program.attributes.size(), vitox_l }).first;
                    }
                    const VitoxStreamLayout &vitox_layout = vitox_it->second.layout;
                    if (vitox_layout.repack) {
                        uint32_t vitox_size = 0;
                        vitox_repacked = vitox_repack_stream(stream, stream_size, vertex_program.streams[i].stride, vitox_layout, vitox_size);
                        stream = vitox_repacked;
                        stream_size = vitox_size;
                    }
                }
#endif
                if (stream_size > context.vertex_stream_ring_buffer.max_request()) {]=]
[=[#include <spdlog/fmt/bin_to_hex.h>
]=]
[=[#include <spdlog/fmt/bin_to_hex.h>
extern int vitox_texdiag_mode; // Vitox 0.2.0.12 (m9a6_texture_cache.cpp)
#include <atomic>
extern std::atomic<int> vitox_scene_diag_frames; // Vitox DIAGNOSTIC window (m6c_transfer.cpp)
std::atomic<uint64_t> vitox_tex_generation{ 0 }; // Vitox 0.2.0.49: texture images created (m9a6_vk_texture.cpp)
]=]
[=[    bool need_vert_descr = (vertex_textures_count != context.last_vert_texture_count);
    bool need_frag_descr = (fragment_texture_count != context.last_frag_texture_count);
]=]
[=[    bool need_vert_descr = (vertex_textures_count != context.last_vert_texture_count);
    bool need_frag_descr = (fragment_texture_count != context.last_frag_texture_count);
    // Vitox 0.2.0.12 (Killzone Mercenary wrong textures): the reuse test compared VkImageView handle VALUES. On Dozen a
    // handle is a heap pointer, so a view created after an evicted texture's view was destroyed can get the same value:
    // the descriptor set was then reused and still pointed at the freed image (other data, different every run).
    // Descriptors are now written for every draw (mode 8 = upstream reuse, for comparison).
    // 0.2.0.49: only when a texture image was created since the last forced write (vitox_tex_generation, bumped by
    // configure_texture) - writing every draw cost ~2.6 us per draw on the render thread. Mode 28 = every draw (0.2.0.12).
    {
        static uint64_t vitox_seen_generation = ~0ull;
        const uint64_t vitox_gen = vitox_tex_generation.load(std::memory_order_relaxed);
        if (::vitox_texdiag_mode == 28 || (::vitox_texdiag_mode != 8 && vitox_gen != vitox_seen_generation)) {
            vitox_seen_generation = vitox_gen;
            need_vert_descr = true;
            need_frag_descr = true;
        }
    }
]=])
# M6B.1 (BUILD-ONLY): Vulkan-only generic renderer. The generic TUs below dispatch on renderer.current_backend;
# each `case Backend::OpenGL:` block (always directly followed by `case Backend::Vulkan:` in the same switch) and
# each <renderer/gl/*.h> include is wrapped in #ifndef VITOX_UWP. Nothing is stubbed: with GL compiled out,
# renderer::init(Backend::OpenGL) reaches its existing default branch (LOG_ERROR + return false) and the other
# switches reach their default (REPORT_MISSING) or no-op. Configure fails if the case/include counts drift or
# if a wrapped block contains anything that looks like another switch label.
function(vitox_strip_gl_dispatch src_rel dst_name expected_cases expected_includes)
    set(_src "${VITA3K}/${src_rel}")
    set(_dst "${CMAKE_BINARY_DIR}/vitox-patched/${dst_name}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_src}")
    file(READ "${_src}" _t)
    string(REPLACE "\r\n" "\n" _t "${_t}")
    # upstream-sync (late 2026): scene.cpp ends the GL scene in an if/else-if, not a switch case
    string(REPLACE "    } else if (renderer.current_backend == Backend::OpenGL) {\n        // the render target is no longer read as it was at the scene start\n        static_cast<gl::GLState &>(renderer).surface_cache.end_scene();\n    }\n"
        "    }\n#ifndef VITOX_UWP // Vitox vk-only: no OpenGL on Xbox UWP\n    else if (renderer.current_backend == Backend::OpenGL) {\n        static_cast<gl::GLState &>(renderer).surface_cache.end_scene();\n    }\n#endif\n" _t "${_t}")
    # Vitox 0.3.2.9 DIAGNOSTIC: texdiag 36 keeps the color output of color-less scenes (upstream 141dce00 off)
    string(REPLACE "    const bool skip_color_output = !has_color_surface && !record.is_maskupdate && !(target && target->color_observed_without_surface);"
        "    const bool skip_color_output = ::vitox_texdiag_mode != 36 && !has_color_surface && !record.is_maskupdate && !(target && target->color_observed_without_surface);" _t "${_t}")
    # Vitox 0.3.3.6 DIAGNOSTIC: texdiag 47 = disabled depth-stencil record handled as before upstream 197b5e14
    string(REPLACE "        render_context->record.depth_stencil_surface = {};
        render_context->record.depth_stencil_surface.background_depth = 1.0f;
        render_context->record.depth_stencil_surface.mask = 1;
        render_context->record.depth_stencil_surface.unk2 = 1;
"
        "        if (::vitox_texdiag_mode == 47) {
            render_context->record.depth_stencil_surface.depth_data.reset();
            render_context->record.depth_stencil_surface.stencil_data.reset();
            render_context->record.depth_stencil_surface.mask = 1;
        } else {
        render_context->record.depth_stencil_surface = {};
        render_context->record.depth_stencil_surface.background_depth = 1.0f;
        render_context->record.depth_stencil_surface.mask = 1;
        render_context->record.depth_stencil_surface.unk2 = 1;
        }
" _t "${_t}")
    if (dst_name STREQUAL "vkonly_scene.cpp")
        string(PREPEND _t "extern int vitox_texdiag_mode; // Vitox 0.3.2.9 DIAGNOSTIC (texdiag 36)\n")
    endif()
    string(REGEX MATCHALL "#include <renderer/gl/[a-z_]+\\.h>" _incs "${_t}")
    list(LENGTH _incs _ninc)
    if (NOT _ninc EQUAL expected_includes)
                vitox_guard_fail( "Vitox vk-only ${dst_name}: expected ${expected_includes} <renderer/gl/*.h> includes in ${src_rel}, found ${_ninc}")
    endif()
    string(REGEX REPLACE "(#include <renderer/gl/[a-z_]+\\.h>)" "#ifndef VITOX_UWP // Vitox vk-only\n\\1\n#endif" _t "${_t}")
    # renderer/gl/state.h was these TUs' (transitive) source of the full Config definition
    string(FIND "${_t}" "#ifndef VITOX_UWP // Vitox vk-only\n" _fi)
    string(SUBSTRING "${_t}" 0 ${_fi} _pre)
    string(SUBSTRING "${_t}" ${_fi} -1 _post)
    set(_t "${_pre}#ifdef VITOX_UWP // Vitox vk-only: was reached via renderer/gl/state.h\n#include <config/state.h>\n#endif\n${_post}")
    string(LENGTH "case Backend::OpenGL:" _gl_len)
    set(_out "")
    set(_n 0)
    while (TRUE)
        string(FIND "${_t}" "case Backend::OpenGL:" _p)
        if (_p EQUAL -1)
            break()
        endif()
        string(SUBSTRING "${_t}" 0 ${_p} _head)
        string(FIND "${_head}" "\n" _ls REVERSE) # start of the GL case line
        math(EXPR _ls "${_ls} + 1")
        string(SUBSTRING "${_t}" 0 ${_ls} _before)
        string(SUBSTRING "${_t}" ${_ls} -1 _rest)
        string(FIND "${_rest}" "case Backend::Vulkan:" _v)
        if (_v EQUAL -1)
                        vitox_guard_fail( "Vitox vk-only ${dst_name}: GL case #${_n} in ${src_rel} is not followed by case Backend::Vulkan:")
        endif()
        string(SUBSTRING "${_rest}" 0 ${_v} _vhead)
        string(FIND "${_vhead}" "\n" _ve REVERSE) # end of the GL block = start of the Vulkan case line
        math(EXPR _ve "${_ve} + 1")
        string(SUBSTRING "${_rest}" 0 ${_ve} _block)
        string(SUBSTRING "${_rest}" ${_ve} -1 _t)
        string(FIND "${_block}" "case Backend::OpenGL:" _gp)
        math(EXPR _gp "${_gp} + ${_gl_len}")
        string(SUBSTRING "${_block}" ${_gp} -1 _body)
        if (_body MATCHES "switch[ \t]*\\(|[ \t]case[ \t]|default:")
                        vitox_guard_fail( "Vitox vk-only ${dst_name}: GL case #${_n} in ${src_rel} contains another switch label:\n${_block}")
        endif()
        string(APPEND _out "${_before}#ifndef VITOX_UWP // Vitox vk-only: no OpenGL on Xbox UWP\n${_block}#endif\n")
        math(EXPR _n "${_n} + 1")
    endwhile()
    string(APPEND _out "${_t}")
    if (NOT _n EQUAL expected_cases)
                vitox_guard_fail( "Vitox vk-only ${dst_name}: expected ${expected_cases} OpenGL cases in ${src_rel}, found ${_n}")
    endif()
    file(WRITE "${_dst}.tmp" "${_out}")
    file(COPY_FILE "${_dst}.tmp" "${_dst}" ONLY_IF_DIFFERENT)
    message(STATUS "Vitox vk-only: ${src_rel} -> ${_dst} (${_n} GL cases, ${_ninc} GL includes compiled out)")
endfunction()
vitox_strip_gl_dispatch(vita3k/renderer/src/creation.cpp vkonly_creation.cpp 6 2)
vitox_strip_gl_dispatch(vita3k/renderer/src/renderer.cpp vkonly_renderer.cpp 1 2)
vitox_strip_gl_dispatch(vita3k/renderer/src/scene.cpp vkonly_scene.cpp 3 2)
vitox_strip_gl_dispatch(vita3k/renderer/src/state_set.cpp vkonly_state_set.cpp 16 3)
vitox_strip_gl_dispatch(vita3k/renderer/src/sync.cpp vkonly_sync.cpp 1 2)
# 0.0.24.70 (M9A.6): swscale restored. Since 0.0.24.44 the static WindowsStore FFmpeg n7.1.1 (toolchain/ffmpeg-n7.1.1-uwp)
# includes libswscale, so the three sites below run upstream code again; the compiled-out branches stay behind
# VITOX_SWSCALE_DISABLED (not defined). Found by Gravity Rush: its H.264 movie frames are YUV420 textures (black otherwise).
# ---- M6C swscale (approved): FFmpeg swscale is not linked on WindowsStore yet. ONLY its three call sites are
# compiled out under VITOX_UWP; each disabled path logs, counts (compat/vitox_swscale_disabled.h) and skips via
# the function's existing skip/error path; the upstream code stays in the #else branch for FFmpeg restoration:
#   1 texture/yuv.cpp            yuv420_texture_to_rgb       (+ get_sws_context, ~TextureCache free)
#   2 vulkan/surface_cache.cpp   perform_post_surface_sync   RGB24/BGR24 readback (+ ~ColorSurfaceCacheInfo free)
#   3 transfer.cpp               cmd_handle_transfer_downscale ffmpeg SWS_AREA branch (the nearest-filter fallback stays)
set(_m6c_sws_inc [=[#include <libswscale/swscale.h>
}
]=])
set(_m6c_sws_inc_new [=[#include <libswscale/swscale.h>
}
#ifdef VITOX_UWP
#include <util/log.h>
#include <vitox_swscale_disabled.h> // Vitox M6C: swscale call sites compiled out (see core-build/CMakeLists.txt)
#endif
]=])
# upstream-sync: surface_cache.cpp now includes more headers inside its extern "C" block, so it gets its own anchor
set(_m6c_sws_inc_sc [=[#include <cmath>
}
]=])
string(REPLACE "#include <libswscale/swscale.h>
}
" "#include <cmath>
}
" _m6c_sws_inc_sc_new "${_m6c_sws_inc_new}")
vitox_substitute(vita3k/renderer/src/texture/yuv.cpp m6c_yuv.cpp
"${_m6c_sws_inc}" "${_m6c_sws_inc_new}"
[=[static SwsContext *get_sws_context(]=]
[=[#ifndef VITOX_SWSCALE_DISABLED // Vitox M6C: swscale compiled out
static SwsContext *get_sws_context(]=]
[=[        cache.sws_context = context;
    }
    return context;
}
]=]
[=[        cache.sws_context = context;
    }
    return context;
}
#endif
]=]
[=[    SwsContext *context = get_sws_context(cache, width, height, is_p3);
    assert(context);
]=]
[=[#ifdef VITOX_SWSCALE_DISABLED
    // Vitox M6C: swscale compiled out - the YUV texture is NOT converted (dst left untouched).
    vitox_swscale_disabled_hit(VITOX_SWS_YUV420_TO_RGB);
    LOG_ERROR("Vitox: YUV420 {}x{} (p3={}) texture conversion skipped: FFmpeg swscale is not available on WindowsStore", width, height, is_p3);
#else
    SwsContext *context = get_sws_context(cache, width, height, is_p3);
    assert(context);
]=]
[=[    assert(error == height);
}
]=]
[=[    assert(error == height);
#endif
}
]=]
[=[        sws_freeContext(context);
        yuv_conversion_cache.sws_context = nullptr;]=]
[=[#ifdef VITOX_SWSCALE_DISABLED
        vitox_swscale_disabled_hit(VITOX_SWS_UNEXPECTED_CONTEXT); // never created when compiled out
#else
        sws_freeContext(context);
#endif
        yuv_conversion_cache.sws_context = nullptr;]=])
# 0.1.1.4 (Sly Cooper: Thieves in Time black screen after its "signed out of PSN" message): the game calls
# sceMsgDialogInit every frame for its next dialog while the previous one is FINISHED but not terminated (its one early
# sceMsgDialogTerm came while that dialog was still RUNNING). Upstream answers BUSY forever. A finished, unterminated
# message dialog is now terminated by the next sceMsgDialogInit (its result is no longer readable after a new Init anyway).
vitox_substitute(vita3k/modules/SceCommonDialog/SceCommonDialog.cpp vx_SceCommonDialog.cpp
[=[EXPORT(int, sceMsgDialogInit, const Ptr<SceMsgDialogParam> param) {
    TRACY_FUNC(sceMsgDialogInit, param);
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);
]=]
[=[EXPORT(int, sceMsgDialogInit, const Ptr<SceMsgDialogParam> param) {
    TRACY_FUNC(sceMsgDialogInit, param);
    if (emuenv.common_dialog.type == MESSAGE_DIALOG && emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_FINISHED) {
        std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
        LOG_INFO("Vitox msg dialog: previous message dialog finished (result {}, button {}) but not terminated - terminated by the new sceMsgDialogInit",
            static_cast<int>(emuenv.common_dialog.result), static_cast<int>(emuenv.common_dialog.msg.status));
        emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_NONE;
        emuenv.common_dialog.type = NO_DIALOG;
    }
    if (emuenv.common_dialog.type != NO_DIALOG)
        return RET_ERROR(SCE_COMMON_DIALOG_ERROR_BUSY);
    if (const SceMsgDialogParam *vp = param.get(emuenv.mem))
        LOG_INFO("Vitox msg dialog: Init mode {} thread {}", static_cast<int>(vp->mode), thread_id);
]=])
# 0.2.0.1 (Sly Cooper: Thieves in Time endless "signed out of PSN" message): the game calls sceNpCheckCallback every
# frame, and upstream ran every service-state callback on every call. Each SIGNED_OUT delivery made the game open its
# notice again (890 sceNpCheckCallback = 890 sceMsgDialogInit in 30 s). The Vita reports a state change once, so each
# registered callback now gets the current state once, then only when it changes.
vitox_substitute(vita3k/modules/SceNpManager/SceNpManager.cpp vx_SceNpManager.cpp
[=[#include <util/tracy.h>
]=]
[=[#include <util/tracy.h>

// Vitox 0.2.0.1: last service state delivered to each registered callback (key = callback id)
static std::mutex vitox_np_delivered_mutex;
static std::map<int, int> vitox_np_delivered;
]=]
[=[    for (auto &[_, np_callback] : emuenv.np.cbs) {
        thread->call_guest(np_callback.pc, { static_cast<uint32_t>(state), 0, np_callback.data });
    }
]=]
[=[    for (auto &[vitox_cid, np_callback] : emuenv.np.cbs) {
        {
            std::lock_guard<std::mutex> vitox_lock(vitox_np_delivered_mutex);
            const auto vitox_it = vitox_np_delivered.find(vitox_cid);
            if (vitox_it != vitox_np_delivered.end() && vitox_it->second == static_cast<int>(state))
                continue;
            vitox_np_delivered[vitox_cid] = static_cast<int>(state);
        }
        LOG_INFO("Vitox NP: service state {} delivered to callback {} (once per change)", static_cast<int>(state), vitox_cid);
        thread->call_guest(np_callback.pc, { static_cast<uint32_t>(state), 0, np_callback.data });
    }
]=]
[=[    emuenv.np.cbs.emplace(cid, sceNpServiceStateCallback);
]=]
[=[    emuenv.np.cbs.emplace(cid, sceNpServiceStateCallback);
    {
        std::lock_guard<std::mutex> vitox_lock(vitox_np_delivered_mutex);
        vitox_np_delivered.erase(cid); // a new registration gets the current state on the next sceNpCheckCallback
    }
]=]
[=[    if (emuenv.np.state_cb_id) {
        emuenv.np.cbs.erase(emuenv.np.state_cb_id);
]=]
[=[    if (emuenv.np.state_cb_id) {
        {
            std::lock_guard<std::mutex> vitox_lock(vitox_np_delivered_mutex);
            vitox_np_delivered.erase(emuenv.np.state_cb_id);
        }
        emuenv.np.cbs.erase(emuenv.np.state_cb_id);
]=])
set_property(SOURCE "${CMAKE_BINARY_DIR}/vitox-patched/vx_SceNpManager.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${VITA3K}/vita3k/modules/SceNpManager")
vitox_substitute(vita3k/renderer/src/vulkan/surface_cache.cpp m6c_surface_cache.cpp
# 0.6.0.2: the R8 stencil copies belong to one game session. As a function static they outlived the device: 2 allocations stayed
# behind per session, and a later session whose surface had the same address and size would have used a dead device's image.
[=[void VKSurfaceCache::cleanup() {
]=]
[=[struct VitoxStencilR8 {
    std::unique_ptr<vkutil::Image> img;
    std::unique_ptr<vkutil::Buffer> buf;
    uint32_t w = 0, h = 0;
    uint64_t scene = ~0ull;
};
static std::map<const DepthStencilSurfaceCacheInfo *, VitoxStencilR8> vitox_r8; // Vitox 0.6.0.2: emptied by cleanup()

void VKSurfaceCache::cleanup() {
    vitox_r8.clear();
]=]
[=[    if (is_same_image || (start_sourced_line != 0) || (start_x != 0) || (info.width != width) || (info.height != height) || (info.format != base_format)) {
]=]
[=[    if (is_same_image || (start_sourced_line != 0) || (start_x != 0) || (info.width != width) || (info.height != height) || (info.format != base_format)) {
        // Vitox 0.2.0.70 (speckles and rainbow patches at internal resolutions above 1x, seen in a deferred-lighting
        // game): a render target with 8-byte pixels is read back as a texture of 4-byte texels that is twice as wide,
        // through two views (byte offset 0 = first word of each pixel, byte offset 4 = second word), point sampled at
        // the centre of the even guest texels. Upscaled by m, that centre falls exactly on the boundary between the two
        // words of a host pixel, so the sampler picked either word at random. The coordinates are moved by (m - 1) / 2
        // host texels onto the centre of the wanted word (no change at 1x). Mode 32 = opposite direction, 33 = no shift.
        if (bytes_per_pixel_in_store == 2 * bytes_per_pixel_requested && state.res_multiplier > 1.0f && width > 0 && vitox_texdiag_mode != 33)
            texture_viewport->offset.first = (state.res_multiplier - 1.0f) * (vitox_texdiag_mode == 32 ? -0.5f : 0.5f) / static_cast<float>(width);
]=]
[=[                .setBufferOffset(start_x * bytes_per_pixel_requested)
]=]
[=[                // Vitox 0.2.0.70: a view that starts inside a wider store pixel (the second word, see above) starts that many
                // BYTES into the upscaled store pixel; scaling the texel offset skipped a whole host pixel at 2x
                .setBufferOffset(bytes_per_pixel_in_store > bytes_per_pixel_requested
                        ? static_cast<uint32_t>(((data_delta % stride_bytes) / bytes_per_pixel_in_store) * state.res_multiplier) * bytes_per_pixel_in_store + (data_delta % stride_bytes) % bytes_per_pixel_in_store
                        : start_x * bytes_per_pixel_requested)
]=]
[=[    if (state.features.use_texture_viewport && base_format == info.format) {
]=]
[=[    // Vitox 0.2.0.69 (Killzone Mercenary "smushed" glow around text): a small CLAMP-addressed texture that is a window
    // into a larger render target (each glyph cell of the font atlas, blurred one by one into the glow atlas) must clamp
    // at ITS OWN edges. The texture viewport only offsets the coordinates into the whole surface, so the blur taps that
    // leave the cell sampled the neighbouring glyphs. Such textures get their own cropped copy (real sampler clamp).
    const bool vitox_crop_clamped = texture.uaddr_mode == SCE_GXM_TEXTURE_ADDR_CLAMP && texture.vaddr_mode == SCE_GXM_TEXTURE_ADDR_CLAMP
        && original_width <= 128 && original_height <= 128
        && (start_x != 0 || start_sourced_line != 0 || original_width < info.original_width || original_height < info.original_height);
    if (state.features.use_texture_viewport && base_format == info.format && !vitox_crop_clamped) {
]=]
[=[ColorSurfaceCacheInfo *VKSurfaceCache::perform_surface_sync() {
]=]
[=[// Vitox 0.2.0.53 (Killzone Mercenary auto-exposure): with memory mapping off (Dozen has no bufferDeviceAddress) nothing
// ever writes rendered pixels back to guest memory, so sceGxmTransferDownscale of a render target scaled zeros. The game
// reduces a 384x64 strip of a render target to 24x4 every frame to measure scene brightness; with zeros it saw a black
// scene and pushed exposure to the maximum. The source region is now read back from the GPU image: the copy issued for
// one call is written to guest memory at the next call for the same region (one frame late, no GPU wait in the frame);
// only the very first call waits. Upscaled surfaces are box-filtered back to guest resolution on the CPU.
namespace {
struct VitoxRegionReadback {
    vkutil::Buffer buffer;
    vk::Fence fence;
    vk::CommandBuffer cmd;
    bool pending = false;
    uint32_t gpu_w = 0, gpu_h = 0, mul = 1;
    vk::ComponentSwizzle swizzle_r = vk::ComponentSwizzle::eR;
};
std::map<uint64_t, std::unique_ptr<VitoxRegionReadback>> vitox_region_readbacks;
} // namespace

// Vitox 0.2.0.55 DIAGNOSTIC: every cached colour surface (GPU content) into one file: "VXSD", then per surface
// u32 address, gpu width, gpu height, guest width, guest height, VkFormat, byte count, then the pixels (tightly packed).
void VKSurfaceCache::vitox_dump_surfaces(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fwrite("VXSD", 1, 4, f);
    uint32_t n = 0;
    for (const auto &[addr, info] : color_address_lookup) {
        if (!info->texture.image || info->width == 0 || info->height == 0)
            continue;
        const uint32_t bpp = vk::blockSize(info->texture.format);
        const uint32_t bytes = static_cast<uint32_t>(info->width) * info->height * bpp;
        vkutil::Buffer buf(bytes);
        buf.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_mapped_alloc);
        vk::CommandBuffer cmd = vkutil::create_single_time_command(state.device, state.general_command_pool);
        const vk::BufferImageCopy region{ .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0, .imageSubresource = vkutil::color_subresource_layer,
            .imageOffset = { 0, 0, 0 }, .imageExtent = { info->width, info->height, 1 } };
        cmd.copyImageToBuffer(info->texture.image, vk::ImageLayout::eGeneral, buf.buffer, region);
        vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd);
        const uint32_t hdr[7] = { addr, info->width, info->height, info->original_width, info->original_height, static_cast<uint32_t>(info->texture.format), bytes };
        fwrite(hdr, sizeof(hdr), 1, f);
        fwrite(buf.mapped_data, 1, bytes, f);
        n++;
    }
    fclose(f);
    LOG_INFO("Vitox scenediag: dumped {} colour surfaces to {}", n, path);
}

// Vitox 0.2.0.58: the cached colour surface whose guest memory contains the address (nullptr if none)
const ColorSurfaceCacheInfo *VKSurfaceCache::vitox_find_surface(Address address, Address *base) {
    auto ite = color_address_lookup.upper_bound(address);
    if (ite == color_address_lookup.begin())
        return nullptr;
    --ite;
    if (ite->first + ite->second->total_bytes <= address)
        return nullptr;
    if (base)
        *base = ite->first;
    return ite->second;
}

bool VKSurfaceCache::vitox_read_surface_region(MemState &mem, Address address, uint32_t width, uint32_t height, uint32_t stride_bytes) {
    if (state.features.enable_memory_mapping || width == 0 || height == 0 || width > 4096 || height > 4096 || stride_bytes < width * 4)
        return false;
    auto ite = color_address_lookup.upper_bound(address);
    if (ite == color_address_lookup.begin())
        return false;
    --ite;
    ColorSurfaceCacheInfo &info = *ite->second;
    if (ite->first + info.total_bytes <= address)
        return false;
    if (info.format != SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8 || info.tiling != SurfaceTiling::Linear || info.stride_bytes != stride_bytes || !info.texture.image)
        return false;
    if (info.texture.format != vk::Format::eR8G8B8A8Unorm && info.texture.format != vk::Format::eR8G8B8A8Srgb)
        return false;
    const uint32_t delta = address - ite->first;
    const uint32_t x0 = (delta % stride_bytes) / 4, y0 = delta / stride_bytes;
    const uint32_t mul = std::max<uint32_t>(1, static_cast<uint32_t>(state.res_multiplier + 0.5f));
    if ((x0 + width) * mul > info.width || (y0 + height) * mul > info.height)
        return false;

    const uint64_t key = (static_cast<uint64_t>(address) << 32) | (static_cast<uint64_t>(width) << 16) | height;
    std::unique_ptr<VitoxRegionReadback> &slot = vitox_region_readbacks[key];
    if (!slot)
        slot = std::make_unique<VitoxRegionReadback>();
    VitoxRegionReadback &rb = *slot;

    bool wrote = false;
    const auto finish = [&]() {
        const auto result = state.device.waitForFences(rb.fence, VK_TRUE, std::numeric_limits<uint64_t>::max());
        state.device.resetFences(rb.fence);
        state.device.freeCommandBuffers(state.general_command_pool, rb.cmd);
        rb.pending = false;
        if (result != vk::Result::eSuccess || rb.gpu_w != width * rb.mul || rb.gpu_h != height * rb.mul || !rb.buffer.mapped_data)
            return;
        const uint8_t *src = static_cast<const uint8_t *>(rb.buffer.mapped_data);
        uint8_t *dst = Ptr<uint8_t>(address).get(mem);
        const uint32_t m = rb.mul, div = m * m;
        for (uint32_t y = 0; y < height; y++) {
            uint8_t *row = dst + static_cast<size_t>(y) * stride_bytes;
            for (uint32_t x = 0; x < width; x++) {
                uint32_t acc[4] = { 0, 0, 0, 0 };
                for (uint32_t sy = 0; sy < m; sy++) {
                    const uint8_t *p = src + (static_cast<size_t>(y * m + sy) * rb.gpu_w + static_cast<size_t>(x) * m) * 4;
                    for (uint32_t sx = 0; sx < m; sx++, p += 4) {
                        acc[0] += p[0];
                        acc[1] += p[1];
                        acc[2] += p[2];
                        acc[3] += p[3];
                    }
                }
                const uint8_t c[4] = { static_cast<uint8_t>((acc[0] + div / 2) / div), static_cast<uint8_t>((acc[1] + div / 2) / div),
                    static_cast<uint8_t>((acc[2] + div / 2) / div), static_cast<uint8_t>((acc[3] + div / 2) / div) };
                uint8_t *o = row + static_cast<size_t>(x) * 4;
                switch (rb.swizzle_r) { // same byte orders as perform_post_surface_sync
                case vk::ComponentSwizzle::eB: // BGRA
                    o[0] = c[2], o[1] = c[1], o[2] = c[0], o[3] = c[3];
                    break;
                case vk::ComponentSwizzle::eA: // ABGR
                    o[0] = c[3], o[1] = c[2], o[2] = c[1], o[3] = c[0];
                    break;
                case vk::ComponentSwizzle::eG: // ARGB
                    o[0] = c[3], o[1] = c[0], o[2] = c[1], o[3] = c[2];
                    break;
                default:
                    o[0] = c[0], o[1] = c[1], o[2] = c[2], o[3] = c[3];
                    break;
                }
            }
        }
        wrote = true;
    };
    if (rb.pending)
        finish(); // last frame's copy

    const vk::DeviceSize bytes = static_cast<vk::DeviceSize>(width) * mul * height * mul * 4;
    if (!rb.buffer.buffer || rb.buffer.size < bytes) {
        if (rb.buffer.buffer)
            state.frame().destroy_queue.add_buffer(rb.buffer);
        rb.buffer = vkutil::Buffer(bytes);
        rb.buffer.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_mapped_alloc);
    }
    if (!rb.fence)
        rb.fence = state.device.createFence({});
    rb.cmd = vkutil::create_single_time_command(state.device, state.general_command_pool);
    const vk::BufferImageCopy region{ .bufferOffset = 0, .bufferRowLength = 0, .bufferImageHeight = 0, .imageSubresource = vkutil::color_subresource_layer,
        .imageOffset = { static_cast<int32_t>(x0 * mul), static_cast<int32_t>(y0 * mul), 0 }, .imageExtent = { width * mul, height * mul, 1 } };
    rb.cmd.copyImageToBuffer(info.texture.image, vk::ImageLayout::eGeneral, rb.buffer.buffer, region);
    rb.cmd.end();
    vk::SubmitInfo submit_info{};
    submit_info.setCommandBuffers(rb.cmd);
    state.general_queue.submit(submit_info, rb.fence);
    rb.pending = true;
    rb.gpu_w = width * mul;
    rb.gpu_h = height * mul;
    rb.mul = mul;
    rb.swizzle_r = info.swizzle.r;
    if (!wrote)
        finish(); // first use of this region: nothing older to write, wait for this copy
    return wrote;
}

ColorSurfaceCacheInfo *VKSurfaceCache::perform_surface_sync() {
]=]
[=[        } else {
            casted->texture.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
        }
]=]
[=[        } else {
            casted->texture.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
            // Vitox 0.2.0.51: a reused cast copy is discarded, so its uncovered part is undefined again - clear it too
            vk::ClearColorValue vitox_black{ std::array<float, 4>({ 0.0f, 0.0f, 0.0f, 0.0f }) };
            cmd_buffer.clearColorImage(casted->texture.image, vk::ImageLayout::eTransferDstOptimal, vitox_black, vkutil::color_subresource_range);
        }
]=]
"${_m6c_sws_inc_sc}" "${_m6c_sws_inc_sc_new}"
[=[#include <util/vector_utils.h>
]=]
[=[#include <util/vector_utils.h>
extern int vitox_texdiag_mode; // Vitox 0.2.0.7 DIAGNOSTIC (m9a6_texture_cache.cpp): mode 5 paints new surfaces magenta
#include <atomic>
extern std::atomic<int> vitox_scene_diag_frames; // Vitox 0.2.0.53 DIAGNOSTIC (m6c_transfer.cpp)
#include <set> // Vitox 0.2.0.20 DIAGNOSTIC
]=]
[=[    if (*ite->second->dirty)
        // Guest wrote to the surface backing memory since it was rendered, so GPU data is stale.
        return std::nullopt;

    const vk::ComponentMapping swizzle = texture::translate_swizzle(gxm::get_format(texture));
]=]
[=[    // Vitox 0.3.0.4: the dirty check moved below the alias search
    const vk::ComponentMapping swizzle = texture::translate_swizzle(gxm::get_format(texture));
]=]
[=[    overlap = (overlap && (ite->first + ite->second->total_bytes) > address);

    if (!overlap)
        return std::nullopt;
]=]
[=[    overlap = (overlap && (ite->first + ite->second->total_bytes) > address);
    if (!overlap && ite != color_address_lookup.end() && ite->first <= address) {
        // Vitox 0.3.0.5 (LittleBigPlanet, see the 0.3.0.4 alias search below): the surface with the highest start address
        // can END before the texture while an earlier, larger surface still covers it (the post-process atlas around the
        // shadow map). Take the closest earlier surface that covers the address; the alias search below checks the rest.
        auto vitox_it = ite;
        for (int vitox_steps = 0; vitox_it != color_address_lookup.begin() && vitox_steps < 64; ++vitox_steps) {
            --vitox_it;
            if (vitox_it->first + vitox_it->second->total_bytes > address) {
                ite = vitox_it;
                overlap = true;
                break;
            }
        }
    }

    if (!overlap)
        return std::nullopt;
]=]
[=[    uint32_t total_surface_size = stride_bytes * original_height;

    ColorSurfaceCacheInfo &info = *ite->second;
]=]
[=[    uint32_t total_surface_size = stride_bytes * original_height;

    // Vitox 0.3.0.4 (LittleBigPlanet PS Vita grey screen, upstream issue 3288): surfaces can alias. The game renders its
    // post-process atlas (768x1024 RGBA8) over memory that also holds its 768x768 16-bit shadow map, then reads atlas
    // windows back as linear-strided textures. The lookup above only takes the surface with the highest start address
    // (the shadow map): stride mismatch -> served from guest memory, which the GPU never wrote (no memory mapping here;
    // desktop Vita3K maps surfaces to guest memory, which hid this), so the composite read white. Look further down
    // for a clean surface that also covers the texture with the same tiling and byte stride, rendered no earlier.
    if (ite->second->tiling != tiling || ite->second->stride_bytes != stride_bytes || *ite->second->dirty) {
        auto vitox_it = ite;
        for (int vitox_steps = 0; vitox_it != color_address_lookup.begin() && vitox_steps < 64; ++vitox_steps) {
            --vitox_it;
            const ColorSurfaceCacheInfo &c = *vitox_it->second;
            if (vitox_it->first + c.total_bytes > address && !*c.dirty && c.tiling == tiling && c.stride_bytes == stride_bytes
                && (*ite->second->dirty || c.last_frame_rendered >= ite->second->last_frame_rendered)) {
                static int vitox_alias_logged = 0;
                if (vitox_alias_logged < 16 && ++vitox_alias_logged)
                    LOG_INFO("Vitox 0.3.0.4 alias: tex 0x{:08X} stride {} -> surface 0x{:08X} {}x{} (instead of 0x{:08X} stride {})", address, stride_bytes,
                        vitox_it->first, c.original_width, c.original_height, ite->first, ite->second->stride_bytes);
                ite = vitox_it;
                break;
            }
        }
    }
    if (*ite->second->dirty)
        // Guest wrote to the surface backing memory since it was rendered, so GPU data is stale.
        return std::nullopt;

    ColorSurfaceCacheInfo &info = *ite->second;
    { // Vitox 0.2.0.20 DIAGNOSTIC: each distinct texture served from (or compared against) a colour surface, once
        static std::set<uint64_t> vitox_seen;
        const uint64_t vitox_key = (static_cast<uint64_t>(address) << 24) ^ (static_cast<uint64_t>(base_format) << 8) ^ (original_width << 12) ^ original_height;
        if (original_width >= 64 && vitox_seen.size() < 600 && vitox_seen.insert(vitox_key).second)
            LOG_INFO("Vitox surftex: tex 0x{:08X} {}x{} cfmt 0x{:X} type {} tiling {} stride {} | surface 0x{:08X} {}x{} fmt 0x{:X} tiling {} stride {} bytes {}",
                address, original_width, original_height, static_cast<uint32_t>(base_format), static_cast<uint32_t>(texture.texture_type()), static_cast<int>(tiling), stride_bytes,
                ite->first, info.original_width, info.original_height, static_cast<uint32_t>(info.format), static_cast<int>(info.tiling), info.stride_bytes, info.total_bytes);
    }
    if (::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0) { // Vitox 0.2.0.53 DIAGNOSTIC window
        const VKContext *vitox_c = reinterpret_cast<VKContext *>(state.context);
        const uint32_t vitox_d = address - ite->first;
        LOG_INFO("Vitox scenediag: SURFTEX scene {} tex 0x{:08X} {}x{} at {},{} of surface 0x{:08X} {}x{} | same image {} | dirty {} | last rendered frame {}",
            vitox_c->scene_timestamp, address, original_width, original_height, stride_bytes ? (vitox_d % stride_bytes) / 4 : 0, stride_bytes ? vitox_d / stride_bytes : 0,
            ite->first, info.original_width, info.original_height,
            (vitox_c->current_color_view == info.texture.view), *info.dirty, info.last_frame_rendered);
    }
]=]
[=[    vk::ClearColorValue clear_color{ std::array<float, 4>({ 0.0f, 0.0f, 0.0f, 0.0f }) };
]=]
[=[    vk::ClearColorValue clear_color{ vitox_texdiag_mode == 5 ? std::array<float, 4>({ 1.0f, 0.0f, 1.0f, 1.0f }) : std::array<float, 4>({ 0.0f, 0.0f, 0.0f, 0.0f }) };
]=]
[=[            casted->texture.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
]=]
[=[            casted->texture.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
            { // Vitox 0.2.0.7 DIAGNOSTIC mode 5: magenta. 0.2.0.50: otherwise black - the part of a cast copy the source
                // surface does not cover was left uninitialised (Dozen images hold old memory): Killzone's blur showed a band of
                // coloured garbage along the top edge, Uncharted bands at the top and bottom
                vk::ClearColorValue vitox_mg{ vitox_texdiag_mode == 5 ? std::array<float, 4>({ 1.0f, 0.0f, 1.0f, 1.0f }) : std::array<float, 4>({ 0.0f, 0.0f, 0.0f, 0.0f }) };
                cmd_buffer.clearColorImage(casted->texture.image, vk::ImageLayout::eTransferDstOptimal, vitox_mg, vkutil::color_subresource_range);
            }
]=]
[=[    return format != SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10;
}]=]
[=[    return format != SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10
        && format != SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4; // Vitox 0.1.1.3: stored as RGBA8 (gxm_to_vulkan), no 16-bit write-back
}]=]
[=[    image.init_image(surface_usages, vkutil::default_comp_mapping, image_create_flags, image_info_pNext, info_added.mip_levels);
]=]
[=[    // Vitox 0.1.1.2 (Killzone Mercenary render-thread abort in init_image): a failed colour-surface creation threw out of
    // the render thread. Log the shape and the Vulkan result, then retry with only the usages a surface needs.
    try {
        image.init_image(surface_usages, vkutil::default_comp_mapping, image_create_flags, image_info_pNext, info_added.mip_levels);
    } catch (const std::exception &vitox_e) {
        static uint32_t vitox_fail_logs = 0;
        if (vitox_fail_logs++ < 32)
            LOG_ERROR("Vitox surface: colour image {}x{} (guest {}x{} stride {} x{}) {} usage {} flags {} FAILED: {} | cached colour surfaces {}",
                width, height, original_width, original_height, color->strideInPixels, state.res_multiplier, vk::to_string(vk_format),
                vk::to_string(surface_usages), vk::to_string(image_create_flags), vitox_e.what(), color_address_lookup.size());
        const vk::ImageUsageFlags vitox_min = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;
        image.init_image(vitox_min, vkutil::default_comp_mapping, image_create_flags, image_info_pNext, info_added.mip_levels);
        if (vitox_fail_logs <= 32)
            LOG_ERROR("Vitox surface: retry with usage {} OK", vk::to_string(vitox_min));
    }
]=]
[=[ColorSurfaceCacheInfo::~ColorSurfaceCacheInfo() {
    sws_freeContext(sws_context);
}]=]
[=[ColorSurfaceCacheInfo::~ColorSurfaceCacheInfo() {
#ifdef VITOX_SWSCALE_DISABLED
    if (sws_context)
        vitox_swscale_disabled_hit(VITOX_SWS_UNEXPECTED_CONTEXT); // never created when compiled out
#else
    sws_freeContext(sws_context);
#endif
}]=]
[=[        if (!surface->sws_context) {
            const AVPixelFormat dst_fmt = is_swizzle_identity ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_BGR24;]=]
[=[#ifdef VITOX_SWSCALE_DISABLED
        // Vitox M6C: swscale compiled out - the 24-bit surface is NOT written back to guest memory.
        (void)is_swizzle_identity;
        vitox_swscale_disabled_hit(VITOX_SWS_SURFACE_SYNC_RGB24);
        LOG_ERROR("Vitox: {}x{} 24-bit colour surface sync skipped: FFmpeg swscale is not available on WindowsStore", surface->original_width, surface->original_height);
        return;
#else
        if (!surface->sws_context) {
            const AVPixelFormat dst_fmt = is_swizzle_identity ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_BGR24;]=]
[=[        sws_scale(surface->sws_context, reinterpret_cast<const uint8_t *const *>(&surface->copy_buffer->mapped_data), &src_stride, 0, surface->original_height, &pixels, &dst_stride);
        return;]=]
[=[        sws_scale(surface->sws_context, reinterpret_cast<const uint8_t *const *>(&surface->copy_buffer->mapped_data), &src_stride, 0, surface->original_height, &pixels, &dst_stride);
        return;
#endif]=]
[=[vk::ImageView VKSurfaceCache::sourcing_color_surface_for_presentation(Ptr<const void> address, uint32_t pitch, Viewport &viewport) {
]=]
[=[#ifdef VITOX_DIAG_M7B
// Vitox M7B.5 DIAGNOSTIC (read-only, VITOX_UWP): checkpoint A - every cached colour surface, its key/size/format and
// three pixels read back with vkCmdCopyImageToBuffer (same method and General-layout assumption as dump_frame below).
// Called at sample presentation lookups only; nothing here changes the cache, the surfaces or the lookup result.
static bool vitox_m7b5_sample(uint64_t n) { return n <= 3 || n == 60 || n == 600 || n == 2000; }
static void vitox_m7b5_dump_surfaces(VKState &state, const std::map<Address, ColorSurfaceCacheInfo *> &lookup, Address addr, uint32_t pitch,
    const Viewport &vp, uint64_t n) {
    LOG_INFO("Vitox [M7B.5] A lookup #{}: requested fb 0x{:08X} pitch {} viewport {}x{} | res_multiplier {} | colour surfaces cached {}", n, addr, pitch,
        vp.width, vp.height, state.res_multiplier, lookup.size());
    // the same decision sourcing_color_surface_for_presentation takes, with its reason
    const char *predicted = "HIT";
    auto ite = lookup.upper_bound(addr);
    if (ite == lookup.begin())
        predicted = "MISS: no cached colour surface at or below the address";
    else {
        --ite;
        const ColorSurfaceCacheInfo &info = *ite->second;
        if (info.data.address() + info.total_bytes <= addr)
            predicted = "MISS: closest surface below does not overlap the address";
        else if (info.stride_bytes != pitch * 4)
            predicted = "MISS: surface stride_bytes != pitch*4";
        else if (((addr - ite->first) % (pitch * 4)) != 0)
            predicted = "MISS: address not on a surface line boundary";
    }
    LOG_INFO("Vitox [M7B.5] A lookup #{}: predicted presentation lookup -> {}", n, predicted);
    unsigned k = 0;
    for (const auto &[key, info] : lookup) {
        if (k++ >= 6)
            break;
        const uint32_t w = info->width, h = info->height;
        LOG_INFO("Vitox [M7B.5] A surface[{}]: key 0x{:08X} data 0x{:08X} total_bytes {} | {}x{} (original {}x{}) stride_bytes {} | gxm format 0x{:X} vk format {} "
                 "| VkImage {} layout {} | tiling {} | last_frame_rendered {} | need_surface_sync {}",
            k - 1, key, info->data.address(), info->total_bytes, w, h, info->original_width, info->original_height, info->stride_bytes,
            static_cast<uint32_t>(info->format), static_cast<int>(info->texture.format), static_cast<void *>(static_cast<VkImage>(info->texture.image)),
            static_cast<int>(info->texture.layout), static_cast<int>(info->tiling), info->last_frame_rendered,
            info->need_surface_sync ? (*info->need_surface_sync ? 1 : 0) : -1);
        if (!info->texture.image || w < 8 || h < 8)
            continue;
        const int32_t px[3][2] = { { static_cast<int32_t>(w / 2), static_cast<int32_t>(h / 2) }, { 4, 4 }, { static_cast<int32_t>(w / 2), static_cast<int32_t>(h / 4) } };
        vkutil::Buffer temp_buff(3 * 4);
        temp_buff.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_mapped_alloc);
        vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(state.device, state.general_command_pool);
        vk::BufferImageCopy regions[3];
        for (int i = 0; i < 3; i++)
            regions[i] = vk::BufferImageCopy{ .bufferOffset = static_cast<vk::DeviceSize>(i * 4), .bufferRowLength = 0, .bufferImageHeight = 0,
                .imageSubresource = vkutil::color_subresource_layer, .imageOffset = { px[i][0], px[i][1], 0 }, .imageExtent = { 1, 1, 1 } };
        cmd_buffer.copyImageToBuffer(info->texture.image, vk::ImageLayout::eGeneral, temp_buff.buffer, 3, regions);
        vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd_buffer); // waitIdle, as dump_frame
        uint32_t v[3];
        memcpy(v, temp_buff.mapped_data, sizeof(v));
        LOG_INFO("Vitox [M7B.5] A surface[{}] readback: centre({},{})=0x{:08X} corner({},{})=0x{:08X} upper({},{})=0x{:08X}", k - 1, px[0][0], px[0][1], v[0],
            px[1][0], px[1][1], v[1], px[2][0], px[2][1], v[2]);
    }
}
static uint64_t vitox_m7b5_lookups = 0;
#endif
vk::ImageView VKSurfaceCache::sourcing_color_surface_for_presentation(Ptr<const void> address, uint32_t pitch, Viewport &viewport) {
#ifdef VITOX_DIAG_M7B
    if (vitox_m7b5_sample(++vitox_m7b5_lookups))
        vitox_m7b5_dump_surfaces(state, color_address_lookup, address.address(), pitch, viewport, vitox_m7b5_lookups);
#endif
]=]
# M9A.10 (0.0.24.134): stencil-as-texture through an R8_UNORM copy (see the comment in the inserted code)
[=[    const bool is_stencil = can_be_stencil;

    const uint32_t delta_samples = (address - surface_address) / bytes_per_sample;
    uint32_t delta_col_samples = delta_samples % stride_samples;
    uint32_t delta_row_samples = delta_samples / stride_samples;
]=]
[=[    const bool is_stencil = can_be_stencil;

    const uint32_t delta_samples = (address - surface_address) / bytes_per_sample;
    uint32_t delta_col_samples = delta_samples % stride_samples;
    uint32_t delta_row_samples = delta_samples / stride_samples;
#ifdef VITOX_UWP
    if (is_stencil) { // 0.0.24.134 R8 stencil copy (off .134-.183); 0.0.24.184 ON (kept in the 0.0.24.196 character fix build)
        // Vitox M9A.10 (0.0.24.134): a GXM U8 texture over a stencil surface means stencil/255. The upstream stencil view is
        // an integer (S8) view read by a float sampler: undefined on D3D12 (dzn: X32_TYPELESS_G8X24_UINT). Gravity Rush's
        // tone-map pass branches on it (u_txMainStencil). Copy the stencil plane into an R8_UNORM image once per scene instead.
        VitoxStencilR8 &r8 = vitox_r8[found_info];
        const uint32_t sw = std::min<uint32_t>(width, cached_info.texture.width - delta_col_samples * state.res_multiplier);
        const uint32_t sh = std::min<uint32_t>(height, cached_info.texture.height - delta_row_samples * state.res_multiplier);
        if (!r8.img || r8.w != sw || r8.h != sh) {
            if (r8.img) { // 0.6.0.2: frames in flight may still read the previous pair
                state.frame().destroy_queue.add_image(*r8.img);
                state.frame().destroy_queue.add_buffer(*r8.buf);
            }
            r8.img = std::make_unique<vkutil::Image>(sw, sh, vk::Format::eR8Unorm);
            r8.img->init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst);
            // 0.5.0.61: rows padded to D3D12's 256-byte copy pitch. With an unaligned pitch (sw bytes) Dozen splits both copies
            // into one CopyTextureRegion per row on devices without UnrestrictedBufferTextureCopyPitch (Xbox One X): ~1000 copies
            // per scene took ~70% of the render thread in Gravity Rush.
            r8.buf = std::make_unique<vkutil::Buffer>(static_cast<vk::DeviceSize>(align(sw, 256u)) * sh);
            r8.buf->init_buffer(vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc);
            r8.w = sw;
            r8.h = sh;
            r8.scene = ~0ull;
            static unsigned vitox_r8_logged = 0;
            if (vitox_r8_logged++ < 16) {
                fprintf(stderr, "[vitox-stencil] R8 copy of stencil surface 0x%08x for texture 0x%08x %ux%u\n", surface_address, address, sw, sh);
                fflush(stderr);
            }
        }
        const uint64_t vitox_scene_ts = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;
        if (r8.scene != vitox_scene_ts) {
            r8.scene = vitox_scene_ts;
            vk::CommandBuffer cmd = reinterpret_cast<VKContext *>(state.context)->prerender_cmd;
            const vkutil::ImageLayout vitox_old_layout = cached_info.texture.layout;
            cached_info.texture.transition_to(cmd, vkutil::ImageLayout::TransferSrc, vkutil::ds_subresource_range);
            vk::ImageSubresourceLayers st = vkutil::color_subresource_layer;
            st.aspectMask = vk::ImageAspectFlagBits::eStencil;
            const vk::BufferImageCopy to_buf{ .bufferOffset = 0, .bufferRowLength = align(sw, 256u), .bufferImageHeight = sh, .imageSubresource = st,
                .imageOffset = { static_cast<int32_t>(delta_col_samples * state.res_multiplier), static_cast<int32_t>(delta_row_samples * state.res_multiplier), 0 },
                .imageExtent = { sw, sh, 1 } };
            cmd.copyImageToBuffer(cached_info.texture.image, vk::ImageLayout::eTransferSrcOptimal, r8.buf->buffer, to_buf);
            if (vitox_old_layout != vkutil::ImageLayout::Undefined)
                cached_info.texture.transition_to(cmd, vitox_old_layout, vkutil::ds_subresource_range);
            const vk::MemoryBarrier mb{ .srcAccessMask = vk::AccessFlagBits::eTransferWrite, .dstAccessMask = vk::AccessFlagBits::eTransferRead };
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer, {}, mb, {}, {});
            r8.img->transition_to_discard(cmd, vkutil::ImageLayout::TransferDst);
            const vk::BufferImageCopy to_img{ .bufferOffset = 0, .bufferRowLength = align(sw, 256u), .bufferImageHeight = sh, .imageSubresource = vkutil::color_subresource_layer,
                .imageOffset = { 0, 0, 0 }, .imageExtent = { sw, sh, 1 } };
            cmd.copyBufferToImage(r8.buf->buffer, r8.img->image, vk::ImageLayout::eTransferDstOptimal, to_img);
            r8.img->transition_to(cmd, vkutil::ImageLayout::SampledImage);
        }
        if (state.features.use_texture_viewport) {
            texture_viewport->offset = { 0.0f, 0.0f };
            texture_viewport->ratio = { 1.0f, 1.0f };
        }
        return TextureLookupResult{ r8.img->view, vkutil::ImageLayout::SampledImage, vk::Format::eR8Unorm };
    }
#endif
]=]
[=[            casted->texture.transition_to(cmd_buffer, vkutil::ImageLayout::SampledImage);]=]
[=[            casted->texture.transition_to(cmd_buffer, vitox_texdiag_mode == 22 ? vkutil::ImageLayout::ColorAttachmentReadWrite : vkutil::ImageLayout::SampledImage); // Vitox 0.3.2.9 DIAGNOSTIC: 22 = layout before upstream 0d36cee3]=])
vitox_substitute(vita3k/renderer/src/transfer.cpp m6c_transfer.cpp
# upstream-sync: overlapping LINEAR copies are handled upstream now (Vitox 0.2.0.31 port dropped)
[=[namespace renderer {
]=]
[=[#include <cstring>
#include <vector>

namespace renderer {
]=]
"${_m6c_sws_inc}" "${_m6c_sws_inc_new}"
[=[            // use ffmpeg with the avg filter
            SwsContext *ctx = sws_getContext(src->width, src->height, pixel_fmt, dst->width, dst->height, pixel_fmt, SWS_AREA, nullptr, nullptr, nullptr);
            if (ctx == nullptr) {
                LOG_ERROR("Failed to get ffmpeg context for format 0x{:0X}", fmt::underlying(src->format));
            } else {
                sws_scale(ctx, &src_ptr, &src->stride, 0, src->height, &dst_ptr, &dst->stride);
                sws_freeContext(ctx);
            }
]=]
[=[#ifdef VITOX_SWSCALE_DISABLED
            // Vitox M6C: swscale compiled out - same outcome as upstream's "no ffmpeg context" path: logged, NOT scaled.
            vitox_swscale_disabled_hit(VITOX_SWS_TRANSFER_DOWNSCALE);
            LOG_ERROR("Vitox: transfer downscale for format 0x{:0X} skipped: FFmpeg swscale is not available on WindowsStore", fmt::underlying(src->format));
#else
            // use ffmpeg with the avg filter
            SwsContext *ctx = sws_getContext(src->width, src->height, pixel_fmt, dst->width, dst->height, pixel_fmt, SWS_AREA, nullptr, nullptr, nullptr);
            if (ctx == nullptr) {
                LOG_ERROR("Failed to get ffmpeg context for format 0x{:0X}", fmt::underlying(src->format));
            } else {
                // Vitox 0.1.1.11 compat (Killzone Mercenary crash, access violation in ff_sws_slice_worker): swscale's SIMD
                // paths read (and may write) past the end of the last row, and a guest image can end exactly at an unmapped
                // page. Scale between padded host copies; only the image rows themselves touch guest memory.
                const size_t vitox_bpp = gxm::get_bits_per_pixel(src->format) / 8;
                const size_t vitox_ss = static_cast<size_t>(src->stride), vitox_ds = static_cast<size_t>(dst->stride);
                const size_t vitox_srow = std::min<size_t>(vitox_ss, static_cast<size_t>(src->width) * vitox_bpp);
                const size_t vitox_drow = std::min<size_t>(vitox_ds, static_cast<size_t>(dst->width) * vitox_bpp);
                std::vector<uint8_t> vitox_sbuf(vitox_ss * src->height + 256), vitox_dbuf(vitox_ds * dst->height + 256);
                for (size_t y = 0; y < src->height; y++)
                    memcpy(vitox_sbuf.data() + y * vitox_ss, src_ptr + y * vitox_ss, vitox_srow);
                uint8_t *vitox_sp = vitox_sbuf.data();
                uint8_t *vitox_dp = vitox_dbuf.data();
                int vitox_sstride = src->stride, vitox_dstride = dst->stride;
                sws_scale(ctx, &vitox_sp, &vitox_sstride, 0, src->height, &vitox_dp, &vitox_dstride);
                for (size_t y = 0; y < dst->height; y++)
                    memcpy(dst_ptr + y * vitox_ds, vitox_dbuf.data() + y * vitox_ds, vitox_drow);
                sws_freeContext(ctx);
            }
#endif
]=]
[=[    downscale_operation();
}
]=]
[=[    // Vitox 0.2.0.53: the source may be a render target that only exists on the GPU (see vitox_read_surface_region);
    // texdiag 30 = old behaviour (guest memory as is)
    if (renderer.current_backend == Backend::Vulkan && !renderer.features.enable_memory_mapping && ::vitox_texdiag_mode != 30
        && src->stride > 0 && gxm::get_bits_per_pixel(src->format) == 32)
        dynamic_cast<vulkan::VKState &>(renderer).surface_cache.vitox_read_surface_region(mem, src->address.address(), src->width, src->height, src->stride);
    { // Vitox 0.2.0.53 DIAGNOSTIC: open a 2-frame scene/draw log window once, well into 3D rendering
        static uint32_t vitox_calls = 0;
        (void)vitox_calls;
        if (::vitox_scene_diag_frames.load(std::memory_order_relaxed) > 0)
            LOG_INFO("Vitox scenediag: DOWNSCALE src 0x{:08X} {}x{} -> dst 0x{:08X} {}x{}", src->address.address(), static_cast<uint32_t>(src->width), static_cast<uint32_t>(src->height),
                dst->address.address(), static_cast<uint32_t>(dst->width), static_cast<uint32_t>(dst->height));
    }
    { // Vitox 0.2.0.52 DIAGNOSTIC: each distinct transfer downscale once - is the source a GPU colour surface, and what
        // does its guest memory hold (memory mapping is off on Xbox, so nothing writes rendered pixels back)
        static std::set<uint64_t> vitox_seen;
        const uint64_t vitox_key = (static_cast<uint64_t>(src->address.address()) << 32) | dst->address.address();
        if (renderer.current_backend == Backend::Vulkan && vitox_seen.size() < 48 && vitox_seen.insert(vitox_key).second) {
            auto &vitox_vk = dynamic_cast<vulkan::VKState &>(renderer);
            vulkan::Viewport vitox_vs{ 0, 0, static_cast<uint32_t>(src->width), static_cast<uint32_t>(src->height), 0, 0 };
            vulkan::Viewport vitox_vd{ 0, 0, static_cast<uint32_t>(dst->width), static_cast<uint32_t>(dst->height), 0, 0 };
            const bool vitox_ss = src->stride > 0 && static_cast<bool>(vitox_vk.surface_cache.sourcing_color_surface_for_presentation(src->address.cast<const void>(), src->stride / 4, vitox_vs));
            const bool vitox_ds = dst->stride > 0 && static_cast<bool>(vitox_vk.surface_cache.sourcing_color_surface_for_presentation(dst->address.cast<const void>(), dst->stride / 4, vitox_vd));
            const uint8_t *vitox_p = src->address.cast<uint8_t>().get(mem);
            const size_t vitox_row = static_cast<size_t>(src->width) * (gxm::get_bits_per_pixel(src->format) / 8);
            size_t vitox_nz_top = 0, vitox_nz_all = 0;
            for (uint32_t y = 0; y < static_cast<uint32_t>(src->height); y++)
                for (size_t x = 0; x < vitox_row; x++)
                    if (vitox_p[static_cast<size_t>(y) * src->stride + x]) {
                        vitox_nz_all++;
                        if (y < 8)
                            vitox_nz_top++;
                    }
            LOG_INFO("Vitox xfer downscale: src 0x{:08X} {}x{} stride {} fmt 0x{:X} surface {} (line {}) | dst 0x{:08X} {}x{} stride {} surface {} | src guest bytes non-zero: top 8 rows {}/{} all {}/{}",
                src->address.address(), static_cast<uint32_t>(src->width), static_cast<uint32_t>(src->height), static_cast<int32_t>(src->stride), fmt::underlying(src->format), vitox_ss, vitox_vs.offset_y,
                dst->address.address(), static_cast<uint32_t>(dst->width), static_cast<uint32_t>(dst->height), static_cast<int32_t>(dst->stride), vitox_ds,
                vitox_nz_top, vitox_row * 8, vitox_nz_all, vitox_row * static_cast<size_t>(src->height));
        }
    }
    downscale_operation();
}
]=]
[=[    copy_operation();
}
]=]
[=[    { // Vitox 0.2.0.52 DIAGNOSTIC: transfer copies that touch a GPU colour surface, each distinct pair once
        static std::set<uint64_t> vitox_seen;
        const uint64_t vitox_key = (static_cast<uint64_t>(images[0].address.address()) << 32) | images[1].address.address();
        if (renderer.current_backend == Backend::Vulkan && vitox_seen.size() < 4096 && vitox_seen.insert(vitox_key).second) {
            auto &vitox_vk = dynamic_cast<vulkan::VKState &>(renderer);
            vulkan::Viewport vitox_vs{ 0, 0, static_cast<uint32_t>(images[0].width), static_cast<uint32_t>(images[0].height), 0, 0 };
            vulkan::Viewport vitox_vd{ 0, 0, static_cast<uint32_t>(images[1].width), static_cast<uint32_t>(images[1].height), 0, 0 };
            const bool vitox_ss = images[0].stride > 0 && static_cast<bool>(vitox_vk.surface_cache.sourcing_color_surface_for_presentation(images[0].address.cast<const void>(), images[0].stride / 4, vitox_vs));
            const bool vitox_ds = images[1].stride > 0 && static_cast<bool>(vitox_vk.surface_cache.sourcing_color_surface_for_presentation(images[1].address.cast<const void>(), images[1].stride / 4, vitox_vd));
            static uint32_t vitox_logged = 0;
            if ((vitox_ss || vitox_ds) && vitox_logged++ < 48)
                LOG_INFO("Vitox xfer copy: src 0x{:08X} {}x{} at {},{} stride {} fmt 0x{:X} surface {} | dst 0x{:08X} at {},{} stride {} surface {}",
                    images[0].address.address(), static_cast<uint32_t>(images[0].width), static_cast<uint32_t>(images[0].height), static_cast<uint32_t>(images[0].x), static_cast<uint32_t>(images[0].y),
                    static_cast<int32_t>(images[0].stride), fmt::underlying(src_fmt), vitox_ss,
                    images[1].address.address(), static_cast<uint32_t>(images[1].x), static_cast<uint32_t>(images[1].y), static_cast<int32_t>(images[1].stride), vitox_ds);
        }
    }
    copy_operation();
}
]=]
[=[#include <cstring>
#include <vector>
]=]
[=[#include <cstring>
#include <atomic>
#include <set>
#include <vector>
std::atomic<int> vitox_scene_diag_frames{ 0 }; // Vitox 0.2.0.53 DIAGNOSTIC: frames left in the scene/draw log window
extern int vitox_texdiag_mode; // Vitox DIAGNOSTIC mode (m9a6_texture_cache.cpp)
#include <string>
std::string vitox_surfdump_path; // Vitox 0.2.0.55 DIAGNOSTIC: set by the launcher (LocalState texdump.bin)
]=])
# M9A.10 EXPERIMENT (0.0.24.114): the per-draw stream/uniform ring buffers (memory mapping off) wrap to offset 0 with no
# GPU synchronisation; Gravity Rush's huge vertex shaders reserve their whole uniform storage per draw. The rings go back
# to upstream's commented sizes (uniform 256 MiB, vertex 128 MiB); scene.cpp logs each wrap ([vitox-ring]).
vitox_substitute(vita3k/renderer/src/vulkan/creation.cpp m9a10_vk_creation.cpp
[=[#include <xxh3.h>]=]
[=[#include <xxh3.h>
#include <algorithm> // Vitox M9A.10 (0.0.24.162)
#include <cstdio>]=]
# M9A.10 FIX ATTEMPT (0.0.24.162): .161 showed env draws reading garbage/unwritten uniform data (negative colours late in the
# run) => dynamic storage-buffer offsets not honoured exactly on dzn. Uniform rings are aligned to 256 bytes (D3D12's strictest
# buffer-view placement) instead of the reported minimum; the reported limits are logged once.
[=[    vertex_uniform_stream_ring_buffer.alignment = storage_alignment;
    fragment_uniform_stream_ring_buffer.alignment = storage_alignment;
    vertex_info_uniform_buffer.alignment = uniform_alignment;
    fragment_info_uniform_buffer.alignment = uniform_alignment;
]=]
[=[    vertex_uniform_stream_ring_buffer.alignment = std::max<uint32_t>(storage_alignment, 256u); // Vitox M9A.10 (0.0.24.162)
    fragment_uniform_stream_ring_buffer.alignment = std::max<uint32_t>(storage_alignment, 256u);
    vertex_info_uniform_buffer.alignment = std::max<uint32_t>(uniform_alignment, 256u);
    fragment_info_uniform_buffer.alignment = std::max<uint32_t>(uniform_alignment, 256u);
    fprintf(stderr, "[vitox-align] device minStorageBufferOffsetAlignment=%u minUniformBufferOffsetAlignment=%u -> rings use 256%c",
        storage_alignment, uniform_alignment, 10);
]=]
# 0.6.0.1: every live render target is on a list, so that VKState::cleanup can free those the game never destroyed
[=[VKRenderTarget::VKRenderTarget(VKState &state, const SceGxmRenderTargetParams &params)
]=]
[=[std::vector<VKRenderTarget *> vitox_live_render_targets; // Vitox 0.6.0.1: render thread only (cleanup: after it has ended)

VKRenderTarget::VKRenderTarget(VKState &state, const SceGxmRenderTargetParams &params)
]=]
[=[        buffer_info.commandPool = state.frames[i].prerender_pool;
        pre_cmd_buffers[i] = state.device.allocateCommandBuffers(buffer_info);
    }
}

VKRenderTarget::~VKRenderTarget() {
]=]
[=[        buffer_info.commandPool = state.frames[i].prerender_pool;
        pre_cmd_buffers[i] = state.device.allocateCommandBuffers(buffer_info);
    }
    vitox_live_render_targets.push_back(this); // Vitox 0.6.0.1
}

VKRenderTarget::~VKRenderTarget() {
    std::erase(vitox_live_render_targets, this); // Vitox 0.6.0.1
]=]
[=[    , vertex_stream_ring_buffer(vk::BufferUsageFlagBits::eVertexBuffer, MiB(/*128*/ 64))]=]
[=[    , vertex_stream_ring_buffer(vk::BufferUsageFlagBits::eVertexBuffer, MiB(128)) // Vitox M9A.10: was 64]=]
[=[    , vertex_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(/*256*/ 64))
    , fragment_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(/*256*/ 64))]=]
[=[    , vertex_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(256)) // Vitox M9A.10: was 64
    , fragment_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(256)) // Vitox M9A.10: was 64]=])
set(VITOX_M6B_RENDERER_SOURCES
    vulkan/allocator.cpp # vulkan/creation.cpp: patched m9a10_vk_creation.cpp; vulkan/gxm_to_vulkan.cpp: patched m9a6_gxm_to_vulkan.cpp
    vulkan/overlay_renderer.cpp vulkan/screen_filters.cpp
    vulkan/sync_state.cpp # vulkan/texture.cpp: patched copy m9a6_vk_texture.cpp (0.0.24.51 diagnostic)
    texture/format.cpp # texture/cache.cpp: patched m9a6_texture_cache.cpp
    texture/palette.cpp texture/pvrt-dec.cpp texture/replacement.cpp
    ) # batch.cpp: patched vx_batch.cpp (0.2.0.56 macrotile replay); shaders.cpp: patched vx_shaders.cpp (0.4.0.3)
list(TRANSFORM VITOX_M6B_RENDERER_SOURCES PREPEND "${VITA3K}/vita3k/renderer/src/" OUTPUT_VARIABLE _m6b_rend_abs)
# Vitox 0.2.0.56 macrotile replay (see m7b6_context.cpp): after SetContext on a MACROTILE_SYNC render target, the scene's
# commands (only draws and state changes, up to the scene end) are executed once per macrotile. Scene commands own no
# memory, so executing one again is safe; the last pass runs through the normal loop, which also frees the commands.
# texdiag 31 = off (upstream order).
# 0.4.0.3: PIPELINE PRE-WARM FIX. Upstream get_shaders_cache_hashs() clears shaders_cache_hashs, calls read_pipeline_cache()
# and only then reads the list. Our pre-warm runs at the end of read_pipeline_cache(), and precompile_shader() loads only
# shaders the list names (manifest_lists), so since the 0.3.3.0 upstream sync every recipe was "without cached shaders" and
# nothing was built ("Vitox pre-warm: nothing to build (89 recipes, 89 without cached shaders)"). Read the pipeline cache
# after the list instead; nothing else in read_pipeline_cache() uses the list.
vitox_substitute(vita3k/renderer/src/shaders.cpp vx_shaders.cpp
[=[    if (renderer.current_backend == Backend::Vulkan) {
        // Read the pipeline cache
        dynamic_cast<vulkan::VKState &>(renderer).pipeline_cache.read_pipeline_cache();
    }

    // Read Hashs info value
]=]
[=[    // Read Hashs info value (Vitox 0.4.0.3: the pipeline cache is read after the list, see below)
]=]
[=[    shaders_hashs.close();

    return !renderer.shaders_cache_hashs.empty();
}
]=]
[=[    shaders_hashs.close();

    if (renderer.current_backend == Backend::Vulkan) {
        // Read the pipeline cache (Vitox 0.4.0.3: after the hash list, so the pipeline pre-warm finds the cached shaders)
        dynamic_cast<vulkan::VKState &>(renderer).pipeline_cache.read_pipeline_cache();
    }

    return !renderer.shaders_cache_hashs.empty();
}
]=])
vitox_substitute(vita3k/renderer/src/batch.cpp vx_batch.cpp
[=[        process_batch(state, features, mem, config, *cmd_list);
        batches_processed++;]=]
[=[        const long long vitox_tl = vitox_tl_now(); // 0.5.0.86 DIAGNOSTIC timeline
        process_batch(state, features, mem, config, *cmd_list);
        vitox_tl_add("render-list", vitox_tl, 0, 0, 0);
        batches_processed++;]=]
[=[        state.render_frame(display, gxm, mem);
        state.swap_window();
        state.async_flip_requested]=]
[=[        const long long vitox_tl = vitox_tl_now(); // 0.5.0.86 DIAGNOSTIC timeline
        state.render_frame(display, gxm, mem);
        state.swap_window();
        vitox_tl_add("render-present", vitox_tl, 0, 0, 0);
        state.async_flip_requested]=]
[=[void complete_command(State &state, CommandHelper &helper, const int code) {]=]
[=[extern "C" long long vitox_tl_now();
extern "C" void vitox_tl_add(const char *what, long long t0, unsigned a, unsigned b, unsigned min_us);
void complete_command(State &state, CommandHelper &helper, const int code) {]=]
[=[static void process_batch(renderer::State &state, const FeatureState &features, MemState &mem, Config &config, CommandList &command_list) {
]=]
[=[} // namespace renderer
extern int vitox_texdiag_mode; // Vitox DIAGNOSTIC mode (m9a6_texture_cache.cpp)
namespace renderer {
namespace vulkan {
uint32_t vitox_macrotile_begin(renderer::Context *ctx);
void vitox_macrotile_pass(renderer::Context *ctx, uint32_t pass);
void vitox_macrotile_end(renderer::Context *ctx);
} // namespace vulkan

template <typename Handlers>
static Command *vitox_macrotile_replay(renderer::State &state, const FeatureState &features, MemState &mem, Config &config, CommandList &command_list,
    Command *set_context, const Handlers &handlers) {
    if (::vitox_texdiag_mode == 31)
        return nullptr;
    Command *end = nullptr;
    for (Command *scan = set_context->next; scan; scan = scan->next) {
        if (scan->opcode == CommandOpcode::SyncSurfaceData) {
            end = scan;
            break;
        }
        if (scan->opcode == CommandOpcode::SetState) {
            CommandHelper peek(scan);
            const GXMState gxm_state = peek.pop<GXMState>();
            if (gxm_state == GXMState::VisibilityBuffer || gxm_state == GXMState::VisibilityIndex)
                return nullptr;
        } else if (scan->opcode != CommandOpcode::Draw) {
            return nullptr;
        }
    }
    if (!end)
        return nullptr; // the scene does not end in this list
    const uint32_t passes = vulkan::vitox_macrotile_begin(command_list.context);
    if (passes < 2)
        return nullptr;
    for (uint32_t pass = 0; pass + 1 < passes; pass++) {
        vulkan::vitox_macrotile_pass(command_list.context, pass);
        for (Command *replayed = set_context->next; replayed != end; replayed = replayed->next) {
            CommandHelper helper(replayed);
            handlers.at(replayed->opcode)(state, mem, config, helper, features, command_list.context);
        }
    }
    vulkan::vitox_macrotile_pass(command_list.context, passes - 1);
    return end;
}

static void process_batch(renderer::State &state, const FeatureState &features, MemState &mem, Config &config, CommandList &command_list) {
]=]
[=[    Command *cmd = command_list.first;

    // Take a batch, and execute it. Hope it's not too large
    do {
        if (cmd == nullptr) {
            break;
        }
]=]
[=[    Command *cmd = command_list.first;
    Command *vitox_mt_end = nullptr; // Vitox 0.2.0.56: the command that ends a scene being replayed per macrotile

    // Take a batch, and execute it. Hope it's not too large
    do {
        if (cmd == nullptr) {
            break;
        }
        if (cmd == vitox_mt_end) {
            vulkan::vitox_macrotile_end(command_list.context);
            vitox_mt_end = nullptr;
        }
]=]
[=[            handler->second(state, mem, config, helper, features, command_list.context);
]=]
[=[            handler->second(state, mem, config, helper, features, command_list.context);
            if (cmd->opcode == CommandOpcode::SetContext && state.current_backend == Backend::Vulkan && command_list.context)
                vitox_mt_end = vitox_macrotile_replay(state, features, mem, config, command_list, cmd, handlers);
]=]
[=[    } while (true);
}

static size_t process_batches_until_display(]=]
[=[    } while (true);
    if (vitox_mt_end)
        vulkan::vitox_macrotile_end(command_list.context);
}

static size_t process_batches_until_display(]=]
[=[void start_render_thread(State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    state.render_abort = false;
    state.render_thread = std::make_unique<std::thread>(render_loop, ]=]
[=[// Vitox 0.5.0.13: name the failing Vulkan call before the process ends (+ D3D12 DRED dump on Xbox One SM 5.1 runs)
extern "C" void vitox_cmd_thread_release(); // 0.5.0.82 PERF
static void render_loop_logged(renderer::State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    try {
        render_loop(state, display, gxm, mem, config);
        vitox_cmd_thread_release();
    } catch (const std::exception &e) {
        LOG_CRITICAL("render thread exception: {}", e.what());
#ifdef _WIN32
        if (HMODULE dzn = GetModuleHandleW(L"vulkan_dzn.dll"))
            if (auto dump = reinterpret_cast<void (*)(void)>(GetProcAddress(dzn, "vitox_dzn_dump_dred")))
                dump();
#endif
        throw;
    }
}

void start_render_thread(State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    state.render_abort = false;
    state.render_thread = std::make_unique<std::thread>(render_loop_logged, ]=])
add_library(vitox_m6b_renderer STATIC EXCLUDE_FROM_ALL ${_m6b_rend_abs} "${CMAKE_BINARY_DIR}/vitox-patched/vx_batch.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vx_shaders.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vkonly_creation.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vkonly_renderer.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vkonly_scene.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vkonly_state_set.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vkonly_sync.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m6c_yuv.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m6c_surface_cache.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m6c_transfer.cpp" "${VITOX_M3}/compat/vitox_swscale_disabled.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m6c_screen_renderer.cpp" "${VITOX_M3}/compat/vitox_external_present_vk.cpp"
    "${VITOX_M3}/compat/vitox_cmd_thread.cpp" # 0.5.0.82 PERF
    "${CMAKE_BINARY_DIR}/vitox-patched/vk_renderer.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/pipeline_cache.cpp"
    "${VITA3K}/vita3k/vkutil/src/objects.cpp" "${VITA3K}/vita3k/vkutil/src/vkutil.cpp"
    "${VITOX_M3}/compat/vitox_vk_entry.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m9a6_vk_texture.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a6_gxm_to_vulkan.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m9a6_texture_cache.cpp"
    # M7B.6 DIAGNOSTIC (logging only): vulkan/context.cpp and vulkan/scene.cpp via read-only substitutions
    "${CMAKE_BINARY_DIR}/vitox-patched/m7b6_context.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m7b6_vk_scene.cpp"
    "${VITOX_M3}/compat/vitox_m7b6_diag.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m9a10_vk_creation.cpp")
vitox_m5a_flags(vitox_m6b_renderer)
target_link_libraries(vitox_m6b_renderer PRIVATE spirv-cross-glsl) # M7B.6: converted shaders logged as GLSL
target_include_directories(vitox_m6b_renderer PRIVATE "${VITOX_M3}/compat" "${VITA3K}/external/VulkanMemoryAllocator-Hpp/include"
    "${VITA3K}/external/ddspp" "${VITA3K}/external/concurrentqueue")
target_compile_definitions(vitox_m6b_renderer PRIVATE VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL=0)
# GL backend (vita3k/renderer/src/gl/*) is not built: OpenGL is not available on Xbox UWP.
# Link-closure probe (never packaged): what renderer::init(..., Backend::Vulkan, ...) still needs.
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_renderer_init.cpp.tmp"
"// Generated (Vitox M6B inventory): link closure of renderer::init with the Vulkan backend.\n\
#include <renderer/functions.h>\n#include <renderer/state.h>\n#include <config/state.h>\n#include <util/fs.h>\n\
extern \"C\" __declspec(dllexport) bool vitox_m6b_renderer_init(renderer::FrameHost &frame, Config &cfg, const Root &roots) {\n\
    std::unique_ptr<renderer::State> state;\n    return renderer::init(frame, state, renderer::Backend::Vulkan, cfg, roots);\n}\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_renderer_init.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m6b/inv_renderer_init.cpp" ONLY_IF_DIFFERENT)
add_library(vitox_m6b_renderer_init SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m6b/inv_renderer_init.cpp")
vitox_m5a_flags(vitox_m6b_renderer_init)
target_link_libraries(vitox_m6b_renderer_init PRIVATE vitox_m6b_renderer vitox_hle)
# Narrower: Vita3K's own Vulkan backend create() only (instance/device creation path, no GL switch).
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_vk_create.cpp.tmp"
"// Generated (Vitox M6B inventory): link closure of renderer::vulkan::create.\n\
#include <renderer/vulkan/functions.h>\n#include <renderer/state.h>\n#include <config/state.h>\n\
extern \"C\" __declspec(dllexport) bool vitox_m6b_vk_create(std::unique_ptr<renderer::State> &state, const Config &cfg) {\n\
    return renderer::vulkan::create(state, cfg);\n}\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_vk_create.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m6b/inv_vk_create.cpp" ONLY_IF_DIFFERENT)
add_library(vitox_m6b_vk_create SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m6b/inv_vk_create.cpp")
vitox_m5a_flags(vitox_m6b_vk_create)
target_link_libraries(vitox_m6b_vk_create PRIVATE vitox_m6b_renderer vitox_hle)

# ---- M6B.2 (BUILD-ONLY): renderer closure reduction with existing Vita3K code, no stubs -------------
# Opt-in per category (so each one's effect on the closure is measurable); the inventory links the probes
# with every enabled category.
option(VITOX_M6B2_GXM "link vita3k/gxm/src (texture/colour/attribute/transfer format helpers)" ON)
option(VITOX_M6B2_VERSION "generate vita3k/config/src/version.cpp.in exactly as vita3k/CMakeLists.txt does" ON)
option(VITOX_M6B2_HASH "util/src/hash.cpp with SHA-256 via BCrypt instead of OpenSSL EVP (guarded substitution)" ON)
option(VITOX_M6B2_OVERLAY "link vita3k/overlay/src minus trophy_notification.cpp (common_dialog.cpp uses the approved SDL_GetTicks shim, M6C)" ON)
set(_m6b2_srcs "")
if (VITOX_M6B2_GXM)
    foreach (s attributes color gxp stream textures transfer)
        list(APPEND _m6b2_srcs "${VITA3K}/vita3k/gxm/src/${s}.cpp")
    endforeach()
endif()
if (VITOX_M6B2_VERSION)
    # same variables and values as vita3k/CMakeLists.txt with no git checkout information (its own fallback)
    set(_m6b2_src "${VITA3K}/vita3k/CMakeLists.txt") # upstream-sync: newer upstream keeps them in cmake/version.cmake
    if (EXISTS "${VITA3K}/cmake/version.cmake")
        set(_m6b2_src "${VITA3K}/cmake/version.cmake")
    endif()
    file(STRINGS "${_m6b2_src}" _m6b2_ver REGEX "^set\\(VITA3K_(ORG_NAME|APP_NAME|APP_VER_HI|APP_VER_MID|APP_VER_LO) ")
    foreach (l ${_m6b2_ver})
        string(REGEX REPLACE "^set\\((VITA3K_[A-Z_]+) \"?([^\")]*)\"?\\)$" "\\1;\\2" _kv "${l}")
        list(GET _kv 0 _k)
        list(GET _kv 1 _v)
        set(${_k} "${_v}")
    endforeach()
    if (NOT VITA3K_APP_NAME OR NOT VITA3K_ORG_NAME OR "${VITA3K_APP_VER_LO}" STREQUAL "")
        message(FATAL_ERROR "Vitox M6B.2: could not read VITA3K_* version variables from vita3k/CMakeLists.txt")
    endif()
    set(VITA3K_APP_VERSION "v${VITA3K_APP_VER_HI}.${VITA3K_APP_VER_MID}.${VITA3K_APP_VER_LO}")
    set(VITA3K_GIT_REV "Development version")
    set(GIT_COUNT 0)
    set(GIT_HASH "")
    set(VITA3K_OFFICIAL_UPDATE_BUILD 0)
    configure_file("${VITA3K}/vita3k/config/src/version.cpp.in" "${CMAKE_BINARY_DIR}/vitox-m6b2/version.cpp")
    list(APPEND _m6b2_srcs "${CMAKE_BINARY_DIR}/vitox-m6b2/version.cpp")
endif()
if (VITOX_M6B2_HASH)
    # OpenSSL is not available for WindowsStore; BCrypt SHA-256 gives the same 32 bytes. hex_buf is untouched.
    vitox_substitute(vita3k/util/src/hash.cpp hash.cpp
[=[#include <openssl/evp.h>]=]
[=[#include <windows.h> // Vitox shim (M6B.2): BCrypt SHA-256 instead of OpenSSL EVP
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")]=]
[=[    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, data, size);
    unsigned int len;
    EVP_DigestFinal(ctx, hash.data(), &len);
    EVP_MD_CTX_free(ctx);]=]
[=[    // Vitox shim (M6B.2): was OpenSSL EVP_sha256 (Init/Update/Final). A BCrypt failure is fatal, not a fake hash.
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    const bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
        && BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0
        && BCryptHashData(h, static_cast<PUCHAR>(const_cast<void *>(data)), static_cast<ULONG>(size), 0) == 0
        && BCryptFinishHash(h, hash.data(), static_cast<ULONG>(hash.size()), 0) == 0;
    if (h)
        BCryptDestroyHash(h);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok)
        std::abort();]=])
    list(APPEND _m6b2_srcs "${CMAKE_BINARY_DIR}/vitox-patched/hash.cpp")
endif()
if (VITOX_M6B2_OVERLAY)
    foreach (s animation common_dialog compiled_resource controls element font layouts pause_overlay perf_overlay shader_compile_notice
        shader_precompile_progress)
        list(APPEND _m6b2_srcs "${VITA3K}/vita3k/overlay/src/${s}.cpp")
    endforeach()
    list(APPEND _m6b2_srcs "${VITOX_M3}/sdl-shim/vitox_sdl_timer.cpp") # M6C: SDL_GetTicks only
    # upstream-sync (late 2026): pause_overlay.cpp now calls the frontend's AppSessionController (never created in Vitox)
    list(APPEND _m6b2_srcs "${VITOX_M3}/compat/vitox_app_session_stub.cpp")
    # 0.0.32.0 (user request): the trophy-unlocked banner, upstream's overlay; moved from the top-right corner to the
    # top-left (user choice: the Vitox statistics overlay owns the top-right), growing out of its top-left corner
    vitox_substitute(vita3k/overlay/src/trophy_notification.cpp trophy_notification.cpp
[=[    const int16_t frame_x = static_cast<int16_t>(virtual_width - k_frame_w - k_margin);]=]
[=[    const int16_t frame_x = static_cast<int16_t>(k_margin); // Vitox: top-left (the stats overlay is top-right)]=]
[=[    m_scale_anim.pivot_x = static_cast<float>(frame_x + k_frame_w);]=]
[=[    m_scale_anim.pivot_x = static_cast<float>(frame_x); // Vitox: grows out of the top-left corner]=])
    list(APPEND _m6b2_srcs "${CMAKE_BINARY_DIR}/vitox-patched/trophy_notification.cpp")
endif()
option(VITOX_M6B2_LANG "vita3k/lang (lang::get, used by the overlays) with its catalog generated by Vita3K's own script" ON)
option(VITOX_M6B2_SYSINFO "vita3k/util/src/sysinfo.cpp (util::get_process_memory_usage for perf_overlay)" ON)
if (VITOX_M6B2_LANG)
    # identical custom command to vita3k/lang/CMakeLists.txt; the interpreter is the Vitox toolchain venv
    set(VITOX_PYTHON "C:/Vitox/toolchain/py/Scripts/python.exe" CACHE FILEPATH "Python used for Vita3K's build-time generators")
    set(_m6b2_lang_gen "${CMAKE_BINARY_DIR}/vitox-m6b2/lang")
    file(GLOB _m6b2_lang_json CONFIGURE_DEPENDS "${VITA3K}/i18n/lang/overlay_*.json")
    add_custom_command(OUTPUT "${_m6b2_lang_gen}/generated_catalog.h" "${_m6b2_lang_gen}/generated_catalog.cpp"
        COMMAND "${VITOX_PYTHON}" -I "${VITA3K}/tools/i18n/generate_lang_catalog.py" --input-dir "${VITA3K}/i18n/lang"
            --strings-def "${VITA3K}/vita3k/lang/include/lang/strings.def"
            --output-header "${_m6b2_lang_gen}/generated_catalog.h" --output-source "${_m6b2_lang_gen}/generated_catalog.cpp"
        DEPENDS "${VITA3K}/tools/i18n/generate_lang_catalog.py" "${VITA3K}/vita3k/lang/include/lang/strings.def" ${_m6b2_lang_json}
        VERBATIM)
    list(APPEND _m6b2_srcs "${VITA3K}/vita3k/lang/src/lang.cpp" "${_m6b2_lang_gen}/generated_catalog.h" "${_m6b2_lang_gen}/generated_catalog.cpp")
endif()
if (VITOX_M6B2_SYSINFO)
    list(APPEND _m6b2_srcs "${VITA3K}/vita3k/util/src/sysinfo.cpp" "${VITA3K}/vita3k/util/src/instrset_detect.cpp")
endif()
add_library(vitox_m6b2_renderer_deps STATIC EXCLUDE_FROM_ALL ${_m6b2_srcs})
if (VITOX_M6B2_LANG)
    target_include_directories(vitox_m6b2_renderer_deps PRIVATE "${_m6b2_lang_gen}")
endif()
vitox_m5a_flags(vitox_m6b2_renderer_deps)
target_include_directories(vitox_m6b2_renderer_deps PRIVATE "${VITA3K}/external/stb")
option(VITOX_M6B2_SHADER "vita3k/shader (GXP -> SPIR-V recompiler) with vendored glslang SPIRV + SPIRV-Cross, Vita3K's own options" ON)
if (VITOX_M6B2_SHADER)
    # same option set as Vita3K's external/CMakeLists.txt
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
    set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
    add_subdirectory("${VITA3K}/external/glslang" ext/glslang EXCLUDE_FROM_ALL)
    foreach (o CLI ENABLE_TESTS ENABLE_HLSL ENABLE_MSL ENABLE_CPP ENABLE_REFLECT ENABLE_C_API ENABLE_UTIL)
        set(SPIRV_CROSS_${o} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SPIRV_CROSS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
    add_subdirectory("${VITA3K}/external/SPIRV-Cross" ext/SPIRV-Cross EXCLUDE_FROM_ALL)
    # M9A.10 EXPERIMENT (0.0.24.118): memory mapping is always off on Xbox, so a shader can only read the bytes copied
    # per uniform buffer, and that copy is sized from the declared parameters (gxp_parser). Gravity Rush draws its
    # environment dark: every non-default uniform buffer now gets upstream's "unknown size" treatment
    # (SCE_GXM_MAX_UB_IN_FLOAT_UNIT; SceGxm bounds the copy by the next buffer / the mapped region).
    vitox_substitute(vita3k/shader/src/gxp_parser.cpp m9a10_gxp_parser.cpp
[=[        if ((((investigated_ub & (1 << index)) == 0) && seems_symbols_stripped) || (buffer.size == MAXIMUM_GXP_ARRAY_SIZE)) {]=]
[=[#ifdef VITOX_UWP
        if (false || (((investigated_ub & (1 << index)) == 0) && seems_symbols_stripped) || (buffer.size == MAXIMUM_GXP_ARRAY_SIZE)) { // Vitox M9A.10: 0.0.24.118 forced every non-default UB to MAX: flat grey (reverted 0.0.24.119); 0.0.24.123 vertex programs only: also broken (uniform ring wraps were safe, ~1.6 s); REVERTED in 0.0.24.124
#else
        if ((((investigated_ub & (1 << index)) == 0) && seems_symbols_stripped) || (buffer.size == MAXIMUM_GXP_ARRAY_SIZE)) {
#endif]=])
    # M9A.10 FIX (0.0.24.164): with memory mapping off, each uniform block is copied into the SA register bank as
    # ceil(reg_block_size / 4) whole vec4s, writing up to 3 floats past the block's end. Blocks are copied in container
    # order, not register order, so a block can clobber a neighbour copied earlier: Gravity Rush's environment shader
    # (point-light block, 6 floats at SA 18) overwrote u_f3ColorScale (SA 24) with never-uploaded padding => floor/walls
    # black, later stale ring garbage (colour drift). Copy whole vec4s only for complete groups, then the remaining
    # floats one component at a time.
    vitox_substitute(vita3k/shader/src/spirv_recompiler.cpp m9a10_spirv_recompiler.cpp
[=[    if (translation_state.is_vulkan && !translation_state.is_maskupdate) {
        if (features.use_mask_bit)
            discard_masked_fragments(b, translation_state);]=]
[=[    if (translation_state.is_vulkan && !translation_state.is_maskupdate) {
        // Vitox 0.3.3.19: no GXM mask discard at the top of every fragment shader (as before upstream ea14eb2a). On Dozen it made
        // some shaders with loops take tens of seconds to compile (Gravity Rush: whole scene and portraits missing while the
        // async compiler crawled). texdiag 52 = upstream's mask discard.
        if (features.use_mask_bit && ::vitox_texdiag_mode == 52)
            discard_masked_fragments(b, translation_state);]=]
[=[            } else if (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0 || vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1) {]=]
[=[            } else if ((vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0 || vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1) && ::vitox_texdiag_mode != 46) { // Vitox 0.3.3.5 DIAGNOSTIC: 46 = no COLOR0/1 clamp (c5f7c750)]=]
[=[    spv_params.ins = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, pa_arr_type, "pa");
    spv_params.uniforms = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, sa_arr_type, "sa");
    spv_params.internals = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, i_arr_type, "internals");
    spv_params.temps = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, temp_arr_type, "r");
    spv_params.predicates = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, pred_arr_type, "p");
    spv_params.indexes = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, index_arr_type, "idx");
    spv_params.outs = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, o_arr_type, "outs");
]=]
[=[    // Vitox 0.2.0.47 (port of Vita3K+ 1a081a1c, nckstwrt): zero-initialised register banks. Reads of registers a shader never
    // wrote returned undefined values (Uncharted: random speckles and rainbow noise on surfaces).
    auto vitox_zeroed_bank = [&](spv::Id arr_type, const char *name) {
        return b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, arr_type, name, b.makeNullConstant(arr_type));
    };
    spv_params.ins = vitox_zeroed_bank(pa_arr_type, "pa");
    spv_params.uniforms = vitox_zeroed_bank(sa_arr_type, "sa");
    spv_params.internals = vitox_zeroed_bank(i_arr_type, "internals");
    spv_params.temps = vitox_zeroed_bank(temp_arr_type, "r");
    spv_params.predicates = vitox_zeroed_bank(pred_arr_type, "p");
    spv_params.indexes = vitox_zeroed_bank(index_arr_type, "idx");
    spv_params.outs = vitox_zeroed_bank(o_arr_type, "outs");
]=]
[=[                const uint32_t reg_block_size_in_f32v = std::min<uint32_t>(buffer.reg_block_size + 3, REG_SA_COUNT) / 4;
                const auto spv_buffer = utils::create_access_chain(b, spv::StorageClassStorageBuffer, spv_params.buffer_container,
                    { b.makeIntConstant(spv_params.buffers.at(host_idx).index_in_container) });
                copy_uniform_block_to_register(b, spv_params.uniforms, spv_buffer, ite_copy, buffer.reg_start_offset, reg_block_size_in_f32v);
]=]
[=[#ifdef VITOX_UWP
                // Vitox M9A.10 (0.0.24.164): exact copy, never past the block's end (upstream copied ceil(size / 4) vec4s)
                const uint32_t vitox_size = std::min<uint32_t>(buffer.reg_block_size, REG_SA_COUNT - buffer.reg_start_offset);
                const uint32_t vitox_full = vitox_size / 4;
                const auto spv_buffer = utils::create_access_chain(b, spv::StorageClassStorageBuffer, spv_params.buffer_container,
                    { b.makeIntConstant(spv_params.buffers.at(host_idx).index_in_container) });
                if (vitox_full > 0)
                    copy_uniform_block_to_register(b, spv_params.uniforms, spv_buffer, ite_copy, buffer.reg_start_offset, vitox_full);
                for (uint32_t j = vitox_full * 4; j < vitox_size; j++) {
                    const uint32_t reg = buffer.reg_start_offset + j;
                    const spv::Id src = utils::create_access_chain(b, spv::StorageClassStorageBuffer, spv_buffer,
                        { b.makeIntConstant(static_cast<int>(j / 4)), b.makeIntConstant(static_cast<int>(j % 4)) });
                    const spv::Id dst = utils::create_access_chain(b, spv::StorageClassPrivate, spv_params.uniforms,
                        { b.makeIntConstant(static_cast<int>(reg / 4)), b.makeIntConstant(static_cast<int>(reg % 4)) });
                    b.createStore(b.createLoad(src, spv::NoPrecision), dst);
                }
#else
                const uint32_t reg_block_size_in_f32v = std::min<uint32_t>(buffer.reg_block_size + 3, REG_SA_COUNT) / 4;
                const auto spv_buffer = utils::create_access_chain(b, spv::StorageClassStorageBuffer, spv_params.buffer_container,
                    { b.makeIntConstant(spv_params.buffers.at(host_idx).index_in_container) });
                copy_uniform_block_to_register(b, spv_params.uniforms, spv_buffer, ite_copy, buffer.reg_start_offset, reg_block_size_in_f32v);
#endif
]=]
[=[#include <shader/usse_translator_entry.h>
]=]
[=[#include <shader/usse_translator_entry.h>
extern int vitox_texdiag_mode; // Vitox 0.3.2.9 DIAGNOSTIC (texdiag 29)
thread_local std::uint32_t vitox_frag_input_pa_regs = 0; // Vitox 0.3.3.2 (Vita3K+ 1d4d85e7): pa registers filled by the input setup
]=]
[=[    static constexpr std::uint32_t TEXCOORD_BASE_LOCATION = 4;
]=]
[=[    ::vitox_frag_input_pa_regs = pa_offset; // Vitox 0.3.3.2 (Vita3K+ 1d4d85e7)

    static constexpr std::uint32_t TEXCOORD_BASE_LOCATION = 4;
]=]
[=[        spv_params.use_surface_lod = true;]=]
[=[        spv_params.use_surface_lod = ::vitox_texdiag_mode != 29; // Vitox 0.3.2.9 DIAGNOSTIC: 29 = surfaces sampled as before upstream 3cff09f9]=]
[=[                pa_dtype = DataType::C10;]=]
[=[                pa_dtype = ::vitox_texdiag_mode == 24 ? DataType::UINT8 : DataType::C10; // Vitox 0.3.2.9 DIAGNOSTIC: 24 = before upstream 815b672d]=])
# Vitox 0.2.0.33 (port of Vita3K+ 01f6dc6e, nckstwrt): the USSE complex unit exp/log are base 2, not base e (lighting
# pow() = exp(log(x)*y) came out wrong: Killzone grey pillars rendered saturated red). All games: shader cache tag vx165.
vitox_substitute(vita3k/shader/src/translator/alu.cpp vx_alu.cpp
[=[            result = m_b.createBinOp(op, type_f32, first, second);
]=]
[=[            result = m_b.createBinOp(op, type_f32, first, second);
            result = postprocess_dot_result_for_store(m_b, result, write_mask_dest); // Vitox 0.2.0.33 (Vita3K+)
]=]
[=[            result = m_b.createBinOp(op, type_f32, source, source);
]=]
[=[            result = m_b.createBinOp(op, type_f32, source, source);
            result = postprocess_dot_result_for_store(m_b, result, write_mask_dest); // Vitox 0.2.0.33 (Vita3K+)
]=]
[=[using namespace shader;
]=]
[=[using namespace shader;
extern int vitox_texdiag_mode; // Vitox 0.3.3.5 DIAGNOSTIC (texdiag 44/45)
]=]
[=[std_builtins, GLSLstd450Log2, { result });]=]
[=[std_builtins, ::vitox_texdiag_mode == 44 ? GLSLstd450Log : GLSLstd450Log2, { result }); // Vitox 0.3.3.5 DIAGNOSTIC: 44 = base-e exp/log (before upstream c23da146)]=]
[=[std_builtins, GLSLstd450Exp2, { result });]=]
[=[std_builtins, ::vitox_texdiag_mode == 44 ? GLSLstd450Exp : GLSLstd450Exp2, { result });]=]
[=[std_builtins, GLSLstd450Exp2, { source });]=]
[=[std_builtins, ::vitox_texdiag_mode == 44 ? GLSLstd450Exp : GLSLstd450Exp2, { source });]=]
[=[std_builtins, GLSLstd450Log2, { source });]=]
[=[std_builtins, ::vitox_texdiag_mode == 44 ? GLSLstd450Log : GLSLstd450Log2, { source });]=]
[=[        if (m_b.getNumComponents(result) == 1)
            result = postprocess_dot_result_for_store]=]
[=[        if (m_b.getNumComponents(result) == 1 && ::vitox_texdiag_mode != 45) // Vitox 0.3.3.5 DIAGNOSTIC: 45 = no scalar VDUAL replicate (c23da146)
            result = postprocess_dot_result_for_store]=])
    # ---- Vitox 0.3.3.2: Vita3K-Plus shader ports (nckstwrt/Vita3K-Plus, GPLv2). texdiag 41 turns all of them off
    # (translation-time switch; the launcher gives that session its own shader cache). Shader cache tag vx169.
    #  - 105331d9: f16 packs saturate to +-65504 instead of overflowing to Inf (MotoGP 14 black bike)
    #  - 9ed7effa: an unconditional branch the analyzer follows no longer loses the code after it (shadowed node)
    #  - 97c8e91f: IMAD16 computes both 16-bit lanes (Ratchet & Clank vertices)
    #  - 8b051123: the !p2 vector predicate (was "report this to devs" + run unconditionally)
    #  - 6fc25451/4dbb1c3a/1d4d85e7/ca3ad408: VPCK into packed integer slots zero-fills the slot's never-written lanes
    #    (old register contents leaked into later 32-bit reads; Killzone/LBP)
    vitox_substitute(vita3k/shader/src/usse_utilities.cpp vx_usse_utilities.cpp
[=[#include <shader/spirv_recompiler.h>
]=]
[=[#include <shader/spirv_recompiler.h>
extern int vitox_texdiag_mode; // Vitox 0.3.3.2 (texdiag 41 = Vita3K-Plus shader ports off)
]=]
[=[    spv::Id extracted = f16_pack_func->getParamId(0);
]=]
[=[    spv::Id extracted = f16_pack_func->getParamId(0);

    // Vitox 0.3.3.21: Vita3K+ 105331d9 (saturate instead of overflowing to Inf) is OFF by default. The clamp breaks the
    // fp16 round-trip fold in Vitox's Dozen, so the remaining packs are lowered to integer ops and nir_to_dxil's optimizer
    // never finishes (Gravity Rush lighting shaders: scene and portraits missing). texdiag 53 = saturate on.
    if (::vitox_texdiag_mode == 53) {
        const spv::Id half_max = b.makeFloatConstant(65504.0f);
        const spv::Id half_min = b.makeFloatConstant(-65504.0f);
        const spv::Id saturated = b.createBuiltinCall(type_f32_v2, utils.std_builtins, GLSLstd450FClamp,
            { extracted, b.makeCompositeConstant(type_f32_v2, { half_min, half_min }), b.makeCompositeConstant(type_f32_v2, { half_max, half_max }) });
        const spv::Id is_nan = b.createUnaryOp(spv::OpIsNan, b.makeVectorType(b.makeBoolType(), 2), extracted);
        extracted = b.createTriOp(spv::OpSelect, type_f32_v2, is_nan, extracted, saturated);
    }
]=])
    vitox_substitute(vita3k/shader/src/usse_program_analyzer.cpp vx_usse_program_analyzer.cpp
[=[#include <gxm/types.h>
]=]
[=[#include <gxm/types.h>
extern int vitox_texdiag_mode; // Vitox 0.3.3.2 (texdiag 41 = Vita3K-Plus shader ports off)
]=]
[=[                        // Execution changed direction, follow it
                        current_code->size = baddr - current_code->offset;
                        request.block_node->add_children(current_code_inst);

                        baddr = branch_from_result->second.dest - 1;

                        std::unique_ptr<USSEBaseNode> current_code_inst = std::make_unique<USSECodeNode>(request.block_node);
                        USSECodeNode *current_code = reinterpret_cast<USSECodeNode *>(current_code_inst.get());

                        current_code->offset = baddr;
                    } else {]=]
[=[                        // Execution changed direction, follow it
                        current_code->size = baddr - current_code->offset;
                        request.block_node->add_children(current_code_inst);

                        if (::vitox_texdiag_mode != 41) { // Vitox 0.3.3.2 (Vita3K+ 9ed7effa): keep the code after the jump (the node was a shadowed local)
                            const std::uint32_t follow_dest = branch_from_result->second.dest;
                            if (follow_dest > request.end_offset) {
                                current_code_inst = nullptr;
                                break;
                            }
                            baddr = follow_dest - 1;
                            current_code_inst = std::make_unique<USSECodeNode>(request.block_node);
                            current_code = reinterpret_cast<USSECodeNode *>(current_code_inst.get());
                            current_code->offset = follow_dest;
                        } else {
                        baddr = branch_from_result->second.dest - 1;

                        std::unique_ptr<USSEBaseNode> current_code_inst = std::make_unique<USSECodeNode>(request.block_node);
                        USSECodeNode *current_code = reinterpret_cast<USSECodeNode *>(current_code_inst.get());

                        current_code->offset = baddr;
                        }
                    } else {]=])
    vitox_substitute(vita3k/shader/src/translator/ialu.cpp vx_ialu.cpp
[=[    inst.opr.src0.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;
    spv::Id source0 = load(inst.opr.src0, 0b1, src0_repeat_offset);
    spv::Id source1 = load(inst.opr.src1, mask_src1, src1_repeat_offset);
    spv::Id source2 = load(inst.opr.src2, mask_src2, src2_repeat_offset);

    spv::Id source0_type = m_b.getTypeId(source0);

    auto mul_result = m_b.createBinOp(spv::OpIMul, source0_type, source0, source1);
    auto add_result = m_b.createBinOp(spv::OpIAdd, source0_type, mul_result, source2);

    if (add_result != spv::NoResult) {
        store(inst.opr.dest, add_result, 0b1, dest_repeat_offset);
    }
]=]
[=[    inst.opr.src0.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;
    if (::vitox_texdiag_mode != 41) { // Vitox 0.3.3.2 (Vita3K+ 97c8e91f): IMAD16 works on both 16-bit lanes
        const auto lane_source = [&](const Operand &op, const std::uint8_t low_mask, const int repeat_offset, const int lane) -> spv::Id {
            if (lane == 1 && op.bank == RegisterBank::IMMEDIATE)
                return is_signed_integer_data_type(op.type) ? m_b.makeIntConstant(0) : m_b.makeUintConstant(0);
            const int lane_shift = (get_data_type_size(op.type) == 1) ? 2 : 1;
            return load(op, static_cast<std::uint8_t>(low_mask << (lane_shift * lane)), repeat_offset);
        };
        const int lane_count = (inst.opr.dest.bank == RegisterBank::INDEX || inst.opr.dest.bank == RegisterBank::FPINTERNAL) ? 1 : 2;
        std::vector<spv::Id> lanes;
        for (int lane = 0; lane < lane_count; lane++) {
            const spv::Id lsource0 = lane_source(inst.opr.src0, 0b1, src0_repeat_offset, lane);
            const spv::Id lsource1 = lane_source(inst.opr.src1, mask_src1, src1_repeat_offset, lane);
            const spv::Id lsource2 = lane_source(inst.opr.src2, mask_src2, src2_repeat_offset, lane);
            const spv::Id lsource0_type = m_b.getTypeId(lsource0);
            const spv::Id lmul = m_b.createBinOp(spv::OpIMul, lsource0_type, lsource0, lsource1);
            lanes.push_back(m_b.createBinOp(spv::OpIAdd, lsource0_type, lmul, lsource2));
        }
        if (lanes.size() == 1)
            store(inst.opr.dest, lanes[0], 0b1, dest_repeat_offset);
        else
            store(inst.opr.dest, m_b.createCompositeConstruct(m_b.makeVectorType(m_b.getTypeId(lanes[0]), 2), lanes), 0b11, dest_repeat_offset);
    } else {
    spv::Id source0 = load(inst.opr.src0, 0b1, src0_repeat_offset);
    spv::Id source1 = load(inst.opr.src1, mask_src1, src1_repeat_offset);
    spv::Id source2 = load(inst.opr.src2, mask_src2, src2_repeat_offset);

    spv::Id source0_type = m_b.getTypeId(source0);

    auto mul_result = m_b.createBinOp(spv::OpIMul, source0_type, source0, source1);
    auto add_result = m_b.createBinOp(spv::OpIAdd, source0_type, mul_result, source2);

    if (add_result != spv::NoResult) {
        store(inst.opr.dest, add_result, 0b1, dest_repeat_offset);
    }
    }
]=])
    vitox_substitute(vita3k/shader/include/shader/usse_types.h include/shader/usse_types.h
[=[    NEGP0,
    NEGP1,
    PN
};
]=]
[=[    NEGP0,
    NEGP1,
    PN,
    NEGP2 // Vitox 0.3.3.2 (Vita3K+ 8b051123): appended so the existing values keep their numbers
};
]=]
[=[    case ExtVecPredicate::NEGP2:
        // TODO
        assert(false);
        LOG_CRITICAL("ExtVecPredicate::NEGP2 case hit, report this to devs.");
        [[fallthrough]];]=]
[=[    case ExtVecPredicate::NEGP2:
        return ExtPredicate::NEGP2; // Vitox 0.3.3.2 (Vita3K+ 8b051123)]=])
    vitox_substitute(vita3k/shader/src/usse_disasm.cpp vx_usse_disasm.cpp
[=[    case ExtPredicate::PN: return "pN ";]=]
[=[    case ExtPredicate::PN: return "pN ";
    case ExtPredicate::NEGP2: return "!p2 "; // Vitox 0.3.3.2]=])
    vitox_substitute(vita3k/shader/src/usse_translator_entry.cpp vx_usse_translator_entry.cpp
[=[#include <shader/usse_translator_entry.h>
]=]
[=[#include <shader/usse_translator_entry.h>
extern int vitox_texdiag_mode; // Vitox 0.3.3.2 (texdiag 41 = Vita3K-Plus shader ports off)
extern thread_local std::uint32_t vitox_frag_input_pa_regs; // Vitox 0.3.3.2 (set by create_fragment_inputs)
]=]
[=[    } else if (predicator >= ExtPredicate::NEGP0 && predicator <= ExtPredicate::NEGP1) {
        pred_opr.num = static_cast<int>(predicator) - static_cast<int>(ExtPredicate::NEGP0);
        do_neg = !do_neg;
    }]=]
[=[    } else if (predicator >= ExtPredicate::NEGP0 && predicator <= ExtPredicate::NEGP1) {
        pred_opr.num = static_cast<int>(predicator) - static_cast<int>(ExtPredicate::NEGP0);
        do_neg = !do_neg;
    } else if (predicator == ExtPredicate::NEGP2) { // Vitox 0.3.3.2 (Vita3K+ 8b051123)
        pred_opr.num = 2;
        do_neg = !do_neg;
    }]=]
[=[    usse::USSERecompiler recomp(b, program, features, parameters, utils, end_hook_func, queries, render_info_id);
]=]
[=[    usse::USSERecompiler recomp(b, program, features, parameters, utils, end_hook_func, queries, render_info_id);
    recomp.visitor.vitox_seed_entry_populated_pa(::vitox_frag_input_pa_regs); // Vitox 0.3.3.2 (Vita3K+ 1d4d85e7): iterated inputs hold real data
    ::vitox_frag_input_pa_regs = 0;
]=])
    vitox_substitute(vita3k/shader/src/translator/texture.cpp vx_texture.cpp
[=[    Imm7 src2_n) {
    // Decode src0
    Instruction inst;
    inst.opr.src0 = decode_src0(inst.opr.src0, src0_n, src0_bank, src0_ext, true, 8, m_second_program);]=]
[=[    Imm7 src2_n) {
    // Vitox 0.3.3.2 (Vita3K+ ca3ad408): a sampled texture leaves real data in its destination, a later partial VPCK keeps it
    struct VitoxSampleStoreScope {
        bool &flag;
        explicit VitoxSampleStoreScope(bool &f)
            : flag(f) { flag = true; }
        ~VitoxSampleStoreScope() { flag = false; }
    } vitox_sample_store_scope(m_store_from_texture_sample);

    // Decode src0
    Instruction inst;
    inst.opr.src0 = decode_src0(inst.opr.src0, src0_n, src0_bank, src0_ext, true, 8, m_second_program);]=])
    vitox_substitute(vita3k/shader/src/translator/utils.cpp vx_utils.cpp
[=[void USSETranslatorVisitor::store(Operand dest, spv::Id source, std::uint8_t dest_mask, int shift_offset) {
    utils::store(]=]
[=[void USSETranslatorVisitor::store(Operand dest, spv::Id source, std::uint8_t dest_mask, int shift_offset) {
    if (!m_store_from_vpck) { // Vitox 0.3.3.2 (Vita3K+ VPCK ports): bytes of each register word that hold real data
        const int type_size = static_cast<int>(get_data_type_size(dest.type));
        for (int i = 0; i < 4; i++) {
            if (!(dest_mask & (1 << i)))
                continue;
            const uint32_t byte_off = i * type_size;
            const uint32_t word = (dest.num + shift_offset + byte_off / 4) & 0xFFFFFF;
            const uint32_t key = (static_cast<uint32_t>(dest.bank) << 24) | word;
            if (m_store_from_texture_sample || is_integer_data_type(dest.type)) {
                const std::uint8_t lane_bytes = static_cast<std::uint8_t>(((type_size >= 4) ? 0xFu : ((1u << type_size) - 1)) << (byte_off % 4));
                m_vpck_written_bytes[key] |= lane_bytes;
            } else {
                m_vpck_written_bytes.erase(key);
            }
        }
    }
    utils::store(]=])
    vitox_substitute(vita3k/shader/src/translator/data.cpp vx_data.cpp
[=[        source = utils::convert_to_int(m_b, m_util_funcs, source, inst.opr.dest.type, scale);
    }

    store(inst.opr.dest, source, dest_mask, dest_repeat_offset);
]=]
[=[        source = utils::convert_to_int(m_b, m_util_funcs, source, inst.opr.dest.type, scale);
    }

    // Vitox 0.3.3.2 (Vita3K+ 6fc25451/4dbb1c3a/1d4d85e7): VPCK into a packed integer slot zero-fills the slot's lanes
    // nothing has written yet, like the hardware (old register contents leaked into later 32-bit reads, e.g. IMAD)
    Imm4 vitox_store_mask = dest_mask;
    const int vitox_type_size = static_cast<int>(get_data_type_size(inst.opr.dest.type));
    const uint32_t vitox_base_reg = (inst.opr.dest.num + dest_repeat_offset) & 0xFFFFFF;
    const auto vitox_byte_key = [&](uint32_t word) {
        return (static_cast<uint32_t>(inst.opr.dest.bank) << 24) | (word & 0xFFFFFF);
    };
    if (::vitox_texdiag_mode != 41 && is_integer_data_type(inst.opr.dest.type) && vitox_type_size < 4) {
        const auto bytes_written = [&](uint32_t word) -> std::uint8_t {
            const auto ite = m_vpck_written_bytes.find(vitox_byte_key(word));
            return (ite == m_vpck_written_bytes.end()) ? 0 : ite->second;
        };
        const int pack = (vitox_type_size == 1) ? 4 : 2;
        Imm4 expanded = 0;
        for (int s = 0; s < 4; s += pack) {
            const Imm4 slot_bits = ((1 << pack) - 1) << s;
            if (dest_mask & slot_bits)
                expanded |= slot_bits;
        }
        Imm4 zero_lanes = 0;
        for (int i = 0; i < 4; i++) {
            if (!(expanded & (1 << i)) || (dest_mask & (1 << i)))
                continue;
            const uint32_t byte_off = i * vitox_type_size;
            const std::uint8_t lane_bytes = static_cast<std::uint8_t>(((1u << vitox_type_size) - 1) << (byte_off % 4));
            if ((bytes_written(vitox_base_reg + byte_off / 4) & lane_bytes) == 0)
                zero_lanes |= static_cast<Imm4>(1 << i);
        }
        const Imm4 target_mask = dest_mask | zero_lanes;
        if (zero_lanes != 0) {
            const spv::Id comp_type = m_b.isScalar(source) ? m_b.getTypeId(source) : m_b.getContainedTypeId(m_b.getTypeId(source));
            const spv::Id zero_val = m_b.isUintType(comp_type) ? m_b.makeUintConstant(0) : m_b.makeIntConstant(0);
            std::vector<spv::Id> comps;
            int src_idx = 0;
            for (int i = 0; i < 4; i++) {
                if (!(target_mask & (1 << i)))
                    continue;
                if (dest_mask & (1 << i)) {
                    if (m_b.getNumComponents(source) == 1)
                        comps.push_back(source);
                    else
                        comps.push_back(m_b.createCompositeExtract(source, comp_type, src_idx));
                    src_idx++;
                } else {
                    comps.push_back(zero_val);
                }
            }
            if (comps.size() == 1)
                source = comps[0];
            else
                source = m_b.createCompositeConstruct(utils::make_vector_or_scalar_type(m_b, comp_type, static_cast<int>(comps.size())), comps);
            vitox_store_mask = target_mask;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!(vitox_store_mask & (1 << i)))
            continue;
        const uint32_t byte_off = i * vitox_type_size;
        const std::uint8_t lane_bytes = static_cast<std::uint8_t>(((vitox_type_size >= 4) ? 0xFu : ((1u << vitox_type_size) - 1)) << (byte_off % 4));
        m_vpck_written_bytes[vitox_byte_key(vitox_base_reg + byte_off / 4)] |= lane_bytes;
    }
    m_store_from_vpck = true;
    store(inst.opr.dest, source, vitox_store_mask, dest_repeat_offset);
    m_store_from_vpck = false;
]=])
    set(_m6b2_shader_rel translator/branch_cond translator/special translator/illegal usse_decode_helpers) # Vitox 0.3.3.2: the others are patched (vx_*.cpp)
    # gxp_parser: patched m9a10_gxp_parser.cpp; spirv_recompiler: patched m9a10_spirv_recompiler.cpp (0.0.24.164)
    list(TRANSFORM _m6b2_shader_rel PREPEND "${VITA3K}/vita3k/shader/src/" OUTPUT_VARIABLE _m6b2_shader)
    list(TRANSFORM _m6b2_shader APPEND ".cpp")
    add_library(vitox_m6b2_shader STATIC EXCLUDE_FROM_ALL ${_m6b2_shader} "${CMAKE_BINARY_DIR}/vitox-patched/vx_alu.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/m9a10_gxp_parser.cpp"
        "${CMAKE_BINARY_DIR}/vitox-patched/m9a10_spirv_recompiler.cpp"
        "${CMAKE_BINARY_DIR}/vitox-patched/vx_ialu.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vx_data.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vx_texture.cpp"
        "${CMAKE_BINARY_DIR}/vitox-patched/vx_utils.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vx_usse_disasm.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vx_usse_program_analyzer.cpp"
        "${CMAKE_BINARY_DIR}/vitox-patched/vx_usse_translator_entry.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/vx_usse_utilities.cpp")
    vitox_m5a_flags(vitox_m6b2_shader)
    # Vitox 0.3.2.9 DIAGNOSTIC: texdiag 33 = the EXTERNAL repeat-mode register advance before upstream 6f8e4e23 (own shader cache)
    vitox_substitute(vita3k/shader/include/shader/usse_translator.h include/shader/usse_translator.h
[=[#pragma once
]=]
[=[#pragma once
extern int vitox_texdiag_mode; // Vitox 0.3.2.9 DIAGNOSTIC (texdiag 33)
]=]
[=[        if (repeat_mode == RepeatMode::EXTERNAL) {
            if (bank == RegisterBank::FPINTERNAL) {
                return repeat_index;]=]
[=[        if (repeat_mode == RepeatMode::EXTERNAL) {
            if (bank == RegisterBank::FPINTERNAL) {
                return ::vitox_texdiag_mode == 33 ? 0 : repeat_index; // Vitox 0.3.2.9 DIAGNOSTIC: 33 = before 6f8e4e23]=]
[=[    spv::Id do_alu_op(Instruction &inst, const Imm4 source_mask, const Imm4 possible_dest_mask);
]=]
[=[    spv::Id do_alu_op(Instruction &inst, const Imm4 source_mask, const Imm4 possible_dest_mask);

    // Vitox 0.3.3.2 (Vita3K+ VPCK ports): per 32-bit register word (bank << 24 | word), the bytes holding real data
    std::map<uint32_t, std::uint8_t> m_vpck_written_bytes;
    bool m_store_from_vpck{ false };
    bool m_store_from_texture_sample{ false };

public:
    void vitox_seed_entry_populated_pa(std::uint32_t reg_count) {
        for (std::uint32_t r = 0; r < reg_count; r++)
            m_vpck_written_bytes[(static_cast<std::uint32_t>(RegisterBank::PRIMATTR) << 24) | (r & 0xFFFFFF)] = 0xF;
    }
]=])
    target_include_directories(vitox_m6b2_shader BEFORE PRIVATE "${CMAKE_BINARY_DIR}/vitox-patched/include")
    target_include_directories(vitox_m6b2_shader PRIVATE "${VITA3K}/vita3k/shader/include" "${VITA3K}/vita3k/features/include")
    target_link_libraries(vitox_m6b2_shader PRIVATE SPIRV spirv-cross-glsl)
endif()
foreach (t vitox_m6b_renderer_init vitox_m6b_vk_create)
    target_link_libraries(${t} PRIVATE vitox_m6b2_renderer_deps)
    if (VITOX_M6B2_SHADER)
        target_link_libraries(${t} PRIVATE vitox_m6b2_shader)
    endif()
endforeach()
message(STATUS "Vitox M6B.2 renderer deps: gxm=${VITOX_M6B2_GXM} version=${VITOX_M6B2_VERSION} hash=${VITOX_M6B2_HASH} overlay=${VITOX_M6B2_OVERLAY} lang=${VITOX_M6B2_LANG} sysinfo=${VITOX_M6B2_SYSINFO} shader=${VITOX_M6B2_SHADER}")

# ---- M6B part E (BUILD-ONLY / link probe): ngs::init closure with Vita3K's prebuilt FFmpeg ------
# Vita3K's ffmpeg-core e744193 ffmpeg-windows-x64.zip (sha256 d8e53a3f...ec7c), static libs built with
# the STATIC CRT (/DEFAULTLIB:libcmt). The probe links them into a /MD app-CRT DLL with
# /NODEFAULTLIB:libcmt.lib to see what still resolves, and which Win32 imports end up in the image.
set(VITOX_FFMPEG_PREBUILT "C:/Vitox/toolchain/ffmpeg-e744193" CACHE PATH "Vita3K ffmpeg-core prebuilt (inventory only)")
set(_m6b_ngs ${VITA3K}/vita3k/ngs/src/modules/atrac9.cpp ${VITA3K}/vita3k/ngs/src/modules/compressor.cpp ${VITA3K}/vita3k/ngs/src/modules/delay.cpp
    ${VITA3K}/vita3k/ngs/src/modules/distortion.cpp ${VITA3K}/vita3k/ngs/src/modules/envelope.cpp ${VITA3K}/vita3k/ngs/src/modules/equalizer.cpp
    ${VITA3K}/vita3k/ngs/src/modules/filter.cpp ${VITA3K}/vita3k/ngs/src/modules/generator.cpp ${VITA3K}/vita3k/ngs/src/modules/mixer.cpp
    ${VITA3K}/vita3k/ngs/src/modules/output.cpp ${VITA3K}/vita3k/ngs/src/modules/pauser.cpp ${VITA3K}/vita3k/ngs/src/modules/pitchshift.cpp
    ${VITA3K}/vita3k/ngs/src/modules/player.cpp ${VITA3K}/vita3k/ngs/src/modules/reverb.cpp ${VITA3K}/vita3k/ngs/src/definitions.cpp
    ${VITA3K}/vita3k/ngs/src/ngs.cpp ${VITA3K}/vita3k/ngs/src/rate_resampler.cpp ${VITA3K}/vita3k/ngs/src/route.cpp ${VITA3K}/vita3k/ngs/src/scheduler.cpp)
set(_m6b_codec ${VITA3K}/vita3k/codec/src/atrac9.cpp ${VITA3K}/vita3k/codec/src/decoder.cpp ${VITA3K}/vita3k/codec/src/aac.cpp
    ${VITA3K}/vita3k/codec/src/h264.cpp ${VITA3K}/vita3k/codec/src/mjpeg.cpp ${VITA3K}/vita3k/codec/src/mp3.cpp ${VITA3K}/vita3k/codec/src/pcm.cpp
    ${VITA3K}/vita3k/codec/src/player.cpp)
file(GLOB _m6b_atrac9 "${VITA3K}/external/LibAtrac9/C/src/*.c")
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_ngs_init.cpp.tmp"
"// Generated (Vitox M6B inventory): link closure of ngs::init (no audio backend).\n\
#include <ngs/state.h>\n#include <mem/state.h>\n\
extern \"C\" __declspec(dllexport) bool vitox_m6b_ngs_init(ngs::State &ngs, MemState &mem) { return ngs::init(ngs, mem); }\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m6b/inv_ngs_init.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m6b/inv_ngs_init.cpp" ONLY_IF_DIFFERENT)
add_library(vitox_m6b_ngs_init SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m6b/inv_ngs_init.cpp" ${_m6b_ngs} ${_m6b_codec} ${_m6b_atrac9})
vitox_m5a_flags(vitox_m6b_ngs_init)
target_include_directories(vitox_m6b_ngs_init PRIVATE "${VITA3K}/vita3k/ngs/include" "${VITA3K}/vita3k/codec/include" "${VITA3K}/external/LibAtrac9/C/src")
target_link_libraries(vitox_m6b_ngs_init PRIVATE vitox_hle
    "${VITOX_FFMPEG_PREBUILT}/avformat.lib" "${VITOX_FFMPEG_PREBUILT}/avcodec.lib" "${VITOX_FFMPEG_PREBUILT}/swscale.lib"
    "${VITOX_FFMPEG_PREBUILT}/swresample.lib" "${VITOX_FFMPEG_PREBUILT}/avutil.lib" bcrypt)
target_link_options(vitox_m6b_ngs_init PRIVATE "/NODEFAULTLIB:libcmt.lib" "/NODEFAULTLIB:oldnames.lib")

# Record exactly what was inventoried.
execute_process(COMMAND git -C "${VITA3K}" rev-parse HEAD OUTPUT_VARIABLE _v3k OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
message(STATUS "Vitox M3 inventory: Vita3K ${_v3k}")

# ---- M6C (0.0.13.0): renderer-only Xbox proof - the probe TU linked into the app with the renderer libraries ----
add_library(vitox_m6c_probe STATIC EXCLUDE_FROM_ALL "${VITOX_M3}/core-probe/vitox_renderer_probe.cpp")
vitox_m5a_flags(vitox_m6c_probe)
target_include_directories(vitox_m6c_probe PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe")
target_link_libraries(vitox_m6c_probe PRIVATE vitox_m6b_renderer vitox_m6b2_renderer_deps vitox_m6b2_shader vitox_hle)

# ---- M7A (0.0.14.x): first REAL guest SceGxm visual homebrew (VITOX0002) ----------------------------
# The real SceGxm / SceDisplay module TUs (the 8 NIDs VITOX0002 imports are bound through vitox_import_dispatch),
# Vita3K's display.cpp (vblank thread, wait_vblank; its two input-runtime calls compiled out, see below),
# float_to_half.cpp, and xxHash (SceGxm.cpp uses the x86 dispatcher). Nothing else is substituted.
# M7A display (user-approved): only the vblank thread's two input-runtime calls are compiled out and counted
vitox_substitute(vita3k/display/src/display.cpp m7a_display.cpp
[=[#include <touch/functions.h>
]=]
[=[#include <touch/functions.h>
#ifdef VITOX_UWP
#include <vitox_vblank_input_disabled.h> // Vitox shim (M7A)
#endif
]=])
# upstream-sync: upstream's vblank thread runs touch_vsync_update + refresh_motion itself (Vitox's patch is upstream now)
# M9A.10 (0.0.24.111): after a precomputed draw, sceGxmDraw sent its uniform buffers BEFORE switching the render
# context back to the context's programs, so (memory mapping off) the uniform_buffer commands were laid out with the
# precomputed program's offsets/sizes and the draw read garbage uniforms (Gravity Rush: flickering stretched geometry).
# The program re-set now comes first; with memory mapping on the order does not matter, so upstream behaviour is kept.
# 0.5.0.85 PERF: renderer commands that do not fit the game's ring come from a free list instead of the heap (about 20 000
# per frame, allocated by the game's thread and freed by the render thread); the index scan uses SSE4.1.
vitox_substitute(vita3k/modules/SceGxm/SceGxm.cpp m9a10_SceGxm.cpp
[=[struct SceGxmContext {]=]
[=[#include <mutex>
#include <smmintrin.h>
namespace {
// Vitox 0.5.0.85: free list of renderer commands. Each thread has a list it takes from and a list it gives back to; whole
// batches move between threads under the lock. The memory is kept for the next session.
constexpr unsigned VITOX_CMD_BATCH = 512;
union VitoxCmdNode {
    struct {
        VitoxCmdNode *next;       // in the batch
        VitoxCmdNode *next_batch; // first node of a batch: the next batch
    } link;
    alignas(renderer::Command) unsigned char storage[sizeof(renderer::Command)];
};
std::mutex vitox_cmd_m;
VitoxCmdNode *vitox_cmd_batches = nullptr;
constinit thread_local VitoxCmdNode *vitox_cmd_take = nullptr;
constinit thread_local VitoxCmdNode *vitox_cmd_give = nullptr;
constinit thread_local unsigned vitox_cmd_given = 0;

renderer::Command *vitox_cmd_alloc() {
    VitoxCmdNode *n = vitox_cmd_take;
    if (!n) {
        {
            const std::lock_guard<std::mutex> lock(vitox_cmd_m);
            n = vitox_cmd_batches;
            if (n)
                vitox_cmd_batches = n->link.next_batch;
        }
        if (!n) {
            n = new VitoxCmdNode[VITOX_CMD_BATCH];
            for (unsigned i = 0; i < VITOX_CMD_BATCH; i++)
                n[i].link.next = i + 1 < VITOX_CMD_BATCH ? &n[i + 1] : nullptr;
        }
    }
    vitox_cmd_take = n->link.next;
    return new (n->storage) renderer::Command;
}

void vitox_cmd_free(renderer::Command *cmd) {
    VitoxCmdNode *n = reinterpret_cast<VitoxCmdNode *>(cmd);
    n->link.next = vitox_cmd_give;
    vitox_cmd_give = n;
    if (++vitox_cmd_given < VITOX_CMD_BATCH)
        return;
    vitox_cmd_give = nullptr;
    vitox_cmd_given = 0;
    const std::lock_guard<std::mutex> lock(vitox_cmd_m);
    n->link.next_batch = vitox_cmd_batches;
    vitox_cmd_batches = n;
}

// the highest index of a draw (0 indices: 0)
size_t vitox_max_index(const uint16_t *p, size_t n) {
    size_t i = 0;
    uint16_t m = 0;
    if (n >= 16) {
        __m128i a = _mm_setzero_si128(), b = a;
        for (; i + 16 <= n; i += 16) {
            a = _mm_max_epu16(a, _mm_loadu_si128(reinterpret_cast<const __m128i *>(p + i)));
            b = _mm_max_epu16(b, _mm_loadu_si128(reinterpret_cast<const __m128i *>(p + i + 8)));
        }
        // the minimum of the inverted values is the inverted maximum
        a = _mm_xor_si128(_mm_max_epu16(a, b), _mm_set1_epi16(-1));
        m = static_cast<uint16_t>(~_mm_extract_epi16(_mm_minpos_epu16(a), 0));
    }
    for (; i < n; i++)
        m = p[i] > m ? p[i] : m;
    return m;
}
size_t vitox_max_index(const uint32_t *p, size_t n) {
    uint32_t m = 0;
    for (size_t i = 0; i < n; i++)
        m = p[i] > m ? p[i] : m;
    return m;
}
} // namespace

struct SceGxmContext {]=]
[=[                new_command = new renderer::Command;
]=]
[=[                new_command = vitox_cmd_alloc(); // Vitox 0.5.0.85
]=]
[=[                delete cmd;
]=]
[=[                vitox_cmd_free(cmd); // Vitox 0.5.0.85
]=]
[=[static_assert(sizeof(SceGxmContext) + 4 <= 2048);
]=]
[=[static_assert(sizeof(SceGxmContext) + 4 <= 2048);

// Vitox 0.5.0.85: calls on an immediate context never call back into the game (fast imports, vitox_import_dispatch.cpp)
bool vitox_gxm_context_immediate(const MemState &mem, uint32_t address) {
    return address && Ptr<const SceGxmContext>(address).get(mem)->state.type == SCE_GXM_CONTEXT_TYPE_IMMEDIATE;
}
]=]
[=[*std::max_element(&data[0], &data[indexCount]);]=]
[=[vitox_max_index(data, indexCount); // Vitox 0.5.0.85]=]
[=[*std::max_element(&data[0], &data[draw->vertex_count]);]=]
[=[vitox_max_index(data, draw->vertex_count); // Vitox 0.5.0.85]=]
[=[        if (old_sync != new_sync) {
            if (renderer::wishlist(new_sync, display_callback->new_sync_timestamp) == renderer::SyncWaitResult::Shutdown) {
                return;
            }
        }
]=]
[=[        extern int vitox_texdiag_mode; // Vitox 0.2.0.44 PERF mode 26: flip without waiting for the new frame's rendering
        // (the render thread is in order, so the frame is complete when it is presented); saves the render latency per frame
        extern bool vitox_fps60_mode; // Vitox 0.2.0.46: the 60 FPS mode flips early too
        if (old_sync != new_sync && vitox_texdiag_mode != 26 && vitox_texdiag_mode != 27 && !vitox_fps60_mode) {
            if (renderer::wishlist(new_sync, display_callback->new_sync_timestamp) == renderer::SyncWaitResult::Shutdown) {
                return;
            }
        }
]=]
[=[    gxmSetUniformBuffers(*emuenv.renderer, emuenv.gxm, context, vertex_program_gxp, context->state.vertex_uniform_buffers, gxm_vertex_program.renderer_data->uniform_buffer_sizes,
        emuenv.mem);
    gxmSetUniformBuffers(*emuenv.renderer, emuenv.gxm, context, fragment_program_gxp, context->state.fragment_uniform_buffers, gxm_fragment_program.renderer_data->uniform_buffer_sizes,
        emuenv.mem);

    if (context->last_precomputed) {
        // Need to re-set the data

        renderer::set_program(*emuenv.renderer, context->renderer.get(), context->state.vertex_program, false);
        renderer::set_program(*emuenv.renderer, context->renderer.get(), context->state.fragment_program, true);

        context->last_precomputed = false;
    }
]=]
[=[    // Vitox M9A.10: re-set the programs BEFORE the uniform buffers (the render thread lays them out per program)
    if (context->last_precomputed) {
        // Need to re-set the data

        renderer::set_program(*emuenv.renderer, context->renderer.get(), context->state.vertex_program, false);
        renderer::set_program(*emuenv.renderer, context->renderer.get(), context->state.fragment_program, true);

        context->last_precomputed = false;
    }

    gxmSetUniformBuffers(*emuenv.renderer, emuenv.gxm, context, vertex_program_gxp, context->state.vertex_uniform_buffers, gxm_vertex_program.renderer_data->uniform_buffer_sizes,
        emuenv.mem);
    gxmSetUniformBuffers(*emuenv.renderer, emuenv.gxm, context, fragment_program_gxp, context->state.fragment_uniform_buffers, gxm_fragment_program.renderer_data->uniform_buffer_sizes,
        emuenv.mem);
]=]
[=[        emuenv.gxm.last_immediate_context = immediate_context->second;

    context->state.active = false;
    return 0;
}

EXPORT(int, sceGxmExecuteCommandList]=]
[=[        emuenv.gxm.last_immediate_context = immediate_context->second;

    {
        extern int vitox_texdiag_mode; // Vitox 0.2.0.11 DIAGNOSTIC (m9a6_texture_cache.cpp)
        if (vitox_texdiag_mode == 7) // synchronous rendering: wait until the render thread has processed this scene
            renderer::finish(*emuenv.renderer, context->renderer.get());
    }
    context->state.active = false;
    return 0;
}

EXPORT(int, sceGxmExecuteCommandList]=]
[=[    FragmentProgramCache::const_iterator cached = shaderPatcher->fragment_program_cache.find(key);
    if (cached != shaderPatcher->fragment_program_cache.end()) {]=]
[=[    FragmentProgramCache::const_iterator cached = shaderPatcher->fragment_program_cache.find(key);
    extern int vitox_texdiag_mode; // Vitox 0.3.2.9 DIAGNOSTIC: 39 = never reuse a cached fragment program (upstream 4c4edc37 key)
    if (vitox_texdiag_mode == 39 && cached != shaderPatcher->fragment_program_cache.end()) {
        static bool vitox_logged = false;
        if (!vitox_logged) {
            vitox_logged = true;
            LOG_INFO("Vitox texdiag 39: fragment program cache hit ignored (a new program is created)");
        }
        cached = shaderPatcher->fragment_program_cache.end();
    }
    if (cached != shaderPatcher->fragment_program_cache.end()) {]=])
add_library(vitox_m7a_gxm STATIC EXCLUDE_FROM_ALL
    "${CMAKE_BINARY_DIR}/vitox-patched/m9a10_SceGxm.cpp" "${VITA3K}/vita3k/modules/SceDisplay/SceDisplay.cpp"
    "${VITA3K}/vita3k/modules/SceDriverUser/SceDisplayUser.cpp" "${VITA3K}/vita3k/util/src/float_to_half.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/m7a_display.cpp" "${VITOX_M3}/compat/vitox_vblank_input_disabled.cpp"
    # upstream-sync (late 2026): the vblank thread re-applies cheat codes (vita3k/cheat)
    "${VITA3K}/vita3k/cheat/src/cheat.cpp" "${VITA3K}/vita3k/cheat/src/parser.cpp" "${VITA3K}/vita3k/cheat/src/search.cpp"
    "${VITA3K}/external/xxHash/xxhash.c" "${VITA3K}/external/xxHash/xxh_x86dispatch.c")
vitox_m5a_flags(vitox_m7a_gxm)
target_include_directories(vitox_m7a_gxm PRIVATE "${VITOX_M3}/compat" "${VITA3K}/vita3k/modules" "${VITA3K}/vita3k/modules/SceGxm" "${VITA3K}/external/xxHash")
set_source_files_properties("${VITA3K}/external/xxHash/xxhash.c" "${VITA3K}/external/xxHash/xxh_x86dispatch.c"
    PROPERTIES COMPILE_OPTIONS "/FI${VITOX_M3}/compat/vitox_compat.h")
# Link-closure inventory (never packaged): the 8 selected exports + the real renderer stack
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m7a/inv_gxm.cpp.tmp"
"// Generated (Vitox M7A inventory): link closure of the VITOX0002 SceGxm/SceDisplay exports.\n\
#include <module/bridge.h>\n\
extern const ImportFn import_sceGxmInitialize, import_sceGxmMapMemory, import_sceGxmTerminate, import_sceGxmTransferFill,\n\
    import_sceGxmTransferFinish, import_sceGxmUnmapMemory, import_sceDisplaySetFrameBuf, import_sceDisplayWaitVblankStart;\n\
extern \"C\" __declspec(dllexport) const ImportFn *vitox_m7a_exports[] = { &import_sceGxmInitialize, &import_sceGxmMapMemory,\n\
    &import_sceGxmTerminate, &import_sceGxmTransferFill, &import_sceGxmTransferFinish, &import_sceGxmUnmapMemory,\n\
    &import_sceDisplaySetFrameBuf, &import_sceDisplayWaitVblankStart };\n")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m7a/inv_gxm.cpp.tmp" "${CMAKE_BINARY_DIR}/vitox-m7a/inv_gxm.cpp" ONLY_IF_DIFFERENT)
add_library(vitox_m7a_inv SHARED EXCLUDE_FROM_ALL "${CMAKE_BINARY_DIR}/vitox-m7a/inv_gxm.cpp")
vitox_m5a_flags(vitox_m7a_inv)
target_link_libraries(vitox_m7a_inv PRIVATE vitox_m7a_gxm vitox_m6b_renderer vitox_m6b2_renderer_deps vitox_m6b2_shader vitox_hle
    vitox_emuenv vitox_core)
# M7A probe TU (linked into the app with vitox_m7a_gxm + the renderer libraries)
add_library(vitox_m7a_probe STATIC EXCLUDE_FROM_ALL "${VITOX_M3}/core-probe/vitox_gxm_homebrew_probe.cpp")
vitox_m5a_flags(vitox_m7a_probe)
target_include_directories(vitox_m7a_probe PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe")
# M7B.1 differential control: the M6B DXC SPIR-V header only (Vitox-M2/src/vitox_m6b_shaders.h)
set_property(SOURCE "${VITOX_M3}/core-probe/vitox_gxm_homebrew_probe.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "C:/Vitox/Vitox-M2/src")
target_link_libraries(vitox_m7a_probe PRIVATE vitox_m7a_gxm vitox_m6b_renderer vitox_m6b2_renderer_deps vitox_m6b2_shader vitox_hle)

# ---- M8A: user-selectable homebrew launcher (generic; core-probe/vitox_homebrew_launcher.cpp) ----
# Inventory of every EXPORT(ret, name, ...) in vita3k/modules, used ONLY to classify a homebrew's imports that are not in
# the selected dispatcher (implemented in Vita3K / UNIMPLEMENTED stub / absent). It links nothing and calls nothing.
file(GLOB_RECURSE _m8a_mod_srcs "${VITA3K}/vita3k/modules/*.cpp")
set(_m8a_inc "// Generated by Vitox M8A (core-build/CMakeLists.txt) from vita3k/modules/**/*.cpp: VITOX_EXPORT(name, module dir, stub)\n")
set(_m8a_n 0)
set(_m8a_nstub 0)
foreach (_f ${_m8a_mod_srcs})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_f}")
    file(READ "${_f}" _t)
    string(REPLACE ";" " " _t "${_t}")       # list separator
    string(REPLACE "[" " " _t "${_t}")       # bracket list nesting
    string(REPLACE "]" " " _t "${_t}")
    get_filename_component(_d "${_f}" DIRECTORY)
    get_filename_component(_mod "${_d}" NAME)
    string(REGEX MATCHALL "EXPORT\\([^,()]+, *[A-Za-z_][A-Za-z_0-9]*" _ms "${_t}")
    string(REGEX MATCHALL "EXPORT\\([^,()]+, *[A-Za-z_][A-Za-z_0-9]*\\) *{[^}]*return UNIMPLEMENTED\\(\\)" _stubs "${_t}")
    set(_stub_names "")
    foreach (_s ${_stubs})
        string(REGEX REPLACE "^EXPORT\\([^,()]+, *([A-Za-z_][A-Za-z_0-9]*).*$" "\\1" _sn "${_s}")
        list(APPEND _stub_names "${_sn}")
    endforeach()
    foreach (_m ${_ms})
        string(REGEX REPLACE "^EXPORT\\([^,()]+, *([A-Za-z_][A-Za-z_0-9]*)$" "\\1" _name "${_m}")
        if (_name STREQUAL "name")
            continue() # the macro definition itself
        endif()
        list(FIND _stub_names "${_name}" _is_stub)
        if (_is_stub EQUAL -1)
            string(APPEND _m8a_inc "VITOX_EXPORT(\"${_name}\", \"${_mod}\", false)\n")
        else()
            string(APPEND _m8a_inc "VITOX_EXPORT(\"${_name}\", \"${_mod}\", true)\n")
            math(EXPR _m8a_nstub "${_m8a_nstub} + 1")
        endif()
        math(EXPR _m8a_n "${_m8a_n} + 1")
    endforeach()
endforeach()
file(WRITE "${CMAKE_BINARY_DIR}/vitox-m8a/vitox_vita3k_exports.inc.tmp" "${_m8a_inc}")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-m8a/vitox_vita3k_exports.inc.tmp" "${CMAKE_BINARY_DIR}/vitox-m8a/vitox_vita3k_exports.inc" ONLY_IF_DIFFERENT)
message(STATUS "Vitox M8A: Vita3K export inventory ${_m8a_n} exports (${_m8a_nstub} UNIMPLEMENTED stubs) from vita3k/modules")
add_library(vitox_m8a_launcher STATIC EXCLUDE_FROM_ALL "${VITOX_M3}/core-probe/vitox_homebrew_launcher.cpp")
vitox_m5a_flags(vitox_m8a_launcher)
target_include_directories(vitox_m8a_launcher PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe" "${CMAKE_BINARY_DIR}/vitox-m8a" "${VITA3K}/vita3k/ctrl/include"
    "${VITA3K}/vita3k/ngs/include") # M9A.7
target_link_libraries(vitox_m8a_launcher PRIVATE vitox_m7a_gxm vitox_m6b_renderer vitox_m6b2_renderer_deps vitox_m6b2_shader vitox_hle)

# ---- M8C.1: staged firmware installer (user-approved; user-supplied PUPs, isolated staging root) ----
# Vita3K's REAL installer TUs unchanged (pup.cpp, exfat.cpp, libfat16) + the M5A-prepared sce_utils.cpp (U3 lexical
# substitution). The ONLY change for WindowsStore: <openssl/evp.h> resolves to compat/openssl-shim (8 EVP functions over
# BCrypt, compat/vitox_evp_bcrypt.cpp). That shim directory is on this target's include path only.
# 0.6.0.5: libfat16 read a long file name's characters one past the end of the entry (index checked after the read).
# With the entry at the end of a heap page this was an access violation: seen on the One X during the firmware install.
vitox_substitute(external/libfat16/src/fat16.cpp fat16.cpp
[=[while (extended_entries[j].name_part_1[i] != 0 && i < 5) {]=]
[=[while (i < 5 && extended_entries[j].name_part_1[i] != 0) { // Vitox: bounds first]=]
[=[while (extended_entries[j].name_part_2[i] != 0 && i < 6) {]=]
[=[while (i < 6 && extended_entries[j].name_part_2[i] != 0) { // Vitox: bounds first]=]
[=[while (extended_entries[j].name_part_3[i] != 0 && i < 2) {]=]
[=[while (i < 2 && extended_entries[j].name_part_3[i] != 0) { // Vitox: bounds first]=])
add_library(vitox_m8c_firmware STATIC EXCLUDE_FROM_ALL
    "${VITA3K}/vita3k/packages/src/pup.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/sce_utils.cpp"
    "${VITA3K}/vita3k/packages/src/exfat.cpp"
    "${CMAKE_BINARY_DIR}/vitox-patched/fat16.cpp"
    "${VITOX_M3}/compat/vitox_evp_bcrypt.cpp" # (vitox_lexical_relative.cpp: already in vitox_hostio)
    "${VITOX_M3}/core-probe/vitox_firmware_stage.cpp"
    "${VITOX_M3}/core-probe/vitox_pgf_lle_probe.cpp") # M8C.2 (user-approved): staged real LLE PGF precheck
vitox_m5a_flags(vitox_m8c_firmware)
target_include_directories(vitox_m8c_firmware BEFORE PRIVATE "${VITOX_M3}/compat/openssl-shim")
target_include_directories(vitox_m8c_firmware PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe" "${VITA3K}/vita3k/packages/include"
    "${VITA3K}/vita3k/packages/src" "${VITA3K}/external/libfat16/include" "${VITA3K}/external/vita-toolchain/src")
target_link_libraries(vitox_m8c_firmware PRIVATE miniz vitox_hle)

# ---- 0.0.29.1 (user-approved 2026-11-04): NoNpDrm install-time decryption, as upstream decrypt_install_nonpdrm ----
# psvpfstools (psvpfsparser + libzRIF + libb64 + its bundled zlib) UNCHANGED, except: OpenSSLCryptoOperations.cpp and
# CryptoOperationsFactory.cpp are replaced by compat/vitox_pfs_crypto_bcrypt.cpp (the same ICryptoOperations over BCrypt;
# OpenSSL is not available for WindowsStore). zlib's gz* file layer is not built (unused). The app links vitox_pfs.lib.
set(VITOX_PSVPFS_VITA3K "${VITA3K}" CACHE PATH "Vita3K tree whose external/psvpfstools is built (upstream-sync: can stay on the older one)")
set(_pfs "${VITOX_PSVPFS_VITA3K}/external/psvpfstools")
set(_pfs_p "${_pfs}/psvpfsparser")
# Guarded substitution (the U3 rule): std::filesystem::relative() calls weakly_canonical, which opens the ancestors of
# the path (D:\, D:\DevelopmentFiles) and fails with "Access is denied" inside the app container. The source path comes
# from iterating source_root itself, so the lexical relative path is the same.
set(_vx_v3k_saved "${VITA3K}")
set(VITA3K "${VITOX_PSVPFS_VITA3K}")
vitox_substitute(external/psvpfstools/psvpfsparser/Utils.cpp pfs_Utils.cpp
[=[   psvpfs::path dest_path = dest_root / psvpfs::relative(source_path, source_root);]=]
[=[   psvpfs::path dest_path = dest_root / source_path.lexically_relative(source_root); // Vitox shim (U3: no weakly_canonical)]=])
set(VITA3K "${_vx_v3k_saved}")
add_library(vitox_pfs STATIC EXCLUDE_FROM_ALL
    "${_pfs_p}/FilesDbParser.cpp" "${_pfs_p}/HashTree.cpp" "${_pfs_p}/NodeIcvCalculator.cpp" "${_pfs_p}/PfsCryptEngine.cpp"
    "${_pfs_p}/PfsCryptEngineBase.cpp" "${_pfs_p}/PfsCryptEngineSelectors.cpp" "${_pfs_p}/PfsKeyGenerator.cpp" "${_pfs_p}/PfsKeys.cpp"
    "${_pfs_p}/SceKernelUtilsForDriver.cpp" "${_pfs_p}/SceSblSsMgrForDriver.cpp" "${_pfs_p}/SecretGenerator.cpp" "${_pfs_p}/UnicvDbParser.cpp"
    "${_pfs_p}/UnicvDbTypes.cpp" "${_pfs_p}/UnicvDbUtils.cpp" "${CMAKE_BINARY_DIR}/vitox-patched/pfs_Utils.cpp" "${_pfs_p}/PsvPfsParserConfig.cpp" "${_pfs_p}/LocalKeyGenerator.cpp"
    "${_pfs_p}/LocalKeys.cpp" "${_pfs_p}/IcvPrimitives.cpp" "${_pfs_p}/FlagOperations.cpp" "${_pfs_p}/PfsPageMapper.cpp" "${_pfs_p}/PfsFilesystem.cpp"
    "${_pfs_p}/PfsFile.cpp" "${_pfs_p}/rif2zrif.cpp" "${_pfs_p}/zrif2rif.cpp" "${_pfs_p}/F00DFileKeyEncryptor.cpp" "${_pfs_p}/F00DKeyEncryptorFactory.cpp"
    "${_pfs_p}/F00DNativeKeyEncryptor.cpp"
    "${_pfs}/libzrif/src/keyflate.c" "${_pfs}/libzrif/src/licdec.cpp"
    "${_pfs}/libb64/src/cdecode.c" "${_pfs}/libb64/src/cencode.c"
    "${_pfs}/zlib/adler32.c" "${_pfs}/zlib/compress.c" "${_pfs}/zlib/crc32.c" "${_pfs}/zlib/deflate.c" "${_pfs}/zlib/infback.c" "${_pfs}/zlib/inffast.c"
    "${_pfs}/zlib/inflate.c" "${_pfs}/zlib/inftrees.c" "${_pfs}/zlib/trees.c" "${_pfs}/zlib/uncompr.c" "${_pfs}/zlib/zutil.c"
    "${VITOX_M3}/compat/vitox_pfs_crypto_bcrypt.cpp"
    "${VITOX_M3}/core-probe/vitox_nonpdrm.cpp")
target_include_directories(vitox_pfs PRIVATE "${_pfs_p}" "${_pfs}/libzrif/include" "${_pfs}/libb64/include" "${_pfs}/zlib" "${VITOX_M3}/core-probe")
target_compile_definitions(vitox_pfs PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
target_compile_options(vitox_pfs PRIVATE "/sdl-" "/W1" "/utf-8")
target_compile_features(vitox_pfs PRIVATE cxx_std_20)
target_link_libraries(vitox_pfs PRIVATE vitox_boost_headers)

# ---- M7B Phase A (0.0.15.x): open-shacccg (MIT, frangarcj/open-shacccg, pinned) compiler core for WindowsStore ----
# User-approved download 2026-10-19, pinned commit below. Only the dependency-free core (SPIR-V -> Typed Vita IR ->
# Machine IR -> USSE -> GXP); no glslang / SPIRV-Tools / SPIRV-Cross options, no Sony ABI shim, no host tool, and none
# of the repository's research/test fixtures (the public libvita2d .gxp files are never built, linked or packaged).
# It runs only inside the signed package (Smart App Control is not changed; nothing locally built runs on the PC).
set(VITOX_OPENSHACCG "C:/Vitox/toolchain/src/open-shacccg")
set(VITOX_OPENSHACCG_COMMIT "26da8ebc44717147d002c60d4a80cd6604aace7f")
execute_process(COMMAND git -C "${VITOX_OPENSHACCG}" rev-parse HEAD OUTPUT_VARIABLE _osc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (NOT _osc STREQUAL VITOX_OPENSHACCG_COMMIT)
    message(FATAL_ERROR "open-shacccg checkout is ${_osc}, expected the pinned ${VITOX_OPENSHACCG_COMMIT}")
endif()
set(_osc_srcs src/core/allocator.cpp src/core/compiler.cpp src/frontend/cg_compat.cpp src/spirv/spirv_cross_adapter.cpp
    src/spirv/spirv_pipeline.cpp src/spirv/spirv_reader.cpp src/backend/backend.cpp src/backend/machine_ir.cpp
    src/backend/program_builder.cpp src/backend/typed_ir.cpp src/backend/shader_profiles.cpp src/gxp/gxp_writer.cpp
    src/gxp/gxp_reader.cpp src/usse/usse.cpp)
list(TRANSFORM _osc_srcs PREPEND "${VITOX_OPENSHACCG}/")
add_library(vitox_m7b_openshacccg STATIC EXCLUDE_FROM_ALL ${_osc_srcs})
target_include_directories(vitox_m7b_openshacccg PUBLIC "${VITOX_OPENSHACCG}/include" PRIVATE "${VITOX_OPENSHACCG}/src")
target_compile_features(vitox_m7b_openshacccg PRIVATE cxx_std_17)
# MSVC: shader_profiles.cpp relies on <array> arriving transitively (GCC/libstdc++); force it instead of editing upstream
target_compile_options(vitox_m7b_openshacccg PRIVATE "/sdl-" "/bigobj" "/utf-8" "/EHsc" "/FIarray")
set_target_properties(vitox_m7b_openshacccg PROPERTIES FOLDER vitox)
message(STATUS "Vitox M7B: open-shacccg ${_osc} core (${VITOX_OPENSHACCG})")
# M7B Phase A probe TU (non-visual): our shader source -> open-shacccg -> GXP -> real Vita3K exports/recompiler/VK device
add_library(vitox_m7b_probe STATIC EXCLUDE_FROM_ALL "${VITOX_M3}/core-probe/vitox_shader_gen_probe.cpp")
vitox_m5a_flags(vitox_m7b_probe)
target_include_directories(vitox_m7b_probe PRIVATE "${VITOX_M3}/compat" "${VITOX_M3}/core-probe" "${VITOX_OPENSHACCG}/include")
target_link_libraries(vitox_m7b_probe PRIVATE vitox_m7b_openshacccg vitox_m7a_gxm vitox_m6b_renderer vitox_m6b2_renderer_deps vitox_m6b2_shader vitox_hle)
