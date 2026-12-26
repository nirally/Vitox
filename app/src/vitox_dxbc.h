#pragma once
#include <string>
// Vitox SM 5.1 mode (Xbox One family, EXPERIMENT): SPIR-V -> HLSL -> DXBC compiler hook for Dozen (see vitox_dxbc.cpp)
namespace vitox {
// Loads d3dcompiler_47.dll + vulkan_dzn.dll and registers the hook; true when installed. Safe to call more than once.
bool dxbc_install();
// True once dxbc_install() succeeded (the device is in SM 5.1 mode). Never installs.
bool dxbc_active();
}
