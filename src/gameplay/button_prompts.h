#pragma once

#include <cstdint>

namespace ps2 {
struct CpuContext;
}

// Button Prompts setting (persisted in settings.toml):
//   0 = Auto (follows last active input: PlayStation / Xbox / Keyboard)
//   1 = PlayStation (original PS2 disc art)
//   2 = Xbox (Xelu CC0 Xbox 360 icons)
//   3 = Keyboard (Xelu CC0 Keyboard keycap icons)
extern uint32_t gh_button_prompts;

void gh_button_prompts_frame(const ps2::CpuContext& ctx);
