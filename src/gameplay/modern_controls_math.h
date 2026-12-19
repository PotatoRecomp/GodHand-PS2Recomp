#pragma once

// Pure Modern Controls, Free Camera, and Enemy-View math (SLUS_215.03),
// ported from God Hand: Rearmed's modern_controls.cpp & enemy_view.h.
// Coordinate system: PS2 Y-up, world yaw in radians where (sin(yaw), cos(yaw)) is forward,
// right-stick right decreases yaw, stick bytes centered at 0x80 (0..255).
#include <algorithm>
#include <cmath>
#include <cstdint>

inline constexpr float kGhModPi = 3.14159265f;
inline constexpr float kGhModDegToRad = kGhModPi / 180.0f;
inline constexpr float kGhModStickDeadzone = 0.18f;
inline constexpr float kGhModSwitchMaxStick = 0.50f;
inline constexpr float kGhModPitchMin = -1.2f;
inline constexpr float kGhModPitchMax = 0.9f;
inline constexpr int64_t kGhModDoubleTapMs = 300;
inline constexpr int64_t kGhModQuickTurnMs = 90;
inline constexpr int64_t kGhModTapMs = 200;

inline float gh_modern_wrap_angle(float angle) {
    while (angle > kGhModPi) angle -= 2.0f * kGhModPi;
    while (angle < -kGhModPi) angle += 2.0f * kGhModPi;
    return angle;
}

inline float gh_modern_stick_axis(uint8_t value, float deadzone = kGhModStickDeadzone) {
    float axis = (static_cast<float>(value) - 128.0f) / 127.0f;
    axis = std::clamp(axis, -1.0f, 1.0f);
    const float mag = std::fabs(axis);
    if (mag < deadzone) return 0.0f;
    return std::copysign((mag - deadzone) / (1.0f - deadzone), axis);
}

inline uint8_t gh_modern_axis_byte(float value) {
    return static_cast<uint8_t>(std::lround(std::clamp(128.0f + value * 127.0f, 0.0f, 255.0f)));
}

// Converts camera-relative left-stick input (lx, ly in [-1, 1], ly < 0 = up) into the
// Gene-relative stick bytes expected by the original tank movement code.
// Returns false if stick magnitude is inside deadzone.
inline bool gh_modern_camera_relative_stick(uint8_t rawLx, uint8_t rawLy, float camYaw, float geneYaw,
                                            uint8_t& outLx, uint8_t& outLy, float& outDesiredYaw,
                                            float deadzone = kGhModStickDeadzone) {
    const float lx = (static_cast<float>(rawLx) - 128.0f) / 127.0f;
    const float ly = (static_cast<float>(rawLy) - 128.0f) / 127.0f;
    const float mag = std::fmin(std::sqrt(lx * lx + ly * ly), 1.0f);
    if (mag < deadzone) return false;
    const float desired = gh_modern_wrap_angle(camYaw - std::atan2(lx, -ly));
    const float rel = gh_modern_wrap_angle(desired - geneYaw);
    const float x = -std::sin(rel) * mag;
    const float up = std::cos(rel) * mag;
    outDesiredYaw = desired;
    outLx = gh_modern_axis_byte(x);
    outLy = gh_modern_axis_byte(-up);
    return true;
}

// Enemy facing yaw under free camera: uses freeYaw, except within point-blank range
// (2.0 m on Level 1, 2.5 m on Level 2+) where whichever of Gene's yaw or freeYaw gives the
// smaller angle to the enemy wins (so an enemy Gene is swinging at right in front of him still fights back).
inline float gh_modern_enemy_facing_yaw(float ex, float ez, float gx, float gz,
                                        float geneYaw, float freeYaw, bool level1) {
    const float dx = ex - gx;
    const float dz = ez - gz;
    const float pointBlank = level1 ? 2.0f : 2.5f;
    if (dx * dx + dz * dz >= pointBlank * pointBlank) return freeYaw;
    const float toEnemy = std::atan2(dx, dz);
    const float offGene = std::fabs(gh_modern_wrap_angle(toEnemy - geneYaw));
    const float offCam = std::fabs(gh_modern_wrap_angle(toEnemy - freeYaw));
    return offGene < offCam ? geneYaw : freeYaw;
}

// Rotates a queue walk-to spot around Gene's matrix translation by (freeYaw - geneYaw).
inline void gh_modern_turn_enemy_spot(float spotX, float spotZ, float geneTx, float geneTz,
                                      float geneYaw, float freeYaw, float& outX, float& outZ) {
    const float delta = freeYaw - geneYaw;
    const float x = spotX - geneTx;
    const float z = spotZ - geneTz;
    const float c = std::cos(delta);
    const float s = std::sin(delta);
    outX = geneTx + x * c + z * s;
    outZ = geneTz + z * c - x * s;
}

// Pure switching state machine for Toggle (0), Hold to Brawl (1), and Hold to Cam (2).
struct GhModernSwitchState {
    bool classicChoice = false;
    bool classicByAuto = false;
    bool holdL1Brawl = false;
    bool l1Was = false;
    int64_t l1PressMs = -100000;
    int64_t quickTurnUntilMs = 0;
    bool r3Was = false;
    bool r3Stray = false;

    void resetForGameCamera(uint32_t switching, bool l1, bool r3) {
        l1Was = l1;
        l1PressMs = -100000;
        const bool hold = switching >= 1u;
        const bool holdCam = switching == 2u;
        holdL1Brawl = hold && (l1 || holdCam);
        r3Was = r3;
        r3Stray = r3;
    }

    // Steps switching inputs for one pad sample.
    // Returns: outL1ForGame (whether L1 should reach the game), outRecenter (true if quick-turn recenter triggered).
    void step(uint32_t switching, int64_t nowMs, bool l1, bool r3, float stickMaxAbs,
              bool& outL1ForGame, bool& outRecenter) {
        outRecenter = false;
        const bool hold = switching >= 1u;
        const bool holdCam = switching == 2u;
        if (hold) {
            if (classicChoice && (!classicByAuto || holdCam)) classicChoice = false;
            if (holdCam) {
                if (l1 && !l1Was) {
                    l1PressMs = nowMs;
                } else if (!l1 && l1Was && nowMs - l1PressMs < kGhModTapMs) {
                    quickTurnUntilMs = nowMs + kGhModQuickTurnMs;
                    outRecenter = true;
                }
                holdL1Brawl = !(l1 && nowMs - l1PressMs >= kGhModTapMs);
            } else {
                if (l1 && !l1Was) {
                    if (nowMs - l1PressMs <= kGhModDoubleTapMs) {
                        quickTurnUntilMs = nowMs + kGhModQuickTurnMs;
                        outRecenter = true;
                        l1PressMs = -100000;
                    } else {
                        l1PressMs = nowMs;
                    }
                }
                holdL1Brawl = l1;
            }
            l1Was = l1;
            r3Was = r3;
            r3Stray = false;
            outL1ForGame = nowMs < quickTurnUntilMs;
        } else {
            holdL1Brawl = false;
            if (r3 && stickMaxAbs > kGhModSwitchMaxStick) r3Stray = true;
            if (!r3 && r3Was) {
                if (!r3Stray) {
                    classicChoice = !classicChoice;
                    classicByAuto = false;
                }
                r3Stray = false;
            }
            r3Was = r3;
            if (l1 && !l1Was && !classicChoice) outRecenter = true;
            l1Was = l1;
            outL1ForGame = l1;
        }
    }

    bool brawlActive(uint32_t switching) const {
        return classicChoice || (switching >= 1u && holdL1Brawl);
    }
};
