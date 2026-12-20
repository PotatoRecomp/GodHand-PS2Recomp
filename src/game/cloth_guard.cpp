#include "core/log.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"

#include <atomic>
#include <cstdint>

namespace {

constexpr uint32_t kRamMin = 0x00100000u;
constexpr uint32_t kRamEnd = 0x02000000u;
constexpr int32_t kMaxClothDim = 128;
constexpr uint64_t kClothVertStride = 80ull;

std::atomic<uint32_t> g_cloth_guard_logs{0};

}  // namespace

// Guard AddWind__5ClothRC4cVecfT1f (0x002AE218) at 0x002AE268 (lw v0, 4(s3) right before bltz v0, epilogue).
// Prevents an infinite/billion-iteration EE hang (0 FPS freeze) if a stage wind trigger (e.g. r105)
// passes a NULL, dangling, or corrupted Cloth* (observed in Report #99 on a modded ISO).
EE_MID_HOOK_BOOL(gh_cloth_addwind_guard) {
    const uint32_t cloth = ctx.gpr[19].u32[0];
    if (cloth < kRamMin || cloth > kRamEnd - 20u || (cloth & 3u) != 0u) {
        if (g_cloth_guard_logs.fetch_add(1u, std::memory_order_relaxed) < 8u) {
            LOGW("cloth: skipped AddWind on out-of-range Cloth* 0x%08X", cloth);
        }
        ctx.gpr[2].s64[0] = -1;
        return true;
    }

    const int32_t width = static_cast<int32_t>(ps2::mem::read32(ctx, cloth));
    const int32_t height = static_cast<int32_t>(ps2::mem::read32(ctx, cloth + 4u));
    if (width < 0 || height < 0) {
        ctx.gpr[2].s64[0] = -1;
        return true;
    }

    const uint32_t verts = ps2::mem::read32(ctx, cloth + 16u);
    const bool dims_ok = (width <= kMaxClothDim) && (height <= kMaxClothDim);
    const bool verts_ok = (verts >= kRamMin) && (verts < kRamEnd) && ((verts & 3u) == 0u);
    const uint64_t need_bytes =
        dims_ok ? (static_cast<uint64_t>(width) + 1ull) * (static_cast<uint64_t>(height) + 1ull) * kClothVertStride
                : UINT64_MAX;
    const bool range_ok = verts_ok && (need_bytes <= static_cast<uint64_t>(kRamEnd - verts));

    if (!dims_ok || !range_ok) {
        if (g_cloth_guard_logs.fetch_add(1u, std::memory_order_relaxed) < 8u) {
            LOGW("cloth: skipped AddWind on invalid Cloth* 0x%08X (w=%d h=%d verts=0x%08X)",
                 cloth, width, height, verts);
        }
        ctx.gpr[2].s64[0] = -1;
        return true;
    }

    ctx.gpr[2].s64[0] = static_cast<int64_t>(height);
    return true;
}
