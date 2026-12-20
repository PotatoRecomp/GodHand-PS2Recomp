#include "smoke_filter.h"

#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <bit>
#include <cstring>

uint32_t gh_smoke_effects = 0u;

namespace {
constexpr uint32_t kGuestRamMin = 0x00100000u;
constexpr uint32_t kGuestRamMax = 0x01FF0000u;

inline bool isValidGuestPtr(uint32_t addr, uint32_t bytes) noexcept {
    return addr >= kGuestRamMin && addr <= (kGuestRamMax - bytes);
}
} // namespace

EE_MID_HOOK_BOOL(gh_filter_esp_draw) {
    // Replaces `lw $v1, 44($v0)` at 0x002FB474 inside TransEsp__Fv (0x002FB310, SLUS_215.03):
    //   $v0 (gpr[2])  = espWork vtable pointer
    //   $a1 (gpr[5])  = espWork*
    //   $s0 (gpr[16]) = pool slot index (0..1023)
    // Returning false executes the original `lw $v1, 44($v0)`; returning true keeps the overridden $v1.
    const uint32_t work = ctx.gpr[5].u32[0];
    if (!isValidGuestPtr(work, 1024u)) {
        return false;
    }

    const uint32_t slot = ctx.gpr[16].u32[0];
    static uint32_t s_last_slot = 0xFFFFFFFFu;
    static uint32_t s_esp07_this_frame = 0u;
    static uint32_t s_particle_this_frame = 0u;
    if (slot <= s_last_slot) {
        s_esp07_this_frame = 0u;
        s_particle_this_frame = 0u;
    }
    s_last_slot = slot;

    gh_smoke::EspDrawInfo info{};
    info.esp_id = ctx.rdram[work + gh_smoke::kEspOffId];
    info.blend_id = ctx.rdram[work + gh_smoke::kEspOffBlendId];
    info.slot_index = slot;

    // Demon Spawn (EST[58]) fires up to 4 overlapping esp07 radial zoom-blurs in the same frame.
    // Running 2nd..4th full-screen esp07s on top of each other compounds additive brightness to
    // solid white and multiplies 0x0E00 <-> 0x3C00 render-pass switches by 4x on mobile tile GPUs.
    if (info.esp_id == 7u) {
        ++s_esp07_this_frame;
        if (s_esp07_this_frame > 1u) {
            ctx.gpr[3].s64[0] = static_cast<int64_t>(static_cast<int32_t>(gh_smoke::kNoopEspDrawVa));
            return true;
        }
    }

    const uint32_t mode = gh_smoke_effects;
    if (mode == 0u) {
        return false;
    }

    if (gh_smoke::isSmokeCandidateClass(info.esp_id)) {
        ++s_particle_this_frame;
    }

    uint32_t est = 0u;
    std::memcpy(&est, ctx.rdram + work + gh_smoke::kEspOffEst, 4);
    if (isValidGuestPtr(est, 752u)) {
        info.has_est = true;
        std::memcpy(&info.tex_type, ctx.rdram + est + gh_smoke::kEstOffTexType, 2);
        info.tex_id = ctx.rdram[est + gh_smoke::kEstOffTexId];
    }

    if (!gh_smoke::shouldSkipEspDraw(mode, info, s_particle_this_frame)) {
        return false;
    }

    ctx.gpr[3].s64[0] = static_cast<int64_t>(static_cast<int32_t>(gh_smoke::kNoopEspDrawVa));
    return true;
}

EE_MID_HOOK(gh_esp07_cap_passes) {
    // Runs at 0x002E9DC4 inside sub_002E9D48 (esp07 radial zoom-blur, SLUS_215.03), right after
    // `addiu $s7, $v0, -1` and before `bltz $s7, L_002ea74c`. Each extra pass ping-pongs
    // 0x0E00 <-> 0x3C00 (2 render-pass switches per pass) and compounds additive brightness.
    // Reduced/Off: 1 pass (0 RT copies); Full: <=2 passes (1 RT copy).
    const int32_t max_last_idx = (gh_smoke_effects >= 1u) ? 0 : 1;
    if (ctx.gpr[23].s32[0] > max_last_idx) {
        ctx.gpr[23].s64[0] = static_cast<int64_t>(max_last_idx);
    }
}

