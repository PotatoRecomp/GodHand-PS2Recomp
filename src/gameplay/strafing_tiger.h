#pragma once

#include <cstdint>

namespace ps2 {
struct CpuContext;
}

// Strafing Tiger: Gene faces the free camera and strafes with blended side-steps/side-run
// and matched root travel, ported from God Hand: Rearmed's strafing_tiger.cpp (GPL-3).
void gh_strafing_tiger_set_enabled(bool on);
bool gh_strafing_tiger_enabled();
void gh_strafing_tiger_set_slide(float angle, float offset = 0.0f);
bool gh_strafing_tiger_back_pedal(float stick, bool sprinting);
void gh_strafing_tiger_set_run_stick(bool run);
void gh_strafing_tiger_clear_slide();
void gh_strafing_tiger_set_sprint(bool sprint);
void gh_strafing_tiger_frame(ps2::CpuContext& ctx);

// Innermost pose wrapper called by EE_FUNC(sub_00158328) in src/gameplay/roulette.cpp.
void gh_strafing_tiger_pose(ps2::CpuContext& ctx, void (*inner)(ps2::CpuContext&));
