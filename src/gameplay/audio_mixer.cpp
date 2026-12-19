// Music / Voices volume mixer (SLUS_215.03), ported from God Hand: Rearmed's game_options.cpp.
// Music & voice lines are CRI ADX streams driven by SDE:
//   - 0x00373FF0 (1-channel node: a0 = node, a1 = category, f12 = volume)
//   - 0x003745C0 (multi-channel node: a0 = node, a1 = category, a2 = channel, f12 = volume)
//   - 0x00374070 / 0x00374650: f20 (0..127 before clamp & dB table) scaled by Music or Voices gain.
// BGM pool lives at cSnd (0x5FEE00) + 0x2380 = 0x601180 (16 nodes x 0xDC bytes); bank 1 (0x81 at +0x8C)
// is cutscene streams (voices + music mixed -> follows Voices), bank 0 is Music, all other nodes are Voices.
#include "audio_mixer.h"

#include "../common/guest_call.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

float gh_music_volume = 1.0f;
float gh_effects_volume = 1.0f;
float gh_voices_volume = 1.0f;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kBgmPool = 0x5FEE00u + 0x2380u;
constexpr uint32_t kBgmNodeSize = 0xDCu;
constexpr uint32_t kBgmNodeCount = 16u;
constexpr uint32_t kStreamVolume1 = 0x00373FF0u;
constexpr uint32_t kStreamVolumeN = 0x003745C0u;

struct StreamCall {
    uint32_t node = 0;
    uint32_t category = 0;
    int32_t channel = -1; // -1 = 1-channel setter
    float volume = 0.0f;
};

std::mutex g_streamMutex;
std::vector<StreamCall> g_streamCalls;
float g_lastMusicGain = -1.0f;
float g_lastVoicesGain = -1.0f;
bool g_reapplying = false;

uint32_t rd32(const uint8_t* rdram, uint32_t addr) {
    uint32_t v = 0;
    std::memcpy(&v, rdram + (addr & kRamMask), sizeof(v));
    return v;
}

bool isMusicNode(const uint8_t* rdram, uint32_t node) {
    const uint32_t phys = node & kRamMask;
    if (phys < kBgmPool || phys >= kBgmPool + kBgmNodeSize * kBgmNodeCount ||
        (phys - kBgmPool) % kBgmNodeSize != 0u)
        return false;
    int32_t bank = 0;
    std::memcpy(&bank, rdram + phys + 0x8Cu, sizeof(bank));
    return (bank - 0x80) != 1;
}

void recordStreamCall(uint32_t node, uint32_t category, int32_t channel, float asked) {
    if (g_reapplying) return;
    if ((node & kRamMask) < 0x100000u || (node & kRamMask) >= kRamSize - 0x100u) return;
    std::lock_guard<std::mutex> lock(g_streamMutex);
    auto it = std::find_if(g_streamCalls.begin(), g_streamCalls.end(),
                           [&](const StreamCall& c) { return c.node == node && c.channel == channel; });
    if (it == g_streamCalls.end()) {
        if (g_streamCalls.size() < 128u) g_streamCalls.push_back({node, category, channel, asked});
    } else {
        *it = {node, category, channel, asked};
    }
}
}  // namespace

// Entry of 0x00373FF0: a0 = node, a1 = category, f12 = asked volume.
EE_MID_HOOK(gh_stream_volume_1) {
    recordStreamCall(ctx.gpr[4].u32[0], ctx.gpr[5].u32[0], -1, std::bit_cast<float>(ctx.fpr[12]));
}

// Entry of 0x003745C0: a0 = node, a1 = category, a2 = channel, f12 = asked volume.
EE_MID_HOOK(gh_stream_volume_n) {
    recordStreamCall(ctx.gpr[4].u32[0], ctx.gpr[5].u32[0], ctx.gpr[6].s32[0], std::bit_cast<float>(ctx.fpr[12]));
}

// 0x00374070 (node in s0 = gpr[16]): scale f20 (0..127) before clamp & dB lookup.
EE_MID_HOOK(gh_stream_gain_1) {
    const float gain = isMusicNode(ctx.rdram, ctx.gpr[16].u32[0]) ? gh_music_gain() : gh_voices_gain();
    const float scaled = std::bit_cast<float>(ctx.fpr[20]) * gain;
    ctx.fpr[20] = std::bit_cast<uint32_t>(scaled);
}

// 0x00374650 (node in s2 = gpr[18]): scale f20 (0..127) before clamp & dB lookup.
EE_MID_HOOK(gh_stream_gain_n) {
    const float gain = isMusicNode(ctx.rdram, ctx.gpr[18].u32[0]) ? gh_music_gain() : gh_voices_gain();
    const float scaled = std::bit_cast<float>(ctx.fpr[20]) * gain;
    ctx.fpr[20] = std::bit_cast<uint32_t>(scaled);
}

void gh_audio_mixer_frame(ps2::CpuContext& ctx) {
    const float mg = gh_music_gain();
    const float vg = gh_voices_gain();
    if (std::fabs(mg - g_lastMusicGain) < 1e-5f && std::fabs(vg - g_lastVoicesGain) < 1e-5f)
        return;
    g_lastMusicGain = mg;
    g_lastVoicesGain = vg;

    std::vector<StreamCall> calls;
    {
        std::lock_guard<std::mutex> lock(g_streamMutex);
        g_streamCalls.erase(std::remove_if(g_streamCalls.begin(), g_streamCalls.end(),
                                           [&](const StreamCall& c) { return rd32(ctx.rdram, c.node) == 0u; }),
                            g_streamCalls.end());
        calls = g_streamCalls;
    }
    if (calls.empty()) return;

    g_reapplying = true;
    for (const StreamCall& c : calls) {
        if (c.channel < 0) {
            callGuestF12(ctx, kStreamVolume1, {c.node, c.category}, c.volume);
        } else {
            callGuestF12(ctx, kStreamVolumeN, {c.node, c.category, static_cast<uint32_t>(c.channel)}, c.volume);
        }
    }
    g_reapplying = false;
}
