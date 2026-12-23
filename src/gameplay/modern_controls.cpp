// Modern Controls (Classic Brawler / Modern Rambler / Strafing Tiger) & Free Camera (SLUS_215.03),
// ported from God Hand: Rearmed's modern_controls.cpp onto our own SDK (active-LOW input::Pad).
#include "modern_controls.h"

#include "game_options.h"
#include "modern_controls_math.h"
#include "strafing_tiger.h"

#include "core/input.h"
#include "core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

uint32_t gh_control_style = 0u;     // 0 = Classic Brawler, 1 = Modern Rambler, 2 = Strafing Tiger
uint32_t gh_control_switching = 1u; // 0 = Toggle (R3), 1 = Hold to Brawl (L1), 2 = Hold to Cam (L1)
bool gh_modern_auto = true;
bool gh_cam_invert_x = false;
bool gh_cam_invert_y = false;
float gh_cam_yaw_speed = 200.0f;
float gh_cam_pitch_speed = 80.0f;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kPlayerPointer = 0x7474A0u + 0x5F4u;
constexpr uint32_t kControlWord = 0x747A78u;
constexpr uint32_t kControlsOffBits = 0xC2000000u;
constexpr uint32_t kJukeboxFlag = 0x7474B0u;
constexpr uint32_t kEnemyList = 0x5864F0u + 0x500u;

constexpr int64_t kNoCameraMs = 150;
constexpr int64_t kTigerBridgeMs = 120;
constexpr float kTigerBridgeFrom = 45.0f * kGhModDegToRad;
constexpr int64_t kQuickTurnFollowMs = 650;
constexpr float kFightRange = 3.0f;
constexpr int64_t kFightLingerMs = 1500;
constexpr float kTurnRate = 900.0f * kGhModDegToRad;
constexpr float kSprintTurnRate = 2.88f * 30.0f * kGhModDegToRad;

// Cross-thread state between pad filter (host/UI thread) and camera hooks (EE thread).
std::atomic<bool> g_battleCamera{false};
std::atomic<bool> g_gameCamera{false};
std::atomic<int64_t> g_lastCameraMs{0};
std::atomic<bool> g_free{false};
std::atomic<float> g_cameraYaw{0.0f};
std::atomic<float> g_geneYaw{0.0f};

std::atomic<bool> g_classicChoice{false};
std::atomic<bool> g_classicByAuto{false};
std::atomic<bool> g_holdL1{false};
std::atomic<float> g_stickX{0.0f};
std::atomic<float> g_stickY{0.0f};
std::atomic<bool> g_moving{false};
std::atomic<bool> g_sprinting{false};
std::atomic<float> g_sprintTurn{0.0f};
std::atomic<bool> g_controlsOff{false};
std::atomic<float> g_moveYaw{0.0f};
std::atomic<uint32_t> g_recenter{0u};
std::atomic<float> g_pitchFloor{-1.2f};
std::atomic<int64_t> g_lastNearMs{-100000};

// Pad-filter thread state.
GhModernSwitchState g_sw;
int64_t g_tigerMs = -100000;
float g_tigerRelative = 0.0f;
float g_tigerMag = 0.0f;
uint8_t g_tigerY = 0x80u;
uint16_t g_attackWas = 0u;
int64_t g_attackUntilMs = -100000;
bool g_attackBack = false;

// Camera (EE thread) state.
float g_yaw = 0.0f;
float g_pitch = 0.0f;
bool g_tracking = true;
bool g_following = false;
int64_t g_followUntilMs = 0;
uint32_t g_recenterSeen = 0u;

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

uint32_t ram32(const uint8_t* rdram, uint32_t addr) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (addr & kRamMask), sizeof(v));
    return v;
}

float ramF(const uint8_t* rdram, uint32_t addr) {
    float v = 0.0f;
    std::memcpy(&v, rdram + (addr & kRamMask), sizeof(v));
    return v;
}

