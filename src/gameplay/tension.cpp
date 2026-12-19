// God Hand: Rearmed's "Tension is Placable" + "Off the Cuff" (src/kamite/game_options.cpp, GPL-3):
// - Tension is Placable: while the God Hand is unleashed, R2 again leashes it early and keeps the remaining tension.
//   The gauge is cHeatSys at 0x5CB000 (+4 the gauge, +0x10 the mode byte: 1 while unleashed).
// - Off the Cuff (sub-option of Tension is Placable): allows unleashing with any non-zero tension (gauge > 0.0f),
//   not only when GetHeatLv() == 1. Partial unleashes skip the invulnerability flag (hook gh_tension_guard at
//   0x00109398 returns mode = 0 while g_partialUnleash is set).
#include "../common/guest_call.h"
#include "game_options.h"

#include "cpu/ee_abi.h"

#include <cstring>
#include <utility>

bool gh_tension_placable = false;
bool gh_off_the_cuff = false;

namespace {
constexpr uint32_t kHeat = 0x5CB000;         // cHeatSys (+4 float gauge, +0x10 u8 mode)
constexpr uint32_t kHeatSetMode = 0x2A9CC8;  // cHeatSys_SetHeatMode(heat, mode)
bool g_placeEnd = false;                     // this R2 press ends the unleash
bool g_partialUnleash = false;               // current unleash started below full gauge (no invulnerability)

uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, ram + (a & 0x1FFFFFFu), 4);
    return v;
}
float rdF(const uint8_t* ram, uint32_t a) {
    float v;
    std::memcpy(&v, ram + (a & 0x1FFFFFFu), 4);
    return v;
}
}  // namespace

// Replaces lbu v1,0x10(a0) at 0x123AF4 ($a0 = cHeatSys, $s1 = Gene; R2 was just pressed).
EE_MID_HOOK_BOOL(gh_tension_r2_mode) {
    const uint32_t mode = ctx.rdram[(ctx.gpr[4].u32[0] + 0x10u) & 0x1FFFFFFu];
    g_placeEnd = gh_tension_placable && mode && (rd32(ctx.rdram, ctx.gpr[17].u32[0] + 0x15F4u) & 0x10u);
    ctx.gpr[3].u64[0] = g_placeEnd ? 0u : mode;
    return true;
}

// 0x123B08, after GetHeatLv, before `bnez v0` to the unleash:
// - A placable end takes it, ended as the meter's end is.
// - Off the Cuff allows starting an unleash whenever gauge > 0.0f, marking it partial (no invul).
EE_MID_HOOK(gh_tension_r2_end) {
    if (g_placeEnd) {
        g_partialUnleash = false;
        callGuest(ctx, kHeatSetMode, {kHeat, 0u});
        const float guard = 3.0f;
        std::memcpy(ctx.rdram + ((ctx.gpr[17].u32[0] + 0x54Cu) & 0x1FFFFFFu), &guard, 4);
        ctx.gpr[2].u64[0] = 1u;
        return;
    }
    if (ctx.gpr[2].u32[0] != 0u) {
        g_partialUnleash = false;
        return;
    }
    if (gh_tension_placable && gh_off_the_cuff) {
        const float gauge = rdF(ctx.rdram, kHeat + 4u);
        if (gauge > 0.0f) {
            g_partialUnleash = true;
            ctx.gpr[2].u64[0] = 1u;
        }
    }
}

// 0x1244CC, the unleash branch's target ($v0 = the phase, 8): phase 9 for a placable end.
EE_MID_HOOK(gh_tension_r2_phase) {
    if (std::exchange(g_placeEnd, false)) ctx.gpr[2].u64[0] = 9u;
}

// Replaces lbu v1,0x10(v0) at 0x00109398 (func_00108AB0, invulnerability check for unleashed God Hand).
// When unleashed below full gauge via Off the Cuff, suppress invulnerability until unleashed ends.
EE_MID_HOOK_BOOL(gh_tension_guard) {
    const uint32_t mode = ctx.rdram[(ctx.gpr[2].u32[0] + 0x10u) & 0x1FFFFFFu];
    if (!mode) g_partialUnleash = false;
    ctx.gpr[3].u64[0] = (g_partialUnleash && mode) ? 0u : mode;
    return true;
}
