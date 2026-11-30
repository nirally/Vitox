# Vitox M2 - out-of-tree WindowsStore build of Dynarmic (A32 frontend, x64 backend).
# Reads C:\Vitox\Vita3K\external\dynarmic as-is; nothing is written into the Vita3K tree.
cmake_minimum_required(VERSION 3.20)
project(vitox_m2_dynarmic CXX C)

set(VITOX_DYNARMIC_SOURCE "C:/Vitox/Vita3K/external/dynarmic" CACHE PATH "Dynarmic source (read-only)")
set(VITOX_BOOST_INCLUDE "C:/Vitox/Vita3K/external/boost" CACHE PATH "Boost headers (header-only use)")

if (NOT CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
    message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=WindowsStore -DCMAKE_SYSTEM_VERSION=10.0")
endif()

# Same choices as Vita3K's external/CMakeLists.txt, plus W^X support for the AppContainer.
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_FRONTENDS "A32" CACHE STRING "" FORCE)
set(DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT ON CACHE BOOL "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)

# Boost is header-only for Dynarmic.
set(Boost_INCLUDE_DIR "${VITOX_BOOST_INCLUDE}" CACHE PATH "" FORCE)
set(Boost_NO_SYSTEM_PATHS ON)

add_subdirectory("${VITOX_DYNARMIC_SOURCE}" "${CMAKE_BINARY_DIR}/dynarmic")

# ---- Vitox shim: W^X ordering fix in A32EmitX64's constructor -------------------------
# Upstream calls code.PreludeComplete() (which flips the code cache to RX under
# DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT) *before* exception_handler.SetFastmemCallback(),
# and on Windows SetFastmemCallback writes UNW_EXCEPTION_INFO::ExceptionHandler, which
# lives inside the code cache. Result: write access violation in every A32::Jit
# constructor. The fix registers the callback while the cache is still writable.
# The Vita3K tree is not touched: a patched copy is compiled in place of the original.
set(_vitox_src "${VITOX_DYNARMIC_SOURCE}/src/dynarmic/backend/x64/a32_emit_x64.cpp")
set(_vitox_dst "${CMAKE_BINARY_DIR}/vitox-patched/a32_emit_x64.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_vitox_src}")
file(READ "${_vitox_src}" _vitox_text)
string(REPLACE "\r\n" "\n" _vitox_text "${_vitox_text}") # checkout may be CRLF
set(_vitox_old [=[
    code.PreludeComplete();
    ClearFastDispatchTable();

    exception_handler.SetFastmemCallback([this](u64 rip_) {
        return FastmemCallback(rip_);
    });
}]=])
set(_vitox_new [=[
    // Vitox: must precede PreludeComplete(); on Windows this writes into the code cache.
    exception_handler.SetFastmemCallback([this](u64 rip_) {
        return FastmemCallback(rip_);
    });

    code.PreludeComplete();
    ClearFastDispatchTable();
}]=])
string(FIND "${_vitox_text}" "${_vitox_old}" _vitox_pos)
if (_vitox_pos EQUAL -1)
    message(FATAL_ERROR "Vitox shim: A32EmitX64 constructor no longer matches; re-check the W^X ordering fix")
endif()
string(REPLACE "${_vitox_old}" "${_vitox_new}" _vitox_text "${_vitox_text}")
file(WRITE "${_vitox_dst}.tmp" "${_vitox_text}")
file(COPY_FILE "${_vitox_dst}.tmp" "${_vitox_dst}" ONLY_IF_DIFFERENT)

get_target_property(_vitox_sources dynarmic SOURCES)
list(FIND _vitox_sources "backend/x64/a32_emit_x64.cpp" _vitox_idx)
if (_vitox_idx EQUAL -1)
    message(FATAL_ERROR "Vitox shim: backend/x64/a32_emit_x64.cpp not found in dynarmic SOURCES")
endif()
list(REMOVE_AT _vitox_sources ${_vitox_idx})
list(APPEND _vitox_sources "${_vitox_dst}")
set_property(TARGET dynarmic PROPERTY SOURCES ${_vitox_sources})
message(STATUS "Vitox shim: compiling patched ${_vitox_dst}")

