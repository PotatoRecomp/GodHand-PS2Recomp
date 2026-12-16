// God Hand: Rearmed's "Tension is Placable" (src/kamite/game_options.cpp, GPL-3): while the God Hand is unleashed, R2
// again leashes it early and keeps the remaining tension. The gauge is cHeatSys at 0x5CB000 (+4 the gauge, +0x10 the
// mode byte: 1 while unleashed). Gene's action chooser func_00123938 reads the mode at 0x123AF4 on an R2 press and,
// with it 0, asks cHeatSys_GetHeatLv (full gauge?) whether to start the unleash (phase 8 at 0x1244CC). A placable end
// reads the mode as 0, takes that branch and turns it into phase 9 (the end pose) after the game's own SetHeatMode(0)
// and guard +0x54C = 3.0, as when the meter runs out: the gauge stays as it is.
#include "../common/guest_call.h"

#include "cpu/ee_abi.h"

#include <cstring>
#include <utility>

bool gh_tension_placable = false;

namespace {
constexpr uint32_t kHeat = 0x5CB000;         // cHeatSys
constexpr uint32_t kHeatSetMode = 0x2A9CC8;  // cHeatSys_SetHeatMode(heat, mode)
bool g_placeEnd = false;                     // this R2 press ends the unleash
uint32_t rd32(const uint8_t* ram, uint32_t a) { uint32_t v; std::memcpy(&v, ram + (a & 0x1FFFFFF), 4); return v; }
}  // namespace

// Replaces lbu v1,0x10(a0) at 0x123AF4 ($a0 = cHeatSys, $s1 = Gene; R2 was just pressed).
EE_MID_HOOK_BOOL(gh_tension_r2_mode) {
    uint32_t mode = ctx.rdram[(ctx.gpr[4].u32[0] + 0x10) & 0x1FFFFFF];
    g_placeEnd = gh_tension_placable && mode && (rd32(ctx.rdram, ctx.gpr[17].u32[0] + 0x15F4) & 0x10);
    ctx.gpr[3].u64[0] = g_placeEnd ? 0 : mode;
    return true;
}

// 0x123B08, after GetHeatLv, before `bnez v0` to the unleash: a placable end takes it, ended as the meter's end is.
EE_MID_HOOK(gh_tension_r2_end) {
    if (!g_placeEnd) return;
    callGuest(ctx, kHeatSetMode, {kHeat, 0u});
    const float guard = 3.0f;
    std::memcpy(ctx.rdram + ((ctx.gpr[17].u32[0] + 0x54C) & 0x1FFFFFF), &guard, 4);
    ctx.gpr[2].u64[0] = 1;
}

// 0x1244CC, the unleash branch's target ($v0 = the phase, 8): phase 9 for a placable end.
EE_MID_HOOK(gh_tension_r2_phase) {
    if (std::exchange(g_placeEnd, false)) ctx.gpr[2].u64[0] = 9;
}
