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
// GAMEPLAY > 60 FPS (app::GameInfo::options); PS2_GODHAND_60FPS=1 forces it on.
extern bool gh_fps60_setting;
bool gh_fps60_wanted();
// Switched off in play: back to the game's own 30 FPS step, the game's from then on.
void gh_fps60_off(uint8_t* rdram);
// 60 FPS off: the game's 30 FPS step, catching up on a host that cannot keep 60 vblanks a second.
void gh_fps30_frame(uint8_t* rdram, bool is_event = false, bool reset = false);
uint64_t gh_game_frame_count();
std::vector<OverlayPatch> gh_fps60_module_patches(const uint8_t* rdram, uint32_t base, uint32_t size);
