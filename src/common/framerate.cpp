#include "core/diag.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"

EE_MID_HOOK(gh_select_frame_rate) {
    static const bool enabled = diag::EnvFlag("PS2_GODHAND_60FPS");
    if (!enabled) return;

    // Mode changes restore two fields per frame. Select one before the wait
    // so 0x30aee8 and moveMotion (0x157c7c) both use the game's half step.
    constexpr uint32_t fields_per_frame = 0x00747a09;
    // SetEventFrame (0x30d168) can request a longer wait independently.
    const bool event_wait = (ps2::mem::read32(ctx, 0x00747a84) & 0x20000000u) != 0;
    const bool multi_field = event_wait && ps2::mem::read32(ctx, 0x00747a10) > 1;
    ps2::mem::write8(ctx, fields_per_frame, multi_field ? 2 : 1);
}
