// Gameplay Camera & FOV, Enemy View cone scaling, Camera Fade cleanup, and Steady Idle Camera (SLUS_215.03),
// ported from God Hand: Rearmed's camera.cpp.
#include "camera_math.h"
#include "game_options.h"
#include "modern_controls.h"
#include "modern_controls_math.h"

#include "../fps60/fps60.h"
#include "../widescreen/hud_layout.h"
#include "app/app.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

uint32_t gh_camera_preset = 0u;   // 0=PS2, 1=Wider, 2=Widest, 3=Action, 4=Custom
float gh_camera_fov = 100.0f;     // 50..200 (%)
float gh_camera_fight_fov = 100.0f; // 50..200 (%)
float gh_camera_zoom_out = 0.0f;  // 0..100 (%)
float gh_camera_tilt = 0.0f;      // -15..30 (deg)
bool gh_steady_idle_cam = false;

void gh_camera_apply_preset(uint32_t idx) {
    if (idx < kGhCameraPresetCount) {
        const GhCameraPreset& p = kGhCameraPresets[idx];
        gh_camera_preset = idx;
        gh_camera_fov = p.fov;
        gh_camera_fight_fov = p.fight_fov;
        gh_camera_zoom_out = p.zoom_out;
        gh_camera_tilt = p.tilt;
    } else {
        gh_camera_preset = kGhCameraPresetCustom;
    }
}

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kPlayerObj = 0x7474A0u + 0x5F4u;
constexpr uint32_t kFrameCount = 0x7474A0u + 0x210u;
constexpr uint32_t kCameraPreset = 0x3BD540u;
constexpr uint32_t kCoreSave = 0x569B70u;
constexpr uint32_t kLevel1Threshold = 0x3BF160u;
constexpr uint32_t kShakeChannels[2] = {0x254u, 0x268u};

// Live runtime camera state updated on the EE thread.
float g_mul = 1.0f;
float g_camFov = 31.0f;
float g_eyeDistance = 4.0f;
float g_dolly = 1.0f;
float g_lastDistance = 4.0f;
uint32_t g_playerCamera = 0u;
float g_freePitch = 0.0f;
bool g_freeNow = false;
float g_freeYaw = 0.0f;

// Sync trackers so preset choices and manual sliders stay consistent across OPTIONS and ImGui/Android UI.
uint32_t g_lastPreset = 0u;
float g_lastFov = 100.0f;
float g_lastFightFov = 100.0f;
float g_lastZoomOut = 0.0f;
float g_lastTilt = 0.0f;
bool g_syncInit = false;

// Steady Idle Camera state.
bool g_holding = false;
float g_heldPos[3] = {};

// Camera fade cleanup state (prevents carried/thrown props from staying invisible after leaving fade range).
struct CameraFade {
    uint32_t frame = 0u;
    uint32_t vtable = 0u;
    uint32_t alphaBits = 0u;
};
std::unordered_map<uint32_t, CameraFade> g_cameraFade;

template <class T>
T rd(const uint8_t* rdram, uint32_t addr) {
    T v{};
    std::memcpy(&v, rdram + (addr & kRamMask), sizeof(v));
    return v;
}
template <class T>
void wr(uint8_t* rdram, uint32_t addr, T v) {
    std::memcpy(rdram + (addr & kRamMask), &v, sizeof(v));
}

float fpr(const ps2::CpuContext& ctx, int idx) { return std::bit_cast<float>(ctx.fpr[idx]); }
void setFpr(ps2::CpuContext& ctx, int idx, float v) { ctx.fpr[idx] = std::bit_cast<uint32_t>(v); }

uint32_t camAt(const ps2::CpuContext& ctx, uint32_t off) { return (ctx.gpr[17].u32[0] + off) & kRamMask; }

float fovFactor() { return std::clamp(gh_camera_fov, 50.0f, 200.0f) / 100.0f; }
float fightFactor() { return std::clamp(gh_camera_fight_fov, 50.0f, 200.0f) / 100.0f; }

float currentAspect() {
    if (hud::menuActive()) return kGhCamNativeAspect;
    const float a = app::OutputAspect();
    return a > 0.5f && a < 8.0f ? a : kGhCamNativeAspect;
}

