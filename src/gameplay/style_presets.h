#pragma once

#include "cpu/ee_context.h"

#include <cstdint>

namespace input {
struct Pad;
}

// Moveset Presets (Style S/E/X/Y) + Signal Style Switch (arm pose, voice line, arm flash, SFX).
extern bool gh_style_switching;
extern bool gh_style_signal;

void gh_style_presets_init();
void gh_style_presets_frame(ps2::CpuContext& ctx);
void gh_style_presets_pad(input::Pad& p);

// Chained from sub_00158328 (in roulette.cpp) after __imp__sub_00158328.
void gh_style_pose_apply(ps2::CpuContext& ctx);

// HUD integration (src/widescreen/hud_layout.cpp).
bool gh_style_on_hud_entry(uint8_t* rdram, uint32_t entry);
bool gh_style_letters_on_radar();
int gh_style_hud_glyph(uint32_t entry, int index, float& dx, float& dy);

// Buck Breaker integration: 0 = None (or Style Switching off), 1..4 = S..Y.
int gh_style_active_position(const uint8_t* rdram);
