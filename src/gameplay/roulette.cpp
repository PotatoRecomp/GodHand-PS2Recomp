// God Reel (roulette) D-pad support & timer control (SLUS_215.03):
// 1. D-pad (0x00145898 in sub_00145810): adds D-pad UP (bit 24) and DOWN (bit 25) to the spin mask.
// 2. Gameplay timer (0x001147CC in sub_00114608, before `sw v0, 5552(s1)`): paces cPl00+0x15B0 (init 102)
//    so 60 FPS matches PS2 30 FPS (~3.4s) and applies Roulette Timer cheat (Default / 2x / 3x / Unlimited).
// 3. HUD dial timer (0x00145310 in sub_00145238, before `sll v1, v0, 16`): paces cCockRoulette+0x4D0
//    (init 95 from 0x003BD70C) with the same pacer so the orange TIME dial matches the real timer 1:1.
// 4. Pose hold (0x0011495C in sub_00114608, before `beq v0, zero, 0x00114988`): suppresses moveMotion
//    completion while the roulette timer is still active in 2x / 3x / Unlimited so Gene holds the stance
//    instead of auto-canceling; X/O confirm and Triangle cancel remain untouched.
#include "roulette_timer.h"

#include "../cheats/cheats.h"
#include "../fps60/fps60.h"
#include "cpu/ee_abi.h"

#include <cstdint>
#include <cstring>

namespace {
constexpr uint64_t kDpadUp = 1ull << 24;
constexpr uint64_t kDpadDown = 1ull << 25;

constexpr uint32_t kPlRouletteFlags = 940u;     // cPl00 +0x3AC (u16, bit 0x100 = roulette hold pose)
constexpr uint32_t kPlRouletteTimer = 5552u;    // cPl00 +0x15B0 (s32, init 102)
constexpr uint32_t kPlRouletteConfirmed = 5560u; // cPl00 +0x15B8 (s32, 1 once a move is confirmed)

RouletteTimerPacer g_gamePacer;
RouletteTimerPacer g_hudPacer;

bool inRam(uint32_t a, uint32_t size) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a + size <= 0x2000000u;
}

template <class T>
T rd(const uint8_t* ram, uint32_t a) {
    T v;
    std::memcpy(&v, ram + (a & 0x1FFFFFFu), sizeof v);
    return v;
}
}  // namespace

EE_MID_HOOK(gh_roulette_dpad) {
    ctx.gpr[4].u64[0] |= kDpadUp | kDpadDown;
}

EE_MID_HOOK(gh_roulette_timer_game) {
    const int32_t old_val = ctx.gpr[2].s32[0] + 1;
    if (old_val <= 0) return;
    if (!g_gamePacer.should_tick(old_val, cheats::g_roulette_timer, gh_fps60_on()))
        ctx.gpr[2].s64[0] = old_val;
}

EE_MID_HOOK(gh_roulette_timer_hud) {
    const int32_t old_val = ctx.gpr[2].s32[0] + 1;
    if (old_val <= 0) {
        g_hudPacer.prev_val = 0;
        return;
    }
    if (!g_hudPacer.should_tick(old_val, cheats::g_roulette_timer, gh_fps60_on()))
        ctx.gpr[2].s64[0] = old_val;
}

EE_MID_HOOK(gh_roulette_pose_hold) {
    if (cheats::g_roulette_timer == 0u || ctx.gpr[2].u64[0] == 0ull) return;
    const uint32_t gene = ctx.gpr[17].u32[0];
    if (!inRam(gene, kPlRouletteConfirmed + 4u)) return;
    const int32_t timer = rd<int32_t>(ctx.rdram, gene + kPlRouletteTimer);
    const int32_t confirmed = rd<int32_t>(ctx.rdram, gene + kPlRouletteConfirmed);
    const uint16_t flags = rd<uint16_t>(ctx.rdram, gene + kPlRouletteFlags);
    if (timer > 0 && confirmed == 0 && (flags & 0x100u) != 0u)
        ctx.gpr[2].u64[0] = 0ull;
}
