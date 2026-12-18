// God Reel (roulette) D-pad support (SLUS_215.03): cCockRoulette active state (sub_00145810)
// checks GameWork+0x1A0 (kCommand pressed) at 0x00145898 (`and v1, v1, a0`) against
// 0x00030100_00000000 (bit 40 = R1, bit 48 = LS_UP, bit 49 = LS_DOWN). Add D-pad UP (bit 24)
// and D-pad DOWN (bit 25) from the command map tables at 0x003C3D50 / 0x003C3E50 so D-pad
// rotates the reel with the game's own animation and wrap-around.
#include "cpu/ee_abi.h"

namespace {
constexpr uint64_t kDpadUp = 1ull << 24;
constexpr uint64_t kDpadDown = 1ull << 25;
}  // namespace

EE_MID_HOOK(gh_roulette_dpad) {
    ctx.gpr[4].u64[0] |= kDpadUp | kDpadDown;
}
