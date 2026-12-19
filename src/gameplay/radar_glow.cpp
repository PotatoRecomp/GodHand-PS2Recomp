// Radar Free-Camera Glow (SLUS_215.03), ported from God Hand: Rearmed's radar_glow.cpp onto our SDK's GifGs swizzle.
#include "radar_glow.h"

#include "modern_controls.h"
#include "core/log.h"
#include "hw/gif_gs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kCorePointer = 0x7474A0u + 0x558u; // GameWork.langData (core_usa.bin)
constexpr uint32_t kDataOff = 0x11C830u;
constexpr uint32_t kClutOff = 0x124930u;
constexpr int kWidth = 128;
constexpr int kHeight = 256;
constexpr size_t kPayloadBytes = static_cast<size_t>(kWidth) * kHeight;
constexpr size_t kClutBytes = 1024u;

constexpr float kFloorShare = 0.765f;
constexpr float kInnerShare = 0.66f;
constexpr float kFadeShare = 0.05f;
constexpr float kStrength = 0.85f;
constexpr float kGlowRgb[3] = {255.0f, 214.0f, 72.0f};
constexpr int kRampEntries = 8;

// FNV-1a 64-bit helper to verify core_usa.bin texture has been loaded cleanly (non-zero, valid CLUT).
bool g_captured = false;
bool g_built = false;
bool g_appliedGlow = false;
uint32_t g_lastCore = 0u;
uint32_t g_frameTick = 0u;
std::vector<uint8_t> g_origData, g_origClut;
std::vector<uint8_t> g_glowData, g_glowClut;
std::vector<uint16_t> g_offsets;

uint32_t rd32(const uint8_t* rdram, uint32_t a) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (a & kRamMask), sizeof(v));
    return v;
}

int clutSlot(int index) {
    return (index & 0xE7) | ((index & 0x08) << 1) | ((index & 0x10) >> 1);
}

void makeOffsets() {
    if (!g_offsets.empty()) return;
    std::vector<uint16_t> inv(kPayloadBytes / 4u, 0u);
    for (uint32_t y = 0; y < 128u; ++y) {
        for (uint32_t x = 0; x < 64u; ++x) {
            const uint32_t w = ps2::hw::GifGs::addr_psmct32(0u, 1u, x, y, false);
            if (w < inv.size()) inv[w] = static_cast<uint16_t>(y * 64u + x);
        }
    }
    g_offsets.resize(kPayloadBytes);
    for (uint32_t y = 0; y < static_cast<uint32_t>(kHeight); ++y) {
        for (uint32_t x = 0; x < static_cast<uint32_t>(kWidth); ++x) {
            const uint32_t a = ps2::hw::GifGs::addr_psmt8(0u, 2u, x, y);
            const uint32_t w = a >> 2u;
            const uint32_t slot = (w < inv.size()) ? static_cast<uint32_t>(inv[w]) * 4u + (a & 3u) : 0u;
            g_offsets[y * static_cast<uint32_t>(kWidth) + x] = static_cast<uint16_t>(slot);
        }
    }
}

struct Disc {
    float cx = 0.0f, cy = 0.0f, radius = 0.0f;
};

Disc findDisc(const std::vector<uint8_t>& tex, const std::array<std::array<int, 4>, 256>& pal) {
    const int w = static_cast<int>(static_cast<float>(kWidth) * 0.86f);
    const int h = static_cast<int>(static_cast<float>(kHeight) * 0.41f);
    int maxAlpha = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            maxAlpha = std::max(maxAlpha, pal[tex[static_cast<size_t>(y * kWidth + x)]][3]);
    if (maxAlpha < 0x40) return {};
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (static_cast<float>(pal[tex[static_cast<size_t>(y * kWidth + x)]][3]) < static_cast<float>(maxAlpha) * 0.9f)
                continue;
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
    }
    if (x1 < x0 || y1 < y0) return {};
    Disc d;
    d.cx = static_cast<float>(x0 + x1 + 1) * 0.5f;
    d.cy = static_cast<float>(y0 + y1 + 1) * 0.5f;
    d.radius = static_cast<float>((x1 - x0 + 1) + (y1 - y0 + 1)) * 0.25f;
    return d;
}

float glowWeight(float r, const Disc& disc) {
    const float floorR = kFloorShare * disc.radius;
    const float inner = kInnerShare * floorR;
    const float fadeEnd = floorR + kFadeShare * disc.radius;
    if (r < inner || r >= fadeEnd) return 0.0f;
    if (r > floorR) {
        const float f = 1.0f - (r - floorR) / (fadeEnd - floorR);
        return kStrength * f * f;
    }
    const float t = (r - inner) / (floorR - inner);
    const float s = t * t * (3.0f - 2.0f * t);
    return kStrength * std::pow(s, 1.4f);
}