EE_MID_HOOK(gh_esp07_skip_unused_copy) {
    // Runs at 0x002EA734 inside sub_002E9D48 right before `jal sub_002FF8A0` (SLUS_215.03).
    // At this point $s7 (gpr[23]) already holds `pass_idx - 1` loaded from sp+188: Pass 0 has
    // $s7 < 0 and samples 0x0000 (previous display buffer), never 0x3C00. Clearing a4 (gpr[8])
    // skips the unused sub_002FA620(0x0E00 -> 0x3C00) copy before Pass 0 (saves 2 RP switches
    // per esp07 with zero visual change).
    if (ctx.gpr[23].s32[0] < 0) {
        ctx.gpr[8].u64[0] = 0ull;
    }
}

EE_MID_HOOK(gh_select_depth_filter) {
    // Every Filter_main (0x002A0940) pass except sub_0029F7D8 (0x0100, pure PSMCT32)
    // writes a scratch HW RT (0x2800) and re-samples it as PSMT8H with a CLUT. Because
    // separate HW render targets never write back to CPU VRAM, those passes sample stale
    // VRAM in 64x32 page-swizzled blocks (e.g. sub_002A1BF8 sepia flashback in r205,
    // verified in SLUS_215.03). Clear only the transient dispatch register at each
    // r2-tested site without altering stored room flags.
    ctx.gpr[2].u64[0] = 0;
}

EE_MID_HOOK(gh_skip_filter_r3) {
    // Companion to gh_select_depth_filter for r3-tested dispatches in Filter_main:
    // 0x002a0af8 (flags2 & 0x0004 -> sub_002A1640) and 0x002a0b40 (0x00747A24 & 0x20000
    // -> sub_002A1BF8).
    ctx.gpr[3].u64[0] = 0;
}

EE_MID_HOOK(gh_skip_filter_tone_map) {
    // Clears transient flags 0x0400 (sepia) and 0x1000 (grayscale) at 0x002a0b2c before
    // sub_002A1BF8; Filter_main falls through to 0x002a0b64 to reset +0x19AD8/+0x19ADA.
    ctx.gpr[5].u64[0] &= ~uint64_t{0x1400};
}

EE_MID_HOOK(gh_skip_filter_prepare_source) {
    // Sets the transient skip bit (0x1000) at 0x002a09a8 so gh_filter_prepare_source
    // (sub_00299DE0) is skipped once all five of its PSMT8H consumers (0x0008, 0x0010,
    // 0x0080, 0x4000, flags2 & 0x0002) are disabled.
    ctx.gpr[3].u64[0] |= uint64_t{0x1000};
}

EE_MID_HOOK(gh_scale_bloom) {
    // Each blur axis encodes weights at 256 per unit, but GS modulation uses
    // 128. Compensate both axes before the composite gain is packed to a byte.
    const float gain = std::bit_cast<float>(ctx.fpr[0]);
    ctx.fpr[0] = std::bit_cast<uint32_t>(gain * 0.25f);
}

EE_MID_HOOK(gh_flip_flicker_weight) {
    // God Hand: Rearmed (function_hooks.cpp, GPL-3): the flip copy (0x30B870) blends the frame with copies one line up
    // and down, weight k = [0x3C3CCC] (0x40), as an interlace flicker filter. Above 1x those copies land SCALE rows
    // away, so every edge shows three times. k = 0x80 makes it a plain copy; at 1x the game keeps its own weight.
    constexpr uint32_t kWeight = 0x3C3CCC;
    static uint32_t game_k = 0;
    uint32_t k;
    std::memcpy(&k, ctx.rdram + kWeight, 4);
    if (!game_k) { game_k = k; LOGR("filters: flip flicker weight 0x%x", k); }
    bool upscaled = app::Get().resolution_scale > 1.0f;
#if defined(__ANDROID__)
    if (!upscaled && app::Get().gs_hardware) {
        const auto win = app::WindowSize();
        const uint32_t short_side = std::min(win.width, win.height);
        if (short_side > 0u) {
            const float eff_scale = (static_cast<float>(short_side) *
                                     (static_cast<float>(app::Get().render_percent) / 100.0f)) / 448.0f;
            upscaled = eff_scale > 1.0f;
        }
    }
#endif
    k = upscaled ? 0x80u : game_k;
    std::memcpy(ctx.rdram + kWeight, &k, 4);
}
