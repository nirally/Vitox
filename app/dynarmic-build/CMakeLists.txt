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
# 0.5.0.85: SVC / exception callbacks leave the guest's MXCSR (EmitA32CallSupervisor, EmitA32ExceptionRaised) but upstream
# enters it again only with cycle counting on (Vita3K has it off). Two effects: guest code cannot go on after a callback that
# does not halt, and when it does halt, the exit path stores the HOST's MXCSR as the guest's - so flush-to-zero and the
# rounding mode were lost after every system call (and denormals are very slow on the Xbox One's CPU).
set(_vitox_old [=[
        code.mov(qword[rsp + ABI_SHADOW_SPACE + offsetof(StackLayout, cycles_remaining)], code.ABI_RETURN);
        code.SwitchMxcsrOnEntry();
    }
}]=])
set(_vitox_new [=[
        code.mov(qword[rsp + ABI_SHADOW_SPACE + offsetof(StackLayout, cycles_remaining)], code.ABI_RETURN);
    }
    if (!::vitox_jit_no_mxcsr_fix) // DIAGNOSTIC, false
        code.SwitchMxcsrOnEntry(); // Vitox 0.5.0.85: always
}]=])
string(FIND "${_vitox_text}" "${_vitox_old}" _vitox_pos)
if (_vitox_pos EQUAL -1)
    message(FATAL_ERROR "Vitox shim: A32 CallSupervisor/ExceptionRaised no longer match; re-check the MXCSR fix")
endif()
string(REPLACE "${_vitox_old}" "${_vitox_new}" _vitox_text "${_vitox_text}")
# 0.5.0.89 DIAGNOSTIC: tells the profiler where each translated block is (nullptr = off)
set(_vitox_old [=[
    const auto range = boost::icl::discrete_interval<u32>::closed(descriptor.PC(), end_location.PC() - 1);]=])
set(_vitox_new [=[
    if (::vitox_jit_block_hook)
        ::vitox_jit_block_hook(entrypoint, size, descriptor.UniqueHash(), end_location.PC());
    const auto range = boost::icl::discrete_interval<u32>::closed(descriptor.PC(), end_location.PC() - 1);]=])
string(FIND "${_vitox_text}" "${_vitox_old}" _vitox_pos)
if (_vitox_pos EQUAL -1)
    message(FATAL_ERROR "Vitox shim: A32EmitX64::Emit no longer matches (block hook)")
endif()
string(REPLACE "${_vitox_old}" "${_vitox_new}" _vitox_text "${_vitox_text}")
string(REPLACE "namespace Dynarmic::Backend::X64 {\n\nusing namespace Xbyak::util;" "void (*vitox_jit_block_hook)(const void* entry, size_t size, unsigned long long location, unsigned end_pc) = nullptr;\nbool vitox_jit_no_mxcsr_fix = false;\nnamespace Dynarmic::Backend::X64 {\n\nusing namespace Xbyak::util;" _vitox_text "${_vitox_text}")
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

# ---- Vitox shim 3 (0.5.0.85 PERF) -------------------------------------------------------
# exclusive_monitor.cpp: the kernel clears a thread's reservation after every system call; ClearProcessor took the lock that
# all threads share each time (4 % of the busiest game thread on the Xbox One). Only the processor itself sets its
# reservation, so when there is none there is nothing to clear.
# emit_x64_vector_floating_point.cpp: VRECPS / VRSQRTS on a CPU without FMA (Xbox One) went through a software float routine
# for every lane. ARMv7 defines both with a separate multiply and subtract, so SSE does it; NaN / overflow results still
# take the software path, which knows the special cases (0 * infinity).
function(vitox_shim3 rel)
    set(_src "${VITOX_DYNARMIC_SOURCE}/src/dynarmic/${rel}")
    get_filename_component(_name "${rel}" NAME)
    set(_dst "${CMAKE_BINARY_DIR}/vitox-patched/${_name}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_src}")
    file(READ "${_src}" _t)
    string(REPLACE "\r\n" "\n" _t "${_t}")
    math(EXPR _last "${ARGC} - 1")
    foreach (i RANGE 1 ${_last} 2)
        math(EXPR j "${i} + 1")
        string(FIND "${_t}" "${ARGV${i}}" _pos)
        if (_pos EQUAL -1)
            message(FATAL_ERROR "Vitox shim 3: ${rel} no longer matches (pair ${i})")
        endif()
        string(REPLACE "${ARGV${i}}" "${ARGV${j}}" _t "${_t}")
    endforeach()
    file(WRITE "${_dst}.tmp" "${_t}")
    file(COPY_FILE "${_dst}.tmp" "${_dst}" ONLY_IF_DIFFERENT)
    get_target_property(_s dynarmic SOURCES)
    list(FIND _s "${rel}" _idx)
    if (_idx EQUAL -1)
        message(FATAL_ERROR "Vitox shim 3: ${rel} not found in dynarmic SOURCES")
    endif()
    list(REMOVE_AT _s ${_idx})
    list(APPEND _s "${_dst}")
    set_property(TARGET dynarmic PROPERTY SOURCES ${_s})
    message(STATUS "Vitox shim 3: compiling patched ${_dst}")