void easeMultiplier(const uint8_t* rdram, const ps2::CpuContext& ctx, bool secondPath) {
    const int32_t preset = rd<int32_t>(rdram, camAt(ctx, 0x51Cu));
    const bool battle = preset > 0;
    const int32_t mode = rd<int32_t>(rdram, kCameraPreset);
    const bool closeUp = battle && (mode == 3 || mode == 4 || mode == 8 || mode == 9 || mode == 13);
    gh_modern_note_camera(rdram, battle, secondPath || closeUp);
    g_playerCamera = ctx.gpr[17].u32[0] & kRamMask;
    const float pull = gh_fps60_on() ? (1.0f - std::sqrt(0.9f)) : 0.1f;
    g_mul += ((battle ? fightFactor() : fovFactor()) - g_mul) * pull;
    g_camFov = rd<float>(rdram, camAt(ctx, 0x250u));
    const float dx = rd<float>(rdram, camAt(ctx, 0x210u)) - rd<float>(rdram, camAt(ctx, 0x200u));
    const float dz = rd<float>(rdram, camAt(ctx, 0x218u)) - rd<float>(rdram, camAt(ctx, 0x208u));
    const float floorDist = std::sqrt(dx * dx + dz * dz);
    if (floorDist > 0.1f && floorDist < 50.0f) g_eyeDistance = floorDist;
}

float orbitDistance(const uint8_t* rdram, const ps2::CpuContext& ctx) {
    const float distance = rd<float>(rdram, camAt(ctx, 0x420u));
    const float fov = rd<float>(rdram, camAt(ctx, 0x250u));
    const float dolly = gh_camera_compute_dolly(fov, g_mul, std::clamp(gh_camera_zoom_out, 0.0f, 100.0f));
    g_dolly = dolly;
    g_lastDistance = distance * dolly;
    return g_lastDistance;
}

float orbitPitch(const uint8_t* rdram, const ps2::CpuContext& ctx) {
    float pitch = rd<float>(rdram, camAt(ctx, 0x410u));
    pitch += gh_camera_compute_pitch_offset(g_mul, fovFactor(), std::clamp(gh_camera_tilt, -15.0f, 30.0f));
    constexpr float kClearance = 0.35f;
    const float lookHeight = rd<float>(rdram, camAt(ctx, 0x404u)) + rd<float>(rdram, camAt(ctx, 0x510u));
    const float lowest = std::asin(std::clamp((kClearance - lookHeight) / std::fmax(g_lastDistance, 0.5f), -1.0f, 1.0f));
    gh_modern_set_pitch_floor(lowest - pitch);
    return pitch + std::fmax(g_freePitch, std::fmin(lowest - pitch, 0.0f));
}

float facingYawFrom(const uint8_t* rdram, float ex, float ez) {
    const uint32_t gene = rd<uint32_t>(rdram, kPlayerObj) & 0x1FFFFFFFu;
    if (gene < 0x100000u || gene + 0x200u > kRamSize) return g_freeYaw;
    const uint32_t genePos = rd<uint32_t>(rdram, gene + 0xF0u) & 0x1FFFFFFFu;
    if (genePos < 0x100000u || genePos + 12u > kRamSize) return g_freeYaw;
    const float gx = rd<float>(rdram, genePos);
    const float gz = rd<float>(rdram, genePos + 8u);
    const uint32_t save = rd<uint32_t>(rdram, kCoreSave) & 0x1FFFFFFFu;
    const int32_t first = static_cast<int32_t>(rd<uint32_t>(rdram, kLevel1Threshold));
    int16_t points = 0x7FFF;
    if (save >= 0x100000u && save + 0x20u <= kRamSize) points = rd<int16_t>(rdram, save + 0x1Cu);
    const bool level1 = static_cast<int32_t>(points) < first;
    const float geneYaw = rd<float>(rdram, gene + 0x104u);
    return gh_modern_enemy_facing_yaw(ex, ez, gx, gz, geneYaw, g_freeYaw, level1);
}

float enemyFacingYaw(const uint8_t* rdram, uint32_t enemy, float geneYaw) {
    if (!g_freeNow) return geneYaw;
    const uint32_t phys = enemy & 0x1FFFFFFFu;
    if (phys < 0x100000u || phys + 0x100u > kRamSize) return g_freeYaw;
    const uint32_t pos = rd<uint32_t>(rdram, phys + 0xF0u) & 0x1FFFFFFFu;
    if (pos < 0x100000u || pos + 12u > kRamSize) return g_freeYaw;
    return facingYawFrom(rdram, rd<float>(rdram, pos), rd<float>(rdram, pos + 8u));
}