bool validPtr(uint32_t p) {
    p &= 0x1FFFFFFFu;
    return p >= 0x100000u && p + 0x10u <= kRamSize;
}

bool modernOn() { return gh_control_style >= 1u; }
bool tigerOn() { return gh_control_style == 2u; }
uint32_t switchingMode() { return std::min(gh_control_switching, 2u); }
bool holdOn() { return modernOn() && switchingMode() >= 1u; }
bool holdCamOn() { return modernOn() && switchingMode() == 2u; }
bool autoOn() { return gh_modern_auto && !holdCamOn(); }

bool gameHasCamera() {
    return g_gameCamera.load(std::memory_order_relaxed) ||
           (nowMs() - g_lastCameraMs.load(std::memory_order_relaxed) > kNoCameraMs);
}

bool classicByChoice() {
    return g_classicChoice.load(std::memory_order_relaxed) ||
           (holdOn() && g_holdL1.load(std::memory_order_relaxed));
}

bool backPedals(const uint8_t* rdram, uint32_t player) {
    return rdram[(player + 0x2F4u) & kRamMask] == 0u && rdram[(player + 0x2F5u) & kRamMask] == 3u;
}

bool geneMoves(const uint8_t* rdram, uint32_t player) {
    const uint8_t major = rdram[(player + 0x2F4u) & kRamMask];
    const uint8_t sub = rdram[(player + 0x2F5u) & kRamMask];
    return major == 0u && (sub == 0u || sub == 1u || sub == 2u || sub == 10u);
}

bool rouletteUp(const uint8_t* rdram) {
    const uint32_t gene = ram32(rdram, kPlayerPointer) & 0x1FFFFFFFu;
    return gene >= 0x100000u && gene + 0x300u <= kRamSize &&
           rdram[gene + 0x2F4u] == 0u && rdram[gene + 0x2F5u] == 0x2Bu;
}

float nearestEnemy(const uint8_t* rdram) {
    const uint32_t player = ram32(rdram, kPlayerPointer) & 0x1FFFFFFFu;
    if (!validPtr(player)) return 1e9f;
    const uint32_t at = ram32(rdram, player + 0xF0u) & 0x1FFFFFFFu;
    if (!validPtr(at)) return 1e9f;
    const float px = ramF(rdram, at);
    const float pz = ramF(rdram, at + 8u);
    float best = 1e18f;
    uint32_t slot = ram32(rdram, kEnemyList) & 0x1FFFFFFFu;
    for (int guard = 0; guard < 64 && validPtr(slot); ++guard) {
        const uint32_t em = ram32(rdram, slot + 8u) & 0x1FFFFFFFu;
        slot = ram32(rdram, slot + 4u) & 0x1FFFFFFFu;
        if (em < 0x100000u || em + 0x600u > kRamSize) continue;
        uint16_t kind = 0u;
        int16_t hp = 0;
        std::memcpy(&kind, rdram + em + 0x2FEu, sizeof(kind));
        std::memcpy(&hp, rdram + em + 0x54Au, sizeof(hp));
        const int32_t flags = static_cast<int32_t>(ram32(rdram, em + 0x250u));
        if (kind < 0x200u || kind >= 0x280u || hp <= 0 || flags < 0) continue;
        const uint32_t pos = ram32(rdram, em + 0xF0u) & 0x1FFFFFFFu;
        if (!validPtr(pos)) continue;
        const float dx = ramF(rdram, pos) - px;
        const float dz = ramF(rdram, pos + 8u) - pz;
        best = std::fmin(best, dx * dx + dz * dz);
    }
    return best < 1e17f ? std::sqrt(best) : 1e9f;
}

bool btnPressed(uint16_t buttons, uint16_t bit) { return (buttons & bit) == 0u; }
}  // namespace

void gh_modern_init() {
    LOGR("controls: style=%u switching=%u auto=%d invertX=%d invertY=%d",
         gh_control_style, gh_control_switching, gh_modern_auto ? 1 : 0,
         gh_cam_invert_x ? 1 : 0, gh_cam_invert_y ? 1 : 0);
}