# ---- Vitox shim 2 (0.2.0.61): lazy W^X for the code cache -----------------------------
# Upstream EnableWriting()/DisableWriting() re-protect the WHOLE committed code cache (16 MB and growing) for every
# emitted block and every patch. On the Xbox each of those VirtualProtect calls is very expensive, so whenever a game
# ran code that was not translated yet (new area, cutscene, combat) its thread spent most of its time in them
# (measured: about half of the busiest game thread during lag spikes). Now the cache stays RX; EnableWriting only
# opens the 64 KB chunk at the write position, any other write (far code, constant pool, patches in older blocks)
# faults once and a vectored handler opens just that chunk; DisableWriting closes the chunks that were opened.
# Growth of the committed range and the prelude keep the upstream whole-range behaviour.
set(_vitox_src2 "${VITOX_DYNARMIC_SOURCE}/src/dynarmic/backend/x64/block_of_code.cpp")
set(_vitox_dst2 "${CMAKE_BINARY_DIR}/vitox-patched/block_of_code.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_vitox_src2}")
file(READ "${_vitox_src2}" _vitox_text)
string(REPLACE "\r\n" "\n" _vitox_text "${_vitox_text}")
function(vitox_wx_replace old new)
    string(FIND "${_vitox_text}" "${old}" _pos)
    if (_pos EQUAL -1)
        message(FATAL_ERROR "Vitox shim 2: block_of_code.cpp no longer matches; re-check the lazy W^X patch")
    endif()
    string(REPLACE "${old}" "${new}" _vitox_text "${_vitox_text}")
    set(_vitox_text "${_vitox_text}" PARENT_SCOPE)