float enemyCone(const uint8_t* rdram, uint32_t enemy, float cone) {
    const uint32_t phys = enemy & kRamMask;
    if (phys < 0x100000u || phys >= kRamSize - 0x700u) return cone;
    const float rSq = rd<float>(rdram, phys + 0x618u);
    return gh_camera_scale_cone(cone, rSq, g_camFov, g_mul, g_dolly, g_eyeDistance, currentAspect());
}

uint32_t idlePlayer(const uint8_t* rdram) {
    if (!gh_steady_idle_cam) return 0u;
    const uint32_t player = rd<uint32_t>(rdram, kPlayerObj) & kRamMask;
    if (player < 0x100000u || player + 0x300u > kRamSize) return 0u;
    const uint8_t mode = rdram[player + 0x2F4u];
    const uint8_t phase = rdram[player + 0x2F5u];
    return (mode == 0u && (phase == 0u || phase == 10u)) ? player : 0u;
}

void cameraFadeSweep(uint8_t* rdram) {
    if (g_cameraFade.empty()) return;
    const uint32_t now = rd<uint32_t>(rdram, kFrameCount);
    for (auto it = g_cameraFade.begin(); it != g_cameraFade.end();) {
        const uint32_t obj = it->first;
        CameraFade& f = it->second;
        const uint32_t alpha = rd<uint32_t>(rdram, obj + 0x24Cu);
        const uint32_t vtable = rd<uint32_t>(rdram, obj + 0x214u);
        if (vtable != f.vtable || now - f.frame > 600u) {
            it = g_cameraFade.erase(it);
            continue;
        }
        if (now - f.frame < 2u) {
            f.alphaBits = alpha;
            ++it;
            continue;
        }
        if (alpha == f.alphaBits && alpha != 0x3F800000u) {
            wr<uint32_t>(rdram, obj + 0x24Cu, 0x3F800000u);
            wr<uint32_t>(rdram, obj + 0x250u, rd<uint32_t>(rdram, obj + 0x250u) & ~0x10u);
        }
        it = g_cameraFade.erase(it);
    }
}
}  // namespace

void gh_camera_frame() {
    if (!g_syncInit) {
        g_syncInit = true;
        if (gh_camera_preset < kGhCameraPresetCount) {
            // If loaded from settings with a non-custom preset and sliders still at defaults, apply preset.
            const uint32_t matched = gh_camera_match_preset(gh_camera_fov, gh_camera_fight_fov, gh_camera_zoom_out, gh_camera_tilt);
            if (matched != gh_camera_preset && gh_camera_fov == 100.0f && gh_camera_fight_fov == 100.0f &&
                gh_camera_zoom_out == 0.0f && gh_camera_tilt == 0.0f) {
                gh_camera_apply_preset(gh_camera_preset);
            } else {
                gh_camera_preset = matched;
            }
        }
        g_lastPreset = gh_camera_preset;
        g_lastFov = gh_camera_fov;
        g_lastFightFov = gh_camera_fight_fov;
        g_lastZoomOut = gh_camera_zoom_out;
        g_lastTilt = gh_camera_tilt;
        return;
    }

    const bool presetChanged = (gh_camera_preset != g_lastPreset);
    const bool slidersChanged = (std::fabs(gh_camera_fov - g_lastFov) > 1e-4f ||
                                 std::fabs(gh_camera_fight_fov - g_lastFightFov) > 1e-4f ||
                                 std::fabs(gh_camera_zoom_out - g_lastZoomOut) > 1e-4f ||
                                 std::fabs(gh_camera_tilt - g_lastTilt) > 1e-4f);
    if (presetChanged && !slidersChanged && gh_camera_preset < kGhCameraPresetCount) {
        gh_camera_apply_preset(gh_camera_preset);
    } else if (slidersChanged) {
        gh_camera_preset = gh_camera_match_preset(gh_camera_fov, gh_camera_fight_fov, gh_camera_zoom_out, gh_camera_tilt);
    }
    g_lastPreset = gh_camera_preset;
    g_lastFov = gh_camera_fov;
    g_lastFightFov = gh_camera_fight_fov;
    g_lastZoomOut = gh_camera_zoom_out;
    g_lastTilt = gh_camera_tilt;
}