void gh_modern_pad_filter(input::Pad& p) {
    gh_strafing_tiger_clear_slide();
    gh_strafing_tiger_set_enabled(tigerOn());
    if (!modernOn()) {
        g_classicChoice.store(false, std::memory_order_relaxed);
        g_classicByAuto.store(false, std::memory_order_relaxed);
        g_holdL1.store(false, std::memory_order_relaxed);
        g_sw.classicChoice = false;
        g_sw.classicByAuto = false;
        g_sw.holdL1Brawl = false;
        g_stickX.store(0.0f, std::memory_order_relaxed);
        g_stickY.store(0.0f, std::memory_order_relaxed);
        g_moving.store(false, std::memory_order_relaxed);
        return;
    }

    // If Auto Brawl was turned off after auto-entering brawl mode, release the auto-entered state immediately.
    if (!autoOn() && g_classicByAuto.load(std::memory_order_relaxed)) {
        g_classicByAuto.store(false, std::memory_order_relaxed);
        g_classicChoice.store(false, std::memory_order_relaxed);
    }

    // Pull latest Auto Brawl state from EE thread into switch machine.
    g_sw.classicChoice = g_classicChoice.load(std::memory_order_relaxed);
    g_sw.classicByAuto = g_classicByAuto.load(std::memory_order_relaxed);

    const bool r3 = btnPressed(p.buttons, input::ds2::kR3);
    const bool l1 = btnPressed(p.buttons, input::ds2::kL1);
    // In Modern/Tiger, R3 is reserved for mode switching and never reaches the game's cancel check.
    p.buttons |= input::ds2::kR3;

    const float rx = (static_cast<float>(p.rx) - 128.0f) / 127.0f;
    const float ry = (static_cast<float>(p.ry) - 128.0f) / 127.0f;
    const uint32_t swMode = switchingMode();

    if (gameHasCamera()) {
        g_sw.resetForGameCamera(swMode, l1, r3);
        g_holdL1.store(g_sw.holdL1Brawl, std::memory_order_relaxed);
        g_stickX.store(0.0f, std::memory_order_relaxed);
        g_stickY.store(0.0f, std::memory_order_relaxed);
        return;
    }

    bool l1ForGame = l1;
    bool recenter = false;
    g_sw.step(swMode, nowMs(), l1, r3, std::fmax(std::fabs(rx), std::fabs(ry)), l1ForGame, recenter);
    g_classicChoice.store(g_sw.classicChoice, std::memory_order_relaxed);
    g_classicByAuto.store(g_sw.classicByAuto, std::memory_order_relaxed);
    g_holdL1.store(g_sw.holdL1Brawl, std::memory_order_relaxed);
    if (recenter) g_recenter.fetch_add(1u, std::memory_order_relaxed);

    if (swMode >= 1u) {
        if (l1ForGame)
            p.buttons &= static_cast<uint16_t>(~input::ds2::kL1);
        else
            p.buttons |= input::ds2::kL1;
    }

    if (g_sw.brawlActive(swMode) || !g_free.load(std::memory_order_relaxed)) {
        g_stickX.store(0.0f, std::memory_order_relaxed);
        g_stickY.store(0.0f, std::memory_order_relaxed);
        g_moving.store(false, std::memory_order_relaxed);
        if (!g_sw.brawlActive(swMode)) {
            // Easing out of a quick turn: keep right stick centered so camera input doesn't fire a dodge.
            p.rx = 0x80u;
            p.ry = 0x80u;
        }
        return;
    }

    // Free camera owns the right stick; the game sees it centered (no dodges).
    g_stickX.store(gh_modern_stick_axis(p.rx), std::memory_order_relaxed);
    g_stickY.store(gh_modern_stick_axis(p.ry), std::memory_order_relaxed);
    p.rx = 0x80u;
    p.ry = 0x80u;

    if (g_controlsOff.load(std::memory_order_relaxed)) {
        g_moving.store(false, std::memory_order_relaxed);
        return;
    }

    const float lx = (static_cast<float>(p.lx) - 128.0f) / 127.0f;
    const float ly = (static_cast<float>(p.ly) - 128.0f) / 127.0f;
    const float mag = std::fmin(std::sqrt(lx * lx + ly * ly), 1.0f);

    // Track attack button presses (active-LOW inverted) every sample for Strafing Tiger's back attacks.
    constexpr uint16_t kAttacks =
        input::ds2::kSquare | input::ds2::kTriangle | input::ds2::kCircle | input::ds2::kCross;
    const uint16_t heldAttacks = static_cast<uint16_t>(~p.buttons) & kAttacks;
    const uint16_t attackDown = static_cast<uint16_t>(heldAttacks & ~g_attackWas);
    g_attackWas = heldAttacks;

    const int64_t now = nowMs();
    if (mag < kGhModStickDeadzone) {
        if (gh_strafing_tiger_enabled() && now - g_tigerMs < kTigerBridgeMs) {
            gh_strafing_tiger_set_slide(g_tigerRelative, 0.0f);
            g_moving.store(true, std::memory_order_relaxed);
            g_sprintTurn.store(0.0f, std::memory_order_relaxed);
            p.lx = 0x80u;
            p.ly = g_tigerY;
            return;
        }
        g_moving.store(false, std::memory_order_relaxed);
        return;
    }

    const float camYaw = g_cameraYaw.load(std::memory_order_relaxed);
    const float geneYaw = g_geneYaw.load(std::memory_order_relaxed);
    const float stick = std::atan2(lx, -ly);
    const float desired = gh_modern_wrap_angle(camYaw - stick);
    const bool bridging = gh_strafing_tiger_enabled() && now - g_tigerMs < kTigerBridgeMs && mag < g_tigerMag;
    if (!bridging) g_tigerMs = -100000;

    if (gh_strafing_tiger_enabled()) {
        const float relative = gh_modern_wrap_angle(desired - geneYaw);
        g_moveYaw.store(camYaw, std::memory_order_relaxed);
        g_moving.store(true, std::memory_order_relaxed);
        const bool sprinting = g_sprinting.load(std::memory_order_relaxed);
        const float offset = (bridging && !sprinting ? g_tigerMag : mag) * 127.0f;
        gh_strafing_tiger_set_run_stick(offset >= 100.0f);
        const bool back = gh_strafing_tiger_back_pedal(stick, sprinting);
        constexpr float kTurnDeg = 45.0f;
        const float most = sprinting ? kTurnDeg * kGhModDegToRad : 0.0f;
        if (!sprinting)
            gh_strafing_tiger_set_slide(relative, gh_modern_wrap_angle(relative + stick));
        else
            gh_strafing_tiger_set_slide(std::clamp(relative, -most, most), 0.0f);

        const float off = std::fabs(relative) - std::fmax(30.0f * kGhModDegToRad, most);
        const float turn = std::clamp(off * 0.4f / (2.88f * kGhModDegToRad), 0.0f, 1.0f);
        g_sprintTurn.store(sprinting ? (relative > 0.0f ? -turn : turn) : 0.0f, std::memory_order_relaxed);

        if (attackDown && !sprinting) {
            constexpr float kBackAttackRad = 112.5f * kGhModDegToRad;
            g_attackUntilMs = now + 150;
            g_attackBack = std::fabs(stick) > kBackAttackRad;
        }
        const bool seenBack = !sprinting && now < g_attackUntilMs ? g_attackBack : back;
        auto stickY = [&](bool down) {
            return static_cast<uint8_t>(std::lround(std::clamp(down ? 128.0f + offset : 128.0f - offset, 0.0f, 255.0f)));
        };
        p.lx = 0x80u;
        p.ly = stickY(seenBack);
        if (!sprinting && !back && !bridging && std::fabs(relative) > kTigerBridgeFrom) {
            g_tigerMs = now;
            g_tigerRelative = relative;
            g_tigerY = stickY(false);
            g_tigerMag = mag;
        }
        return;
    }

    uint8_t outLx = 0x80u, outLy = 0x80u;
    float outDesired = 0.0f;
    if (gh_modern_camera_relative_stick(p.lx, p.ly, camYaw, geneYaw, outLx, outLy, outDesired)) {
        g_moveYaw.store(outDesired, std::memory_order_relaxed);
        g_moving.store(true, std::memory_order_relaxed);
        p.lx = outLx;
        p.ly = outLy;
    }
}

