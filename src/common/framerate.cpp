#include "app/app.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"
#include "kernel/runtime.h"
#include "../fps60/fps60.h"

#include <atomic>

void gh_fps60_frame(uint8_t* rdram, uint8_t divider); // src/fps60/fps60.cpp

namespace {
std::atomic<uint64_t> g_game_frames{0};
}

uint64_t gh_game_frame_count() {
    return g_game_frames.load(std::memory_order_relaxed);
}

EE_MID_HOOK(gh_select_frame_rate) {
    g_game_frames.fetch_add(1u, std::memory_order_relaxed);
    // Mode changes restore two fields per frame. Select one before the wait
    // so 0x30aee8 and moveMotion (0x157c7c) both use the game's half step.
    constexpr uint32_t fields_per_frame = 0x00747a09;
    // SetEventFrame (0x30d168) / Sta::kEvent (in-game cutscene): stand down unconditionally even on the first
    // event frame while 0x747a10 still holds 1 from the preceding 60 FPS frame.
    const bool event_wait = (ps2::mem::read32(ctx, 0x00747a84) & 0x20000000u) != 0;
#ifdef PS2RECOMP_ANDROID
    static bool prev_event_wait = false;
    const bool event_entered = event_wait && !prev_event_wait;
    prev_event_wait = event_wait;
    if (event_wait) {
        return gh_fps30_frame(ctx.rdram, /*is_event=*/true, /*reset=*/event_entered);
    }
    if (!gh_fps60_wanted()) {
        // Keep strict native 30 FPS pacing (divider 2) when frame skip is off to avoid fast-forward/skip feel
        // and the feedback loop of doubling GPU/GS frames during catch-up bursts. Only engage catch-up when
        // frame_skip is Auto.
        if (app::Get().frame_skip != 0u) {
            return gh_fps30_frame(ctx.rdram, /*is_event=*/false, /*reset=*/false);
        }
        return gh_fps60_off(ctx.rdram);
    }
#else
    if (!gh_fps60_wanted()) return gh_fps60_off(ctx.rdram);
#endif
    gh_fps60_frame(ctx.rdram, event_wait ? 2 : 1); // writes fields_per_frame
}

// The vblank handler (0x30b258, `ld v1, GS_CSR`) only keeps FIELD (bit 13), which the scheduler flips at each
// vblank on the EE side. Read as MMIO it drained the GS worker whenever SIGNAL/FINISH had been cleared: on a phone
// the EE then slept 44% of the frame waiting for VU1 and the GIF thread. FIELD needs no drain.
EE_MID_HOOK_BOOL(gh_vblank_csr) {
#ifdef PS2RECOMP_ANDROID
    ctx.gpr[3].u64[0] = __atomic_load_n(&ctx.rt->gs_csr, __ATOMIC_RELAXED);
    return true;
#else
    (void)ctx;
    return false; // desktop: the SDK's read, as before
#endif
}