bool buildNativeGlow() {
    makeOffsets();
    std::vector<uint8_t> tex(kPayloadBytes);
    for (size_t i = 0; i < kPayloadBytes; ++i) tex[i] = g_origData[g_offsets[i]];

    std::array<std::array<int, 4>, 256> pal{};
    for (int k = 0; k < 256; ++k)
        for (int c = 0; c < 4; ++c)
            pal[static_cast<size_t>(k)][static_cast<size_t>(c)] = g_origClut[static_cast<size_t>(clutSlot(k) * 4 + c)];

    const Disc disc = findDisc(tex, pal);
    // Sanity check: God Hand's PS2 radar disc sits near (53, 53) with radius ~48.
    if (disc.radius < 30.0f || disc.radius > 62.0f || std::fabs(disc.cx - 53.0f) > 12.0f || std::fabs(disc.cy - 53.0f) > 12.0f)
        return false;

    std::array<int, 256> count{};
    for (uint8_t v : tex) ++count[v];

    std::vector<int> order;
    for (int k = 0; k < 256; ++k)
        if (pal[static_cast<size_t>(k)][3] >= 0x80) order.push_back(k);
    if (order.size() < 16u) return false;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return count[static_cast<size_t>(a)] < count[static_cast<size_t>(b)];
    });

    std::array<bool, 256> ramp{};
    for (int i = 0; i < kRampEntries && i < static_cast<int>(order.size()); ++i)
        ramp[static_cast<size_t>(order[static_cast<size_t>(i)])] = true;

    auto nearest = [&](const float col[3], bool withRamp) {
        int best = 0;
        float bestD = 1e30f;
        for (int k = 0; k < 256; ++k) {
            const auto& p = pal[static_cast<size_t>(k)];
            if (p[3] < 0x80 || (ramp[static_cast<size_t>(k)] && !withRamp)) continue;
            const float d0 = static_cast<float>(p[0]) - col[0];
            const float d1 = static_cast<float>(p[1]) - col[1];
            const float d2 = static_cast<float>(p[2]) - col[2];
            const float d = d0 * d0 + d1 * d1 + d2 * d2;
            if (d < bestD) {
                bestD = d;
                best = k;
            }
        }
        return best;
    };

    for (size_t i = 0; i < kPayloadBytes; ++i) {
        if (!ramp[tex[i]]) continue;
        const auto& p = pal[tex[i]];
        const float col[3] = {static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
        tex[i] = static_cast<uint8_t>(nearest(col, false));
    }

    const int floorX = std::clamp(static_cast<int>(disc.cx - 0.3f * disc.radius), 0, kWidth - 1);
    const int floorY = std::clamp(static_cast<int>(disc.cy + 0.3f * disc.radius), 0, kHeight - 1);
    const auto& floor = pal[tex[static_cast<size_t>(floorY * kWidth + floorX)]];

    std::vector<int> rampIndex;
    for (int k = 0; k < 256; ++k)
        if (ramp[static_cast<size_t>(k)]) rampIndex.push_back(k);

    g_glowClut = g_origClut;
    for (size_t i = 0; i < rampIndex.size(); ++i) {
        const float w = kStrength * (static_cast<float>(i) + 1.0f) / static_cast<float>(rampIndex.size());
        uint8_t* e = g_glowClut.data() + clutSlot(rampIndex[i]) * 4;
        for (int c = 0; c < 3; ++c) {
            const float v = static_cast<float>(floor[static_cast<size_t>(c)]) * (1.0f - w) + kGlowRgb[c] * w;
            e[c] = static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 255.0f)));
            pal[static_cast<size_t>(rampIndex[i])][static_cast<size_t>(c)] = e[c];
        }
        e[3] = 0x80;
        pal[static_cast<size_t>(rampIndex[i])][3] = 0x80;
    }

    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const float r = std::hypot(static_cast<float>(x) + 0.5f - disc.cx, static_cast<float>(y) + 0.5f - disc.cy);
            const float w = glowWeight(r, disc);
            if (w <= 0.0f) continue;
            uint8_t& v = tex[static_cast<size_t>(y * kWidth + x)];
            const auto& p = pal[v];
            if (p[3] < 0x80) continue;
            float col[3];
            for (int c = 0; c < 3; ++c)
                col[c] = static_cast<float>(p[static_cast<size_t>(c)]) * (1.0f - w) + kGlowRgb[c] * w;
            v = static_cast<uint8_t>(nearest(col, true));
        }
    }

    g_glowData.assign(kPayloadBytes, 0u);
    for (size_t i = 0; i < kPayloadBytes; ++i) g_glowData[g_offsets[i]] = tex[i];
    return true;
}

bool knownBytes(const uint8_t* mem, const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    return std::memcmp(mem, a.data(), a.size()) == 0 || std::memcmp(mem, b.data(), b.size()) == 0;
}
}  // namespace

void gh_radar_glow_frame(uint8_t* rdram) {
    if (!rdram) return;
    ++g_frameTick;
    const uint32_t core = rd32(rdram, kCorePointer) & 0x1FFFFFFFu;
    if (core < 0x100000u || core > kRamSize - kClutOff - kClutBytes || (core & 0xFu) != 0u) return;

    uint8_t* data = rdram + core + kDataOff;
    uint8_t* clut = rdram + core + kClutOff;

    if (!g_captured) {
        if ((g_frameTick % 60u) != 0u) return;
        g_origData.assign(data, data + kPayloadBytes);
        g_origClut.assign(clut, clut + kClutBytes);
        if (!buildNativeGlow()) {
            g_origData.clear();
            g_origClut.clear();
            return;
        }
        g_captured = true;
        g_built = true;
        g_lastCore = core;
        g_appliedGlow = false;
        LOGR("radar glow: captured core_usa.bin radar at 0x%08x", core);
        return;
    }

    if (!g_built) return;
    const bool wantGlow = gh_modern_free_camera_now();
    if (wantGlow == g_appliedGlow && core == g_lastCore && (g_frameTick % 60u) != 0u) return;
    g_lastCore = core;

    const std::vector<uint8_t>& wantData = wantGlow ? g_glowData : g_origData;
    const std::vector<uint8_t>& wantClut = wantGlow ? g_glowClut : g_origClut;
    if (std::memcmp(data, wantData.data(), kPayloadBytes) != 0 && knownBytes(data, g_origData, g_glowData))
        std::memcpy(data, wantData.data(), kPayloadBytes);
    if (std::memcmp(clut, wantClut.data(), kClutBytes) != 0 && knownBytes(clut, g_origClut, g_glowClut))
        std::memcpy(clut, wantClut.data(), kClutBytes);
    g_appliedGlow = wantGlow;
}