void gh_modern_note_camera(const uint8_t* rdram, bool battle, bool gameCamera) {
    const int64_t now = nowMs();
    g_battleCamera.store(battle, std::memory_order_relaxed);
    const bool jukeboxOpen = ram32(rdram, kJukeboxFlag) != 0u;
    g_gameCamera.store(gameCamera || jukeboxOpen || rouletteUp(rdram), std::memory_order_relaxed);
    g_controlsOff.store((ram32(rdram, kControlWord) & kControlsOffBits) != 0u, std::memory_order_relaxed);
    g_lastCameraMs.store(now, std::memory_order_relaxed);

    // If Auto Brawl was turned off after auto-entering brawl mode, release on EE thread too.
    if (!autoOn() && g_classicByAuto.load(std::memory_order_relaxed)) {
        g_classicChoice.store(false, std::memory_order_relaxed);
        g_classicByAuto.store(false, std::memory_order_relaxed);
    }

    // Hold to Brawl + Auto Brawl: exits brawl automatically once battle camera is off
    // and no live enemy has been within 3 m for 1.5 s.
    if (holdOn() && !holdCamOn() && g_classicByAuto.load(std::memory_order_relaxed)) {
        if (nearestEnemy(rdram) <= kFightRange) g_lastNearMs.store(now, std::memory_order_relaxed);
        if (!battle && now - g_lastNearMs.load(std::memory_order_relaxed) > kFightLingerMs) {
            g_classicChoice.store(false, std::memory_order_relaxed);
            g_classicByAuto.store(false, std::memory_order_relaxed);
        }
    }
}

