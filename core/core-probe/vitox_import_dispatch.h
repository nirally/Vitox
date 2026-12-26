// Vitox M3.1 - selected-NID import resolution (see vitox_import_dispatch.cpp).
#pragma once

#include <atomic>
#include <cstdint>

struct EmuEnvState;
struct CPUState;
#include <module/bridge.h> // upstream-sync: ImportFn returns a CallResult (late 2026)

struct VitoxSelectedImport {
    uint32_t nid;
    const char *name;
    const ImportFn *fn; // the real Vita3K ImportFn object (bridge to the export)
};

const VitoxSelectedImport *vitox_resolve_selected_import(uint32_t nid);

// 0.5.0.80 PERF: what a call needs to know about its NID, found with one hash lookup (a game makes up to a million import
// calls per second: the linear search, the name lookups and the statistics lock cost more than most of the functions)
struct VitoxImportSlot {
    uint32_t nid = 0; // 0 = free
    bool is_open = false;  // an sceIo / Fios open function
    bool is_write = false; // sceIoWrite
    uint8_t fast = 0;      // 0.5.0.85 fast import: 1 = always, 2 = when r0 is an immediate GXM context
    const VitoxSelectedImport *sel = nullptr;
    std::atomic<uint32_t> notes{ 0 }; // result lines logged for this NID in this session
};
VitoxImportSlot *vitox_import_slot(uint32_t nid); // nullptr: not in the selected set

// 0.5.0.85 PERF: calls that only touch their arguments run inside the CPU emulator's SVC callback (vx_dynarmic_cpu.cpp).
// emuenv = the running game; nullptr = off
void vitox_fast_imports(EmuEnvState *emuenv);

// The REAL LIBRARY_INIT functions of the selected modules (subset of Vita3K init_libraries()).
void vitox_init_selected_libraries(EmuEnvState &emuenv);

// 0.0.10.0 (M5B): observation hook called by the shimmed module_parent.cpp call_import() for every
// guest import call, before dispatch. Unknown (unselected) NIDs are recorded with resolved=false.
void vitox_note_import_call(uint32_t nid, int thread_id, bool resolved);
// M8D: the most recent import NID called by a guest thread (0 = none); shutdown diagnostics only
uint32_t vitox_last_import_nid(int thread_id);
// M7B.6 DIAGNOSTIC: read-only logging of selected guest call arguments (sceGxmDraw / SetVertexStream / SetUniformDataF)
// and the GXM context state they use; called by the same shim right after vitox_note_import_call.
void vitox_observe_import_args(EmuEnvState &emuenv, CPUState &cpu, uint32_t nid);
// 0.2.0.37 PERF DIAGNOSTIC: wall time (ms) an HLE import kept a guest thread; every 5 s the top blocking calls per thread
// are logged ("Vitox importtime"). Called by the shimmed call_import() when the import returns.
void vitox_import_time(EmuEnvState &emuenv, uint32_t nid, int thread_id, double ms);
#include <chrono>

struct VitoxImportStat {
    uint32_t nid;
    const char *name; // nullptr: not in the selected set
    ImportFn fn;      // the real ImportFn called (nullptr if unknown)
    unsigned calls;
    bool resolved;
};
unsigned vitox_import_stats(VitoxImportStat *out, unsigned max);
void vitox_import_stats_reset();

// M8B.1 DIAGNOSTIC TRAP (runtime-exact import discovery only, never for acceptance): when enabled, a guest call to an
// unselected NID stops every guest thread immediately and returns nothing to the guest (the shimmed call_import()
// calls vitox_import_trap() before upstream's return-0 path; true = trapped).
struct VitoxTrapRecord {
    uint32_t nid, library_nid, pc, lr;
    int thread_id;
    char thread_name[32];
};
void vitox_import_trap_enable(bool on); // also clears the records
// 0.3.2.6: gentle failure - an unrouted import returns 0 (logged once per NID) instead of stopping every guest thread
void vitox_import_trap_soft(bool soft);
unsigned vitox_import_soft_hits();
bool vitox_import_trap(EmuEnvState &emuenv, CPUState &cpu, uint32_t nid, int thread_id);
unsigned vitox_import_traps(VitoxTrapRecord *out, unsigned max);
// 0.0.24.3 (M9A.4, observability only): optional host checkpoint (durable milestone line + flush of every log), called
// once for the FIRST trap of a run, before the guest threads are stopped. nullptr disables it.
void vitox_import_checkpoint_hook(void (*checkpoint)(const char *line));
