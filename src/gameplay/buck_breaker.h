#pragma once

#include "cpu/ee_context.h"

#include <cstdint>

// Buck Breaker (per-style stun punish selector + Techniques screen 6th slot + em/em00.dat extraction + BOOBPLEX prompt).
extern bool gh_buck_breaker;

inline constexpr uint32_t kGhBuckBreakerMotionArea = 0x007E0000u;
inline constexpr uint32_t kGhBuckBreakerMotionAreaEnd = 0x00810000u;

void gh_buck_breaker_frame(ps2::CpuContext& ctx);
void gh_buck_breaker_style_created(uint8_t* rdram, int from, int to);
void gh_buck_breaker_on_layout_move(ps2::CpuContext& ctx);
