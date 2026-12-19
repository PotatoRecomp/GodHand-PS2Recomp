#pragma once

#include "cpu/ee_context.h"

#include <cstdint>
#include <vector>

namespace input {
struct Pad;
}

// Overlay patch with runtime toggle predicate (evaluated regardless of 60 FPS state).
struct OptOverlayPatch {
    uint32_t pc = 0;
    uint32_t alt = 0;
    bool (*enabled)() = nullptr;
};

// Batch 1 Rearmed game options (all persisted via app::GameInfo and toggled live where applicable).
extern bool gh_skip_intro;             // Skip Poker: Intro Skipper
extern bool gh_unlock_hard;            // Skip Poker: Hard-On
extern bool gh_roulette_target_cycle;  // Roulette Charrette: Target Select
extern bool gh_roulette_invert;        // Roulette Charrette: Inverse Roulette
extern bool gh_roulette_no_orbs;       // Roulette Charrette: Dry Spinning
extern bool gh_roulette_ratchet;       // Sound: Roulette Ratchet
extern bool gh_off_the_cuff;           // Fightin' Excitement: Off the Cuff (sub-option of Tension is Placable)
extern bool gh_ball_buster_women;      // Fightin' Excitement: Cunt Punter
extern bool gh_lift_chairs;            // Fightin' Excitement: Wild Curry Funk
extern bool gh_l3_dash;                // Move & Groove: Click-Stick Dash
extern bool gh_sprint_traversal;       // Move & Groove: Busta-Chan Jive
extern uint32_t gh_menu_buttons;       // Controls: Menu Controls (0 = Classic, 1 = Western, 2 = Japanese)
extern bool gh_mash_assist;            // Controls: Mash Assistic
extern float gh_left_deadzone;         // Controls: Left Stick Deadzone (0.0 .. 0.50)
extern float gh_right_deadzone;        // Controls: Right Stick Deadzone (0.0 .. 0.50)
extern bool gh_sway_bar;               // Interface: Sway Bar
extern bool gh_character_detail;       // Graphics: Character Detail (true = full models, false = PS2 LOD)

// Batch 2 Rearmed game options (Camera & FOV, Steady Idle Cam).
extern uint32_t gh_camera_preset;      // 0=PS2, 1=Wider, 2=Widest, 3=Action, 4=Custom
extern float gh_camera_fov;            // 50..200 (%)
extern float gh_camera_fight_fov;      // 50..200 (%)
extern float gh_camera_zoom_out;       // 0..100 (%)
extern float gh_camera_tilt;           // -15..30 (deg)
extern bool gh_steady_idle_cam;

// Host-side initialization & frame dispatch.
void gh_game_options_init();
void gh_game_options_frame(ps2::CpuContext& ctx);
void gh_game_options_pad(input::Pad& p);
void gh_apply_stick_deadzone(input::Pad& p);
void gh_camera_apply_preset(uint32_t idx);
void gh_camera_frame();

// SNR2 overlay option patches (r020 SkipIntro + UnlockHard).
std::vector<OptOverlayPatch> gh_overlay_opt_patches(const uint8_t* rdram, uint32_t base, uint32_t size);

// Cross-module helpers invoked from gameplay hooks.
void gh_roulette_frame(ps2::CpuContext& ctx);
void gh_roulette_on_set_command_list(uint8_t* rdram, uint32_t listAddr);
void gh_punter_plate_apply(uint8_t* rdram, uint32_t listAddr, uint32_t count);
void gh_punter_plate_frame(uint8_t* rdram);
void gh_sway_bar_frame(uint8_t* rdram);
void gh_menu_buttons_frame(uint8_t* rdram);
void gh_menu_buttons_note_rx(uint8_t rx);
void gh_sprint_traversal_init();
void gh_sprint_traversal_frame(ps2::CpuContext& ctx);
