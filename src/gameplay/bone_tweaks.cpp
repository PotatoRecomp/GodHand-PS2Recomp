// Money (85%..130%) female chest bone scaling & Buck Breaker bust-hold (SLUS_215.03),
// game knowledge ported from God Hand: Rearmed's bone_tweaks.cpp (GPL-3) onto our own SDK.
#include "bone_tweaks.h"

#include "punish_fit.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

float gh_money = 1.0f;

namespace gh_bone_tweaks {
namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kTransCallSite = 0x0014A4C0u;  // First cModel::getMeshPtr call inside cModel::Trans
constexpr uint32_t kPartsFirst = 0x144u;
constexpr uint32_t kPartNext = 0x144u;
constexpr uint32_t kPartMtx = 0x80u;
constexpr uint32_t kPartNum = 0x2B4u;
constexpr int kChestBone = 29;
constexpr int kChestParent = 2;

bool inRam(uint32_t a, uint32_t size = 4u) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a < kRamSize && size <= kRamSize - a;
}
uint32_t rd32(const uint8_t* rdram, uint32_t a) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (a & kRamMask), 4);
    return v;
}

struct Saved {
    uint32_t address = 0u;
    std::array<float, 16> original{};
    std::array<float, 16> modified{};
};

std::vector<Saved> g_saved;

void placeMoney(uint8_t* rdram, uint32_t model) {
    const float scale = std::clamp(gh_money, 0.85f, 1.30f);
    const float hold = std::clamp(gh_punish_fit::bustHold(rdram, model), 0.0f, 1.0f);
    if ((std::fabs(scale - 1.0f) < 0.001f && hold <= 0.0f) || !inRam(model, 0x2E4u)) return;

    const int n = rdram[(model + kPartNum) & kRamMask];
    if (n <= kChestBone || n > 64) return;

    uint32_t part = rd32(rdram, model + kPartsFirst);
    uint32_t parent = 0u;
    uint32_t chest = 0u;
    for (int i = 0; i <= kChestBone; ++i) {
        if (!inRam(part, 0x160u)) return;
        if (i == kChestParent) parent = part;
        if (i == kChestBone) chest = part;
        part = rd32(rdram, part + kPartNext);
    }

    // Female skeleton check: bone 29 hangs off upper spine (2) at chest height/front; men & Gene put 29 on head (4).
    if (rd32(rdram, chest + 0x148u) != parent) return;
    float bind[3] = {};
    std::memcpy(bind, rdram + ((chest + 0xE0u) & kRamMask), sizeof(bind));
    if (!std::isfinite(bind[0]) || !std::isfinite(bind[1]) || !std::isfinite(bind[2])) return;
    if (bind[1] < 0.03f || bind[1] > 0.25f || bind[2] < 0.0f || bind[2] > 0.15f || std::fabs(bind[0]) > 0.03f) return;

    for (const Saved& s : g_saved)
        if (s.address == chest) return;  // Packed twice in one frame: scale once

    std::array<float, 16> parentMtx{};
    std::array<float, 16> chestMtx{};
    std::memcpy(parentMtx.data(), rdram + ((parent + kPartMtx) & kRamMask), 64);
    std::memcpy(chestMtx.data(), rdram + ((chest + kPartMtx) & kRamMask), 64);

    const ChestResult res = computeChestMatrix(parentMtx, chestMtx, scale, hold);
    std::memcpy(rdram + ((chest + kPartMtx) & kRamMask), res.matrix.data(), 64);
    g_saved.push_back(Saved{chest, chestMtx, res.matrix});
}

}  // namespace

void frame(uint8_t* rdram) {
    if (g_saved.empty() || !rdram) return;
    for (const Saved& s : g_saved) {
        if (!inRam(s.address, 0x160u)) continue;
        std::array<float, 16> now{};
        std::memcpy(now.data(), rdram + ((s.address + kPartMtx) & kRamMask), 64);
        if (std::memcmp(now.data(), s.modified.data(), 64) == 0)
            std::memcpy(rdram + ((s.address + kPartMtx) & kRamMask), s.original.data(), 64);
    }
    g_saved.clear();
}

}  // namespace gh_bone_tweaks

// cModel::getMeshPtr(cModel*, int) at 0x0014B6F8: apply Money chest bone scaling right before drawing.
EE_FUNC(sub_0014B6F8) {
    if (ctx.gpr[31].u32[0] == 0x0014A4C0u) gh_bone_tweaks::placeMoney(ctx.rdram, ctx.gpr[4].u32[0]);
    __imp__sub_0014B6F8(ctx);
}
