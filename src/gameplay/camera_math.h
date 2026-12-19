#pragma once

// Pure camera & enemy-view math, ported from God Hand: Rearmed (camera_presets.h / camera.cpp).
// Coordinate system: PS2 Y-up, pitch in radians (> 0 = from above), FOV in vertical degrees (PS2 base = 31 deg),
// native aspect = 4:3.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

struct GhCameraPreset {
    const char* id;
    const char* name;
    float fov;       // FieldOfView, percent (50..200)
    float fight_fov; // FightFieldOfView, percent (50..200)
    float zoom_out;  // CameraZoomOut, percent (0 = Gene keeps his size, 100 = zoomed out)
    float tilt;      // CameraTilt, degrees (-15..30)
};

inline constexpr GhCameraPreset kGhCameraPresets[] = {
    {"ps2", "As on the PS2", 100.0f, 100.0f, 0.0f, 0.0f},
    {"wider", "Wider", 125.0f, 100.0f, 0.0f, 0.0f},
    {"widest", "Widest", 150.0f, 110.0f, 0.0f, 5.0f},
    {"action", "Action", 153.0f, 117.0f, 54.9f, 14.88f},
};
inline constexpr uint32_t kGhCameraPresetCount = 4u;
inline constexpr uint32_t kGhCameraPresetCustom = 4u;

inline constexpr float kGhCamPi = 3.14159265f;
inline constexpr float kGhCamDegToRad = kGhCamPi / 180.0f;
inline constexpr float kGhCamNativeAspect = 4.0f / 3.0f;

// Returns 0..3 if the 4 values match one of the presets within tolerance, else 4 (Custom).
inline uint32_t gh_camera_match_preset(float fov, float fight_fov, float zoom_out, float tilt) {
    for (uint32_t i = 0; i < kGhCameraPresetCount; ++i) {
        const GhCameraPreset& p = kGhCameraPresets[i];
        if (std::fabs(fov - p.fov) < 0.6f && std::fabs(fight_fov - p.fight_fov) < 0.6f &&
            std::fabs(zoom_out - p.zoom_out) < 0.6f && std::fabs(tilt - p.tilt) < 0.25f)
            return i;
    }
    return kGhCameraPresetCustom;
}

// Orbit distance multiplier: at zoom_out = 0% Gene keeps his apparent screen size; at 100% camera stays at original distance.
inline float gh_camera_compute_dolly(float fov_deg, float mul, float zoom_out_pct) {
    const float closer = std::clamp(1.0f - zoom_out_pct / 100.0f, 0.0f, 1.0f);
    if (closer > 0.0f && fov_deg > 1.0f && fov_deg < 170.0f && std::fabs(mul - 1.0f) >= 0.0005f) {
        const float same = std::tan(fov_deg / mul * (kGhCamDegToRad * 0.5f)) / std::tan(fov_deg * (kGhCamDegToRad * 0.5f));
        return 1.0f - closer + closer * same;
    }
    return 1.0f;
}

// Extra pitch (radians) added as the camera widens from 1.0 toward fov_factor.
inline float gh_camera_compute_pitch_offset(float mul, float fov_factor, float tilt_deg) {
    const float tilt_rad = tilt_deg * kGhCamDegToRad;
    if (tilt_rad != 0.0f && std::fabs(fov_factor - 1.0f) >= 0.0005f) {
        const float t = std::clamp((mul - 1.0f) / (fov_factor - 1.0f), 0.0f, 1.0f);
        return tilt_rad * t;
    }
    return 0.0f;
}

// Angle from Gene's facing (radians) at which the screen edge passes at horizontal distance r.
inline float gh_camera_edge_angle(float r, float eye_dist, float half_width_tan) {
    const float phi = std::atan(half_width_tan);
    const float x = eye_dist * std::sin(phi) / r;
    return x >= 1.0f ? kGhCamPi : phi + std::asin(x);
}

// Enemy facing-cone scale factor = edge_now / edge_ps2 at distance r (clamped to [0.5, 3.0]).
inline float gh_camera_cone_scale(float r, float fov_deg, float mul, float dolly, float eye_dist, float aspect) {
    if (!(fov_deg > 1.0f && fov_deg < 170.0f) || !(dolly > 0.05f) || !(mul > 0.1f))
        return 1.0f;
    r = std::fmax(r, 0.3f);
    const float now = gh_camera_edge_angle(r, eye_dist, aspect * std::tan(fov_deg * (kGhCamDegToRad * 0.5f)));
    const float ps2 = gh_camera_edge_angle(r, eye_dist / dolly, kGhCamNativeAspect * std::tan(fov_deg / mul * (kGhCamDegToRad * 0.5f)));
    if (!(ps2 > 1e-4f)) return 1.0f;
    return std::clamp(now / ps2, 0.5f, 3.0f);
}

// Scales an enemy cone (radians), capping at 150 deg so enemies directly behind Gene stay behind.
inline float gh_camera_scale_cone(float cone_rad, float r_sq, float fov_deg, float mul, float dolly, float eye_dist, float aspect) {
    constexpr float kMax = 150.0f * kGhCamDegToRad;
    if (cone_rad >= kMax) return cone_rad;
    const float scaled = cone_rad * gh_camera_cone_scale(std::sqrt(std::fmax(r_sq, 0.0f)), fov_deg, mul, dolly, eye_dist, aspect);
    return std::fmin(scaled, kMax);
}
