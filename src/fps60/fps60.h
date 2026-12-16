#pragma once
#include "cpu/ee_context.h"

#include <vector>

// One of Rearmed's 60 FPS patches in a loaded SNR2 module (src/fps60/fps60.cpp, applied by src/common/overlay.cpp).
struct OverlayPatch {
    uint32_t pc, alt;                   // alt: the word the 60 FPS mode runs in place of the module's, or 0
    void (*hook)(ps2::CpuContext&);     // runs before the instruction
    bool (*replace)(ps2::CpuContext&);  // runs in place of it when it returns true
};

bool gh_fps60_on();
std::vector<OverlayPatch> gh_fps60_module_patches(const uint8_t* rdram, uint32_t base, uint32_t size);