// 0x0013A6E4: swc1 $f1, 0x250(s1) ($f1 = fov * 0.9 + $f20 * 0.1)
EE_MID_HOOK_BOOL(gh_fov_ease_a) {
    easeMultiplier(ctx.rdram, ctx, false);
    if (!gh_fps60_on()) {
        wr<float>(ctx.rdram, camAt(ctx, 0x250u), fpr(ctx, 1) + 0.1f * (g_mul - 1.0f) * fpr(ctx, 20));
    } else {
        const float keep = std::sqrt(0.9f);
        const float cur = rd<float>(ctx.rdram, camAt(ctx, 0x250u));
        wr<float>(ctx.rdram, camAt(ctx, 0x250u), cur * keep + (1.0f - keep) * g_mul * fpr(ctx, 20));
    }
    return true;
}

// 0x0013B368: swc1 $f0, 0x250(s1) ($f0 = fov * 0.9 + $f3 * 0.1)
EE_MID_HOOK_BOOL(gh_fov_ease_b) {
    easeMultiplier(ctx.rdram, ctx, true);
    wr<float>(ctx.rdram, camAt(ctx, 0x250u), fpr(ctx, 0) + 0.1f * (g_mul - 1.0f) * fpr(ctx, 3));
    return true;
}

// 0x0013BBB8: swc1 $f0, 0x250(s1) ($f0 = 31.0, cPlCamera::setCamUpdate)
EE_MID_HOOK_BOOL(gh_fov_reset) {
    g_mul = fovFactor();
    gh_modern_reset_camera();
    wr<float>(ctx.rdram, camAt(ctx, 0x250u), fpr(ctx, 0) * g_mul);
    return true;
}

// 0x0013A2B8: lwc1 $f2, 0x414(s1) — Free Camera yaw offset from Gene's facing ($f1 = Gene's yaw).
EE_MID_HOOK_BOOL(gh_cam_yaw) {
    static auto s_last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float>(now - s_last).count();
    s_last = now;
    const float offset = rd<float>(ctx.rdram, camAt(ctx, 0x414u));
    const float geneYaw = fpr(ctx, 1);
    const GhFreeCamera free = gh_modern_update_camera(ctx.rdram, geneYaw + offset, geneYaw, dt);
    g_freePitch = free.free ? free.pitch : 0.0f;
    g_freeNow = free.free;
    g_freeYaw = free.yaw;
    if (!free.free) {
        setFpr(ctx, 2, offset);
        return true;
    }
    setFpr(ctx, 2, gh_modern_wrap_angle(free.yaw - geneYaw));
    return true;
}

// 0x00143F58: func_00143D20 (lqc2 $vf4, 128(sp)) — orient minimap radar to free camera yaw.
EE_MID_HOOK(gh_radar_yaw) {
    if (!g_freeNow) return;
    wr<float>(ctx.rdram, ctx.gpr[29].u32[0] + 128u + 4u, g_freeYaw);
}

// 0x0013A2A8 / 0x0013BACC: lwc1 $f4, 0x410(s1)
EE_MID_HOOK_BOOL(gh_cam_pitch_f4) {
    setFpr(ctx, 4, orbitPitch(ctx.rdram, ctx));
    return true;
}

// 0x0013B12C: lwc1 $f0, 0x410(s1)
EE_MID_HOOK_BOOL(gh_cam_pitch_f0) {
    setFpr(ctx, 0, orbitPitch(ctx.rdram, ctx));
    return true;
}

// 0x0013A2F4 / 0x0013B15C / 0x0013BB18: lwc1 $f0, 0x420(s1)
EE_MID_HOOK_BOOL(gh_cam_distance) {
    setFpr(ctx, 0, orbitDistance(ctx.rdram, ctx));
    return true;
}

// 0x002A87E8: map object camera fade entry (a0 = object).
EE_MID_HOOK(gh_cam_fade_called) {
    const uint32_t obj = ctx.gpr[4].u32[0] & kRamMask;
    if (obj < 0x100000u || obj >= kRamSize - 0x600u) return;
    CameraFade& f = g_cameraFade[obj];
    f.frame = rd<uint32_t>(ctx.rdram, kFrameCount);
    f.vtable = rd<uint32_t>(ctx.rdram, obj + 0x214u);
}

// 0x001388F0: cCamera::update after MtxMultiply — sweeps stale camera fades once per camera update.
EE_MID_HOOK(gh_cam_matrix) {
    cameraFadeSweep(ctx.rdram);
}

