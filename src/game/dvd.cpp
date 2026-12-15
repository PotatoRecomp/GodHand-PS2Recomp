#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"
#include "kernel/runtime.h"
#include "kernel/scheduler.h"

// cDvd::CheckWait (0x201160) spins on the request status until an interrupt
// lets the loader thread run. Nothing else changes while it spins, so jump the
// guest clock to the next scheduled event instead of burning host time.
EE_MID_HOOK(gh_dvd_check_wait) {
    if (!ctx.irq_enabled || ctx.load_irq_pending()) return;
    auto& scheduler = *ctx.rt->scheduler;
    const auto next = scheduler.next_event_cycle();
    if (next > ctx.rt->virtual_cycles)
        scheduler.advance_cycles(ctx, next - ctx.rt->virtual_cycles);
}
