#pragma once

#include <cstdint>

// Smoke, dust & heat-haze ESP draw filter for God Hand (SLUS_215.03).
//
// Mode values (persisted as `smoke_effects` in settings.toml):
//   0 = Full    (vanilla PS2 rendering)
//   1 = Reduced (50% smoke/dust particle density by stable pool-slot parity, skips esp18 distortion)
//   2 = Off     (skips smoke/dust clouds & esp18 distortion; keeps hit flashes, sparks, auras, 3D debris)
extern uint32_t gh_smoke_effects;

namespace gh_smoke {

// Verified SLUS_215.03 addresses & struct offsets (measured against assets/SLUS_215.03 & assets/GodHand.iso):
//   TransEsp__Fv (0x002FB310) indirect draw dispatch:
//     0x002FB470: lh   $a0, 40($v0)   ; this delta
//     0x002FB474: lw   $v1, 44($v0)   ; vtable->draw  <-- [[hook]] replace = true
//     0x002FB478: jalr $ra, $v1       ; delay slot: addu $a0, $a1, $a0
//   esp24::draw (0x002F4230): verified 2-instruction no-op (`jr $ra; nop`), already a TransEsp virtual draw target.
constexpr uint32_t kNoopEspDrawVa = 0x002F4230u;

// espWork (1024-byte pool entry) field offsets, verified in sub_002FACA8 / sub_00300EC0 / sub_002FEC38:
constexpr uint32_t kEspOffVtable = 0x0F0u;    // +240: u32 vtable ptr
constexpr uint32_t kEspOffId = 0x102u;        // +258: u8  eEspId (0..38)
constexpr uint32_t kEspOffEst = 0x110u;       // +272: u32 EST record ptr (752-byte record)
constexpr uint32_t kEspOffBlendId = 0x247u;   // +583: u8  blend mode (0=alpha 0x44, 1=additive 0x48, 7=dark 0x46)

// EST record (752-byte static effect record) field offsets, verified in sub_00300EC0 (0x00300FB8..0x00300FD0):
constexpr uint32_t kEstOffTexId = 0x12Eu;     // +302: u8  texture index inside EFF T32 table
constexpr uint32_t kEstOffTexType = 0x28Cu;   // +652: s16 eEffDataType (0 = EFF_CORE)

constexpr uint8_t kEspDistortionId = 18u;     // esp18 (sub_002F02B8): framebuffer-sampling heat-haze/shockwave

struct EspDrawInfo {
    uint8_t esp_id = 0u;
    uint8_t blend_id = 0u;
    bool has_est = false;
    int16_t tex_type = -1;
    uint8_t tex_id = 255u;
    uint32_t slot_index = 0u;
};

// Returns true for ESP sprite/billboard/ribbon classes whose tex_id selects a particle sprite from EFF_CORE.
// Explicitly excludes esp04 (3D rock/wood debris), esp06 (bloom), esp07 (screen flash/fade),
// esp20/esp25 (3D effect models), and esp24 (controller/spawner).
constexpr bool isSmokeCandidateClass(uint8_t esp_id) noexcept {
    switch (esp_id) {
        case 0u:   // esp00: standard billboard (sub_002FEC38)
        case 1u:   // esp01: double-pass billboard (sub_002E1730 -> sub_002E1A08)
        case 2u:   // esp02: bouncing billboard (sub_002E28D0 -> sub_002FEC38)
        case 9u:   // esp09: espStrip ribbon (sub_002EC398; alpha tex=132 smoke trails)
        case 21u:  // esp21: radial dust/smoke ring (sub_002F2A00 -> sub_002FEB18 -> sub_002FEC38)
        case 26u:  // esp26: ground-snapped dust billboard (sub_002F4BE0 -> sub_002FEB18 -> sub_002FEC38)
        case 29u:  // esp29: billboard subclass (sub_002FEB18 -> sub_002FEC38)
        case 33u:  // esp33: billboard subclass (sub_002FEB18 -> sub_002FEC38)
            return true;
        default:
            return false;
    }
}

// Verified EFF_CORE (tex_type == 0) smoke & dust textures decoded from etc/core.dat[4] EFF [0] TBL:
//   0, 1, 2, 5 : 256x256 PSMT8 animated smoke/dust cloud sheets
//   7          : 64x64 TIM2 fine dust specks
//   52         : 128x128 PSMT8 speckled dust/smoke cloud
//   132        : 64x64 TIM2 fluffy smoke puff (primary hit/suplex/ground dust texture)
constexpr bool isCoreSmokeTexture(uint8_t tex_id) noexcept {
    switch (tex_id) {
        case 0u:
        case 1u:
        case 2u:
        case 5u:
        case 7u:
        case 52u:
        case 132u:
            return true;
        default:
            return false;
    }
}

// Alpha-blended (0 = 0x44 normal alpha) and darkening (7 = 0x46 black/dark smoke) blend modes.
// Never matches additive (1 = 0x48), preserving hit flashes, fire, lightning, God Hand aura, and roulette glow.
constexpr bool isSmokeBlendMode(uint8_t blend_id) noexcept {
    return blend_id == 0u || blend_id == 7u;
}

constexpr bool isSmokeOrDustParticle(const EspDrawInfo& info) noexcept {
    if (!info.has_est) return false;
    if (!isSmokeCandidateClass(info.esp_id)) return false;
    if (info.tex_type != 0) return false;
    if (!isSmokeBlendMode(info.blend_id)) return false;
    return isCoreSmokeTexture(info.tex_id);
}

constexpr bool isAdditiveSmokeCloud(const EspDrawInfo& info) noexcept {
    if (!info.has_est) return false;
    if (!isSmokeCandidateClass(info.esp_id)) return false;
    if (info.tex_type != 0) return false;
    if (info.blend_id != 1u) return false;
    return isCoreSmokeTexture(info.tex_id);
}

// Pure decision predicate for TransEsp__Fv (0x002FB474).
constexpr bool shouldSkipEspDraw(uint32_t mode, const EspDrawInfo& info, uint32_t burst_count = 0u) noexcept {
    if (mode == 0u) return false; // Full (vanilla)

    // esp18 samples the live framebuffer (TEX0 = draw buffer), triggering a mid-frame render-pass break & copy.
    if (info.esp_id == kEspDistortionId) {
        return true;
    }

    // Demon Spawn (EST[58]) spawns dense additive flame/smoke clouds (120-250+ particles/frame) that bypass
    // non-additive smoke filtering. Only thin them during a large burst (>96 Reduced / >64 Off) so normal
    // torches/braziers, sky sun/lens-flare, and roulette firecrackers never flicker or disappear.
    const uint32_t add_limit = (mode >= 2u) ? 64u : 96u;
    if (isAdditiveSmokeCloud(info) && burst_count > add_limit) {
        if (mode >= 2u) {
            return (info.slot_index & 3u) != 0u; // Off: keep 25% of additive flame clouds during heavy bursts
        }
        return (info.slot_index & 1u) != 0u;     // Reduced: keep 50%
    }

    if (isSmokeOrDustParticle(info)) {
        if (mode >= 2u) {
            return true; // Off
        }
        // Mode 1 (Reduced): drop half of smoke/dust particles deterministically by pool slot (no flicker).
        return (info.slot_index & 1u) != 0u;
    }

    // Heavy particle-storm limiter (e.g. Demon Spawn EST[58] 33-emitter bursts): once a frame already
    // drew >128 (Reduced) or >80 (Off) billboard/ribbon particles, deterministically thin excess by 50%.
    if (isSmokeCandidateClass(info.esp_id)) {
        const uint32_t limit = (mode >= 2u) ? 80u : 128u;
        if (burst_count > limit && (info.slot_index & 1u) != 0u) {
            return true;
        }
    }

    return false;
}

} // namespace gh_smoke