GhFreeCamera gh_modern_update_camera(uint8_t* rdram, float gameYaw, float geneYaw, float dt) {
    GhFreeCamera out;
    g_geneYaw.store(geneYaw, std::memory_order_relaxed);
    if (!modernOn()) {
        g_tracking = true;
        g_free.store(false, std::memory_order_relaxed);
        return out;
    }
    dt = std::clamp(dt, 0.0f, 0.1f);
    const int64_t now = nowMs();
    const uint32_t recenter = g_recenter.load(std::memory_order_relaxed);
    if (recenter != g_recenterSeen) {
        g_recenterSeen = recenter;
        g_following = true;
        g_followUntilMs = now + kQuickTurnFollowMs;
    }

    const bool original = gameHasCamera() || classicByChoice();
    if (g_tracking && !original && !g_following) {
        g_yaw = gameYaw;
        g_pitch = 0.0f;
        g_tracking = false;
    }
    if (original || g_following) {
        const float ease = 1.0f - std::exp(-dt * (g_following ? 12.0f : 9.1f));
        g_yaw = gh_modern_wrap_angle(g_yaw + gh_modern_wrap_angle(gameYaw - g_yaw) * ease);
        g_pitch += (0.0f - g_pitch) * ease;
        const bool there = std::fabs(gh_modern_wrap_angle(gameYaw - g_yaw)) < 0.01f && std::fabs(g_pitch) < 0.005f;
        if (there && now >= g_followUntilMs) {
            g_following = false;
            if (original) g_tracking = true;
        }
        g_free.store(false, std::memory_order_relaxed);
        if (g_tracking) return out;
    } else {
        const float x = g_stickX.load(std::memory_order_relaxed) * (gh_cam_invert_x ? -1.0f : 1.0f);
        const float y = g_stickY.load(std::memory_order_relaxed) * (gh_cam_invert_y ? -1.0f : 1.0f);
        const float yawSpeed = std::clamp(gh_cam_yaw_speed, 40.0f, 400.0f);
        const float pitchSpeed = std::clamp(gh_cam_pitch_speed, 20.0f, 250.0f);
        float yawStep = x * yawSpeed * kGhModDegToRad * dt;
        float pitchStep = y * pitchSpeed * kGhModDegToRad * dt;

        if (gh_strafing_tiger_enabled()) {
            const uint32_t gene = ram32(rdram, kPlayerPointer) & 0x1FFFFFFFu;
            const bool sprinting = g_sprinting.load(std::memory_order_relaxed);
            if (validPtr(gene) && !geneMoves(rdram, gene) && !backPedals(rdram, gene) && !sprinting) {
                yawStep = 0.0f;
                pitchStep = 0.0f;
            }
            if (sprinting && validPtr(gene) && rdram[(gene + 0x2F5u) & kRamMask] == 2u)
                yawStep += g_sprintTurn.load(std::memory_order_relaxed) * kSprintTurnRate * dt;
        }

        g_yaw = gh_modern_wrap_angle(g_yaw - yawStep);
        const float floor = std::clamp(g_pitchFloor.load(std::memory_order_relaxed), kGhModPitchMin, 0.0f);
        g_pitch = std::clamp(g_pitch + pitchStep, floor, kGhModPitchMax);
        g_free.store(true, std::memory_order_relaxed);

        const uint32_t player = ram32(rdram, kPlayerPointer) & 0x1FFFFFFFu;
        const bool tiger = gh_strafing_tiger_enabled();
        const bool dashing = validPtr(player) && rdram[(player + 0x2F4u) & kRamMask] == 0u &&
                             rdram[(player + 0x2F5u) & kRamMask] == 6u;
        if (validPtr(player)) {
            const uint8_t sub = rdram[(player + 0x2F5u) & kRamMask];
            const bool sprint = tiger && rdram[(player + 0x2F4u) & kRamMask] == 0u &&
                                (sub == 6u || (sub == 2u && g_sprinting.load(std::memory_order_relaxed)));
            g_sprinting.store(sprint, std::memory_order_relaxed);
            gh_strafing_tiger_set_sprint(sprint);
        }
        if ((tiger || g_moving.load(std::memory_order_relaxed)) && validPtr(player) &&
            (geneMoves(rdram, player) || (tiger && (backPedals(rdram, player) || dashing)))) {
            const float target = tiger ? g_yaw : g_moveYaw.load(std::memory_order_relaxed);
            const float step = std::clamp(gh_modern_wrap_angle(target - geneYaw), -kTurnRate * dt, kTurnRate * dt);
            const float turned = gh_modern_wrap_angle(geneYaw + step);
            std::memcpy(rdram + ((player + 0x104u) & kRamMask), &turned, sizeof(turned));
            g_geneYaw.store(turned, std::memory_order_relaxed);
        }
    }

    g_cameraYaw.store(g_yaw, std::memory_order_relaxed);
    out.free = true;
    out.yaw = g_yaw;
    out.pitch = g_pitch;
    return out;
}

void gh_modern_set_pitch_floor(float floor) {
    g_pitchFloor.store(floor, std::memory_order_relaxed);
}

void gh_modern_reset_camera() {
    g_tracking = true;
    g_following = false;
}

void gh_modern_note_contact() {
    g_lastNearMs.store(nowMs(), std::memory_order_relaxed);
    if (autoOn() && modernOn() && !g_classicChoice.load(std::memory_order_relaxed)) {
        g_classicChoice.store(true, std::memory_order_relaxed);
        g_classicByAuto.store(true, std::memory_order_relaxed);
    }
}

bool gh_modern_free_camera_now() {
    return modernOn() && !gameHasCamera() && !classicByChoice();
}
