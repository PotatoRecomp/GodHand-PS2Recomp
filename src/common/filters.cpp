#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_abi.h"

#include <bit>
#include <cstring>

EE_MID_HOOK(gh_select_depth_filter) {
    // The GS depth-to-alpha shuffle aliases VRAM as several pixel formats (PSMT8H).
    // Separate HW render targets can't reproduce it. Mask only these two dispatches
    // (0x08 at 0x002a0a70 -> sub_0029e8e0, and 0x4000 at 0x002a0a8c -> sub_002a39a8,
    // its Sta::kEvent cutscene twin; both verified in SLUS_215.03), not the stored
    // room flags or the other passes in Filter_main.
    ctx.gpr[2].u64[0] &= ~uint64_t{0x4008};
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
    k = app::Get().resolution_scale > 1.0f ? 0x80u : game_k;
    std::memcpy(ctx.rdram + kWeight, &k, 4);
}
