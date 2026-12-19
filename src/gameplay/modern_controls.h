#pragma once

#include <cstdint>

namespace input {
struct Pad;
}

// Control Style settings (persisted in settings.toml, shared across OPTIONS, ImGui, and Android UI).
extern uint32_t gh_control_style;     // 0 = Classic Brawler, 1 = Modern Rambler, 2 = Strafing Tiger
extern uint32_t gh_control_switching; // 0 = Toggle (R3), 1 = Hold to Brawl (L1), 2 = Hold to Cam (L1)
extern bool gh_modern_auto;           // Auto Brawl (contact enters brawl; Hold-to-Brawl exits when clear)
extern bool gh_cam_invert_x;          // Invert free camera left/right
extern bool gh_cam_invert_y;          // Invert free camera up/down (brawl dodges untouched)
extern float gh_cam_yaw_speed;        // Free camera horizontal speed (40..400 deg/s, default 200)
extern float gh_cam_pitch_speed;      // Free camera vertical speed (20..250 deg/s, default 80)

struct GhFreeCamera {
    bool free = false;
    float yaw = 0.0f;
    float pitch = 0.0f;
};

void gh_modern_init();
void gh_modern_pad_filter(input::Pad& p);
void gh_modern_note_camera(const uint8_t* rdram, bool battle, bool gameCamera);
GhFreeCamera gh_modern_update_camera(uint8_t* rdram, float gameYaw, float geneYaw, float dt);
void gh_modern_set_pitch_floor(float floor);
void gh_modern_reset_camera();
void gh_modern_note_contact();
bool gh_modern_free_camera_now();
