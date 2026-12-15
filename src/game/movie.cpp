#include "cpu/ee_abi.h"
#include "core/log.h"
#include "kernel/runtime.h"
#include "kernel/scheduler.h"

EE_MID_HOOK(gh_wait_frame_interrupt) {
    // Only the four counter waits in the main loop are idle without a movie.
    // The end-of-frame call must not advance the guest clock.
    switch (ctx.gpr[31].u32[0]) {
    case 0x30ada0: case 0x30ade0: case 0x30ae40: case 0x30ae80: break;
    default: return;
    }
    if (!ctx.irq_enabled || ctx.load_irq_pending() ||
        ps2::mem::read8(ctx, ctx.gpr[4].u32[0] + 0x14)) return;
    auto& scheduler = *ctx.rt->scheduler;
    const auto next = scheduler.next_event_cycle();
    if (next > ctx.rt->virtual_cycles)
        scheduler.advance_cycles(ctx, next - ctx.rt->virtual_cycles);
}

EE_FUNC(sub_002B4BE8) {
    // The startup task accepts a zero movie handle when Sofdec is unavailable.
    if (ctx.gpr[31].u32[0] == 0x0030da3c && ctx.gpr[5].u32[0] == 0) {
        LOGD("Skipping the Clover startup movie");
        ctx.gpr[2].u64[0] = 0;
        return;
    }
    __imp__sub_002B4BE8(ctx);
}
