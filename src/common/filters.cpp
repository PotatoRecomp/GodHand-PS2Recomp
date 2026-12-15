#include "cpu/ee_abi.h"

#include <bit>

EE_MID_HOOK(gh_select_depth_filter) {
    // The GS depth-to-alpha shuffle aliases VRAM as several pixel formats.
    // Separate PC render targets can't reproduce it. Mask only this dispatch,
    // not the stored room flags or the other passes in Filter_main.
    ctx.gpr[2].u64[0] &= ~uint64_t{0x08};
}

EE_MID_HOOK(gh_scale_bloom) {
    // Each blur axis encodes weights at 256 per unit, but GS modulation uses
    // 128. Compensate both axes before the composite gain is packed to a byte.
    const float gain = std::bit_cast<float>(ctx.fpr[0]);
    ctx.fpr[0] = std::bit_cast<uint32_t>(gain * 0.25f);
}
