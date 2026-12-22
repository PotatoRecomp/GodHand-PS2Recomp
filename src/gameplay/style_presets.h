#pragma once

#include "cpu/ee_context.h"

#include <cstdint>
#include <string>

namespace input {
struct Pad;
}

// Moveset Presets (Style S/E/X/Y) + Signal Style Switch (arm pose, voice line, arm flash, SFX).
extern bool gh_style_switching;
extern bool gh_style_signal;

struct GhStyleSnapshot {
    bool valid = false;
    bool enabled = false;
    bool signal = true;
    int active = -1;            // -1 = None, 0..3 = S..Y
    uint8_t used = 0u;          // bit 0..3 = S..Y filled
    bool hasGlobalFile = false; // true if style_presets.bin exists and is valid
    uint8_t globalUsed = 0u;    // bit 0..3 = S..Y filled in global file
    std::string equipped[6];    // Square chain, Triangle, Cross, Down+Square, Down+Triangle, Down+Cross
    std::string styleChain[4];  // Square chain summary for S..Y when filled
    std::string status;
};

void gh_style_presets_init();
void gh_style_presets_frame(ps2::CpuContext& ctx);
void gh_style_presets_pad(input::Pad& p);
GhStyleSnapshot gh_style_presets_snapshot();
void gh_style_presets_select(int position);  // 0 = None, 1..4 = S..Y
void gh_style_presets_save_global();         // save S/E/X/Y presets to style_presets.bin (survives New Game)
void gh_style_presets_load_global();         // load S/E/X/Y presets from style_presets.bin into active save

// Chained from sub_00158328 (in roulette.cpp) after __imp__sub_00158328.
void gh_style_pose_apply(ps2::CpuContext& ctx);

// HUD integration (src/widescreen/hud_layout.cpp).
bool gh_style_on_hud_entry(uint8_t* rdram, uint32_t entry);
bool gh_style_letters_on_radar();
int gh_style_hud_glyph(uint32_t entry, int index, float& dx, float& dy);

// Buck Breaker integration: 0 = None (or Style Switching off), 1..4 = S..Y.
int gh_style_active_position(const uint8_t* rdram);