endfunction()
# 0.5.0.91 PERF: Vita3K's import stubs are "svc #0; mov pc, lr". Upstream takes only "bx lr" for a return: "mov pc, lr" went
# through the slow block lookup, for every system call a game makes, and left the caller's entry on the return stack, so
# later returns missed too. It is a return as well (interworking on ARMv7, ALUWritePC); the hint is checked before use.
vitox_shim3(frontend/A32/translate/impl/data_processing.cpp
[=[    const auto shifted = EmitImmShift(ir.GetRegister(m), shift, imm5, carry_in);
    const auto result = shifted.result;
    if (d == Reg::PC) {
        if (S) {
            // This is UNPREDICTABLE when in user-mode.
            return UnpredictableInstruction();
        }

        ir.ALUWritePC(result);
        ir.SetTerm(IR::Term::ReturnToDispatch{});
        return false;
    }

    ir.SetRegister(d, result);
    if (S) {
        ir.SetCpsrNZC(ir.NZFrom(result), shifted.carry);
    }

    return true;
}
]=] [=[    const auto shifted = EmitImmShift(ir.GetRegister(m), shift, imm5, carry_in);
    const auto result = shifted.result;
    if (d == Reg::PC) {
        if (S) {
            // This is UNPREDICTABLE when in user-mode.
            return UnpredictableInstruction();
        }

        ir.ALUWritePC(result);
        if (m == Reg::R14 && shift == ShiftType::LSL && imm5 == 0)
            ir.SetTerm(IR::Term::PopRSBHint{});  // Vitox 0.5.0.91
        else
            ir.SetTerm(IR::Term::ReturnToDispatch{});
        return false;
    }

    ir.SetRegister(d, result);
    if (S) {
        ir.SetCpsrNZC(ir.NZFrom(result), shifted.carry);
    }

    return true;
}
]=])
vitox_shim3(backend/x64/exclusive_monitor.cpp
[=[void ExclusiveMonitor::ClearProcessor(size_t processor_id) {
]=] [=[void ExclusiveMonitor::ClearProcessor(size_t processor_id) {
    if (*static_cast<const volatile VAddr*>(&exclusive_addresses[processor_id]) == INVALID_EXCLUSIVE_ADDRESS)
        return;  // Vitox 0.5.0.85
]=])
vitox_shim3(backend/x64/emit_x64_vector_floating_point.cpp
[=[            code.movaps(result, GetVectorOf<fsize, false, 0, 2>(code));
            FCODE(mulp)(operand1, operand2);
            FCODE(subp)(result, operand1);

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }
]=] [=[            code.movaps(result, GetVectorOf<fsize, false, 0, 2>(code));
            FCODE(mulp)(operand1, operand2);
            FCODE(subp)(result, operand1);

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }

        if (code.HasHostFeature(HostFeature::SSE41)) {  // Vitox 0.5.0.85
            auto args = ctx.reg_alloc.GetArgumentInfo(inst);
            const bool fpcr_controlled = args[2].GetImmediateU1();

            const Xbyak::Xmm result = ctx.reg_alloc.ScratchXmm();
            const Xbyak::Xmm operand1 = ctx.reg_alloc.UseXmm(args[0]);
            const Xbyak::Xmm operand2 = ctx.reg_alloc.UseXmm(args[1]);
            const Xbyak::Xmm tmp = ctx.reg_alloc.ScratchXmm();

            SharedLabel end = GenSharedLabel(), fallback = GenSharedLabel();

            MaybeStandardFPSCRValue(code, ctx, fpcr_controlled, [&] {
                code.movaps(tmp, operand1);
                FCODE(mulp)(tmp, operand2);
                code.movaps(result, GetVectorOf<fsize, false, 0, 2>(code));
                FCODE(subp)(result, tmp);

                code.movaps(tmp, result);
                FCODE(cmpunordp)(tmp, tmp);
                code.ptest(tmp, tmp);
                code.jnz(*fallback, code.T_NEAR);
                code.L(*end);
            });

            ctx.deferred_emits.emplace_back([=, &code, &ctx] {
                code.L(*fallback);
                code.sub(rsp, 8);
                ABI_PushCallerSaveRegistersAndAdjustStackExcept(code, HostLocXmmIdx(result.getIdx()));
                EmitThreeOpFallbackWithoutRegAlloc(code, ctx, result, operand1, operand2, fallback_fn, fpcr_controlled);
                ABI_PopCallerSaveRegistersAndAdjustStackExcept(code, HostLocXmmIdx(result.getIdx()));
                code.add(rsp, 8);
                code.jmp(*end, code.T_NEAR);
            });

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }
]=]
[=[            code.movaps(result, GetVectorOf<fsize, false, 0, 3>(code));
            FCODE(mulp)(operand1, operand2);
            FCODE(subp)(result, operand1);
            FCODE(mulp)(result, GetVectorOf<fsize, false, -1, 1>(code));

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }
]=] [=[            code.movaps(result, GetVectorOf<fsize, false, 0, 3>(code));
            FCODE(mulp)(operand1, operand2);
            FCODE(subp)(result, operand1);
            FCODE(mulp)(result, GetVectorOf<fsize, false, -1, 1>(code));

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }

        if (code.HasHostFeature(HostFeature::SSE41)) {  // Vitox 0.5.0.85
            auto args = ctx.reg_alloc.GetArgumentInfo(inst);
            const bool fpcr_controlled = args[2].GetImmediateU1();

            const Xbyak::Xmm result = ctx.reg_alloc.ScratchXmm();
            const Xbyak::Xmm operand1 = ctx.reg_alloc.UseXmm(args[0]);
            const Xbyak::Xmm operand2 = ctx.reg_alloc.UseXmm(args[1]);
            const Xbyak::Xmm tmp = ctx.reg_alloc.ScratchXmm();

            SharedLabel end = GenSharedLabel(), fallback = GenSharedLabel();

            MaybeStandardFPSCRValue(code, ctx, fpcr_controlled, [&] {
                code.movaps(tmp, operand1);
                FCODE(mulp)(tmp, operand2);
                code.movaps(result, GetVectorOf<fsize, false, 0, 3>(code));
                FCODE(subp)(result, tmp);

                // NaN, infinity or about to overflow (see the FMA version above): the software path
                code.movaps(tmp, GetVectorOf<fsize, (fsize == 32 ? 0x7f000000 : 0x7fe0000000000000)>(code));
                FCODE(andp)(tmp, result);
                ICODE(pcmpeq)(tmp, GetVectorOf<fsize, (fsize == 32 ? 0x7f000000 : 0x7fe0000000000000)>(code));
                code.ptest(tmp, tmp);
                code.jnz(*fallback, code.T_NEAR);

                FCODE(mulp)(result, GetVectorOf<fsize, false, -1, 1>(code));
                code.L(*end);
            });

            ctx.deferred_emits.emplace_back([=, &code, &ctx] {
                code.L(*fallback);
                code.sub(rsp, 8);
                ABI_PushCallerSaveRegistersAndAdjustStackExcept(code, HostLocXmmIdx(result.getIdx()));
                EmitThreeOpFallbackWithoutRegAlloc(code, ctx, result, operand1, operand2, fallback_fn, fpcr_controlled);
                ABI_PopCallerSaveRegistersAndAdjustStackExcept(code, HostLocXmmIdx(result.getIdx()));
                code.add(rsp, 8);
                code.jmp(*end, code.T_NEAR);
            });

            ctx.reg_alloc.DefineValue(inst, result);
            return;
        }
]=])

# Candidate upstream/local integration patch; review before carrying it past M3.
# The A64 emitter (a64_emit_x64.cpp, A64EmitX64 ctor) has the same ordering; A64 is not built here.
set(VITOX_DYNARMIC_SHIMS "a32_emit_x64-fastmem-cb-before-prelude-complete block_of_code-lazy-wx svc-mxcsr clear-processor-early-out sse-recip-steps")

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