// Enemy View facing-cone & free-camera facing hooks.
EE_MID_HOOK(gh_em_wedge) { setFpr(ctx, 0, enemyCone(ctx.rdram, ctx.gpr[18].u32[0], fpr(ctx, 0))); }
EE_MID_HOOK(gh_em_hold_f1) { setFpr(ctx, 1, enemyCone(ctx.rdram, ctx.gpr[18].u32[0], fpr(ctx, 1))); }
EE_MID_HOOK(gh_em_hold_f0) { setFpr(ctx, 0, enemyCone(ctx.rdram, ctx.gpr[18].u32[0], fpr(ctx, 0))); }
EE_MID_HOOK(gh_em_lunge) { setFpr(ctx, 1, enemyCone(ctx.rdram, ctx.gpr[18].u32[0], fpr(ctx, 1))); }
EE_MID_HOOK(gh_em_facing) { setFpr(ctx, 12, enemyFacingYaw(ctx.rdram, ctx.gpr[18].u32[0], fpr(ctx, 12))); }
EE_MID_HOOK(gh_em_facing_s1) { setFpr(ctx, 12, enemyFacingYaw(ctx.rdram, ctx.gpr[17].u32[0], fpr(ctx, 12))); }
EE_MID_HOOK(gh_em_facing_sp) {
    if (!g_freeNow) return;
    const uint32_t sp = ctx.gpr[29].u32[0] & 0x1FFFFFFFu;
    if (sp < 0x100000u || sp + 12u > kRamSize) return;
    setFpr(ctx, 12, facingYawFrom(ctx.rdram, rd<float>(ctx.rdram, sp), rd<float>(ctx.rdram, sp + 8u)));
}
EE_MID_HOOK(gh_em_spot) {
    if (!g_freeNow) return;
    const uint32_t spot = ctx.gpr[20].u32[0] & 0x1FFFFFFFu;
    const uint32_t gene = rd<uint32_t>(ctx.rdram, kPlayerObj) & 0x1FFFFFFFu;
    if (gene < 0x100000u || gene + 0x110u > kRamSize || spot < 0x100000u || spot + 12u > kRamSize) return;
    float outX = 0.0f, outZ = 0.0f;
    gh_modern_turn_enemy_spot(rd<float>(ctx.rdram, spot), rd<float>(ctx.rdram, spot + 8u),
                              rd<float>(ctx.rdram, gene + 0xB0u), rd<float>(ctx.rdram, gene + 0xB8u),
                              rd<float>(ctx.rdram, gene + 0x104u), g_freeYaw, outX, outZ);
    wr<float>(ctx.rdram, spot, outX);
    wr<float>(ctx.rdram, spot + 8u, outZ);
}

// Steady Idle Camera: cPlCamera::update (0x00139FA8) holds Gene's idle stomp position for the camera update.
EE_FUNC(sub_00139FA8) {
    const uint32_t player = idlePlayer(ctx.rdram);
    uint32_t pos = 0u;
    if (player) {
        pos = rd<uint32_t>(ctx.rdram, player + 0xF0u) & kRamMask;
        if (pos < 0x100000u || pos + 12u > kRamSize) pos = 0u;
    }
    if (!pos) {
        g_holding = false;
        __imp__sub_00139FA8(ctx);
        return;
    }
    float now[3];
    std::memcpy(now, ctx.rdram + pos, sizeof(now));
    const float dx = now[0] - g_heldPos[0];
    const float dz = now[2] - g_heldPos[2];
    if (!g_holding || dx * dx + dz * dz > 0.25f) {
        std::memcpy(g_heldPos, now, sizeof(now));
        g_holding = true;
    }
    std::memcpy(ctx.rdram + pos, g_heldPos, sizeof(g_heldPos));
    __imp__sub_00139FA8(ctx);
    std::memcpy(ctx.rdram + pos, now, sizeof(now));
}

// Steady Idle Camera: cCamera::update (0x00138740) suppresses player-camera shake while Gene stands idle.
EE_FUNC(sub_00138740) {
    const uint32_t camera = ctx.gpr[4].u32[0] & kRamMask;
    const bool still = camera != 0u && camera == g_playerCamera && camera + 0x280u <= kRamSize &&
                       idlePlayer(ctx.rdram) != 0u;
    float amp[2] = {};
    if (still) {
        for (int i = 0; i < 2; ++i) {
            amp[i] = rd<float>(ctx.rdram, camera + kShakeChannels[i]);
            wr<float>(ctx.rdram, camera + kShakeChannels[i], 0.0f);
        }
    }
    __imp__sub_00138740(ctx);
    if (still) {
        for (int i = 0; i < 2; ++i) wr<float>(ctx.rdram, camera + kShakeChannels[i], amp[i]);
    }
}