endfunction()
vitox_wx_replace([=[
HostFeature GetHostFeatures() {
    HostFeature features = {};
]=] [=[
#if defined(DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT) && defined(_WIN32)
// Vitox lazy W^X (see Vitox-M2 dynarmic-build/CMakeLists.txt, shim 2)
struct VitoxWx {
    const u8* base = nullptr;  // code cache this thread is writing (nullptr: none)
    size_t size = 0;           // its committed size
    bool all = false;          // the whole committed range is writable
    unsigned count = 0;
    uintptr_t chunks[48];      // writable 64 KB chunks (start addresses)
};
thread_local VitoxWx vitox_wx;
constexpr uintptr_t VITOX_WX_CHUNK = 0x10000;

// true: the chunk holding addr was made writable now
bool VitoxWxOpen(VitoxWx& w, uintptr_t addr) {
    const uintptr_t lo = reinterpret_cast<uintptr_t>(w.base);
    const uintptr_t hi = lo + w.size;
    if (addr < lo || addr >= hi)
        return false;
    uintptr_t begin = addr & ~(VITOX_WX_CHUNK - 1);
    const uintptr_t end = begin + VITOX_WX_CHUNK < hi ? begin + VITOX_WX_CHUNK : hi;
    if (begin < lo)
        begin = lo;
    for (unsigned i = 0; i < w.count; i++)
        if (w.chunks[i] == begin)
            return false;
    if (w.count == sizeof(w.chunks) / sizeof(w.chunks[0])) {
        ProtectMemory(w.base, w.size, false);
        w.all = true;
        return true;
    }
    ProtectMemory(reinterpret_cast<const void*>(begin), end - begin, false);
    w.chunks[w.count++] = begin;
    return true;
}

void VitoxWxClose(VitoxWx& w) {
    if (w.all) {
        ProtectMemory(w.base, w.size, true);
    } else {
        const uintptr_t hi = reinterpret_cast<uintptr_t>(w.base) + w.size;
        for (unsigned i = 0; i < w.count; i++)
            ProtectMemory(reinterpret_cast<const void*>(w.chunks[i]), (w.chunks[i] + VITOX_WX_CHUNK < hi ? w.chunks[i] + VITOX_WX_CHUNK : hi) - w.chunks[i], true);
    }
    w.base = nullptr;
    w.size = 0;
    w.all = false;
    w.count = 0;
}

LONG CALLBACK VitoxWxHandler(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2 || r->ExceptionInformation[0] != 1)
        return EXCEPTION_CONTINUE_SEARCH;
    VitoxWx& w = vitox_wx;
    if (!w.base || w.all)
        return EXCEPTION_CONTINUE_SEARCH;
    return VitoxWxOpen(w, static_cast<uintptr_t>(r->ExceptionInformation[1])) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

bool VitoxWxInstalled() {
    static const bool installed = [] {
        using AddVeh = PVOID(WINAPI*)(ULONG, PVECTORED_EXCEPTION_HANDLER);
        const HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        const AddVeh add = k32 ? reinterpret_cast<AddVeh>(GetProcAddress(k32, "AddVectoredExceptionHandler")) : nullptr;
        return add && add(1, VitoxWxHandler) != nullptr;
    }();
    return installed;
}

// the committed range of a code cache grew (new pages are committed read-write)
void VitoxWxGrown(const u8* code, size_t committed, bool prelude_complete) {
    VitoxWx& w = vitox_wx;
    if (w.base == code) {
        w.size = committed;
        ProtectMemory(code, committed, false);
        w.all = true;
    } else if (prelude_complete) {
        ProtectMemory(code, committed, true);
    }
}
#endif

HostFeature GetHostFeatures() {
    HostFeature features = {};
]=])
vitox_wx_replace([=[
void BlockOfCode::EnableWriting() {
#ifdef DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT
#    ifdef _WIN32
    ProtectMemory(getCode(), committed_size, false);
#    else]=] [=[
void BlockOfCode::EnableWriting() {
#ifdef DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT
#    ifdef _WIN32
    if (!VitoxWxInstalled()) {
        ProtectMemory(getCode(), committed_size, false);
        return;
    }
    VitoxWx& w = vitox_wx;
    if (w.base && w.base != getCode())
        VitoxWxClose(w);  // another cache was left open by this thread
    w.base = getCode();
    w.size = committed_size;
    if (!prelude_complete) {
        if (!w.all) {
            ProtectMemory(getCode(), committed_size, false);
            w.all = true;
        }
        return;
    }
    if (!w.all)
        VitoxWxOpen(w, reinterpret_cast<uintptr_t>(getCurr()));
#    else]=])
vitox_wx_replace([=[
void BlockOfCode::DisableWriting() {
#ifdef DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT
#    ifdef _WIN32
    ProtectMemory(getCode(), committed_size, true);
#    else]=] [=[
void BlockOfCode::DisableWriting() {
#ifdef DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT
#    ifdef _WIN32
    if (!VitoxWxInstalled() || vitox_wx.base != getCode()) {
        ProtectMemory(getCode(), committed_size, true);
        return;
    }
    vitox_wx.size = committed_size;
    VitoxWxClose(vitox_wx);
#    else]=])
vitox_wx_replace([=[
        VirtualAlloc(top_, committed_size, MEM_COMMIT, PAGE_READWRITE);
]=] [=[
        VirtualAlloc(top_, committed_size, MEM_COMMIT, PAGE_READWRITE);
        VitoxWxGrown(getCode(), committed_size, prelude_complete);
]=])
file(WRITE "${_vitox_dst2}.tmp" "${_vitox_text}")
file(COPY_FILE "${_vitox_dst2}.tmp" "${_vitox_dst2}" ONLY_IF_DIFFERENT)
get_target_property(_vitox_sources dynarmic SOURCES)
list(FIND _vitox_sources "backend/x64/block_of_code.cpp" _vitox_idx)
if (_vitox_idx EQUAL -1)
    message(FATAL_ERROR "Vitox shim 2: backend/x64/block_of_code.cpp not found in dynarmic SOURCES")
endif()
list(REMOVE_AT _vitox_sources ${_vitox_idx})
list(APPEND _vitox_sources "${_vitox_dst2}")
set_property(TARGET dynarmic PROPERTY SOURCES ${_vitox_sources})
message(STATUS "Vitox shim 2: compiling patched ${_vitox_dst2}")

# Candidate upstream/local integration patch; review before carrying it past M3.
# The A64 emitter (a64_emit_x64.cpp, A64EmitX64 ctor) has the same ordering; A64 is not built here.
set(VITOX_DYNARMIC_SHIMS "a32_emit_x64-fastmem-cb-before-prelude-complete block_of_code-lazy-wx")

# Record exactly what the probe links, for its logs (out\dynarmic\vitox-patched\vitox_dynarmic_build.h).
execute_process(COMMAND git -C "${VITOX_DYNARMIC_SOURCE}" rev-parse HEAD
    OUTPUT_VARIABLE _vitox_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git -C "${VITOX_DYNARMIC_SOURCE}" status --porcelain
    OUTPUT_VARIABLE _vitox_dirty OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if (_vitox_dirty)
    set(_vitox_tree "dirty")
else()
    set(_vitox_tree "clean")
endif()
if (DYNARMIC_ENABLE_NO_EXECUTE_SUPPORT)
    set(_vitox_nx 1)
else()
    set(_vitox_nx 0)
endif()
message(STATUS "Vitox Dynarmic: commit ${_vitox_commit} (${_vitox_tree}); shims: ${VITOX_DYNARMIC_SHIMS}")
file(WRITE "${CMAKE_BINARY_DIR}/vitox-patched/vitox_dynarmic_build.h.tmp"
"// Generated by Vitox-M2 dynarmic-build/CMakeLists.txt. Do not edit.
#pragma once
#define VITOX_DYNARMIC_COMMIT \"${_vitox_commit}\"
#define VITOX_DYNARMIC_TREE \"${_vitox_tree}\"
#define VITOX_DYNARMIC_SHIMS \"${VITOX_DYNARMIC_SHIMS}\"
#define VITOX_DYNARMIC_NO_EXECUTE_SUPPORT ${_vitox_nx}
")
file(COPY_FILE "${CMAKE_BINARY_DIR}/vitox-patched/vitox_dynarmic_build.h.tmp"
    "${CMAKE_BINARY_DIR}/vitox-patched/vitox_dynarmic_build.h" ONLY_IF_DIFFERENT)
