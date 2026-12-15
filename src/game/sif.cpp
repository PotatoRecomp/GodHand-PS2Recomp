#include "cpu/ee_abi.h"

namespace {
// The IRX loader waits for an active transfer; later clients wait for completion.
// The SDK copies synchronously, so expose the channel until its first status poll.
uint32_t active_dma = 0;
}

EE_FUNC(sub_003B0060) {
    __imp__sub_003B0060(ctx);
    active_dma = ctx.gpr[2].u32[0];
}

EE_FUNC(sub_003B0040) {
    if (active_dma && ctx.gpr[4].u32[0] == active_dma) {
        active_dma = 0;
        ctx.gpr[2].s64[0] = 0;
        return;
    }
    __imp__sub_003B0040(ctx);
}
