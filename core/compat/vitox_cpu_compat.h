// Vitox upstream-sync (late 2026): Vita3K merged CPUState and CPUInterface and dropped cpu/functions.h (read_reg,
// write_reg, read_pc, ...). Vitox's launcher, dispatcher and diagnostics keep using those names; they map onto the
// member functions of the new CPUState here.
#pragma once

#include <cpu/state.h>

#include <cstdint>

inline uint32_t read_reg(CPUState &cpu, size_t idx) { return cpu.get_reg(static_cast<uint8_t>(idx)); }
inline void write_reg(CPUState &cpu, size_t idx, uint32_t val) { cpu.set_reg(static_cast<uint8_t>(idx), val); }
inline uint32_t read_pc(CPUState &cpu) { return cpu.get_pc(); }
inline uint32_t read_lr(CPUState &cpu) { return cpu.get_lr(); }
inline uint32_t read_sp(CPUState &cpu) { return cpu.get_sp(); }
