#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "core/input.h"
#ifndef PS2RECOMP_ANDROID
#include <imgui.h>
#endif
#include "../common/smoke_filter.h"
#include "../fps60/fps60.h"
#include "../cheats/cheats.h"
#include "../gameplay/audio_mixer.h"
#include "../gameplay/bone_tweaks.h"
#include "../gameplay/buck_breaker.h"
#include "../gameplay/game_options.h"
#include "../gameplay/modern_controls.h"
#include "../gameplay/npc_poses.h"
#include "../gameplay/style_presets.h"
#include "../options/options_screen.h"
#include "../options/screen_draw.h"
#include "../widescreen/hud_layout.h"

extern bool gh_tension_placable;

void install_overlays();
void install_rd9_sound();
const uint32_t* movie_frame(int& width, int& height);

// The OPTIONS screen (src/options) under the SDK's menu; Swap Sticks after the menu has had the pad.
static void ui(double fps, int frame_w, int frame_h, const char* backend) {
    screen_draw::draw();
    app::menu::Draw(fps, frame_w, frame_h, backend);
}

static void pad(int port, input::Pad& p) {
    app::menu::ApplyPad(port, p);
    gh_apply_stick_deadzone(p);
    options_screen::pad(p);
    gh_game_options_pad(p);
}

// 30 FPS shows two fields a frame; 60 FPS one.
static bool pair_fields() { return !gh_fps60_wanted(); }

static void init() {
    input::UseSinglePlayer();
    install_rd9_sound();
    gh_game_options_init();
}

#ifndef PS2RECOMP_ANDROID
static void drawPcStylesMenuRows() {
    const GhStyleSnapshot snap = gh_style_presets_snapshot();
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.78f, 1.0f, 1.0f));
    ImGui::TextUnformatted("STYLES (S / E / X / Y)");
    ImGui::PopStyleColor();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.65f, 0.70f, 0.78f, 1.0f));
    ImGui::TextWrapped("Techniques: L2/R2 or keys 0-4 cycle styles. In play: D-pad (Up/Right/Down/Left) or keys 1-4 switch.");
    ImGui::PopStyleColor();

    if (!snap.valid) {
        ImGui::TextDisabled("No save data in memory yet (start or load a game to view & switch styles).");
        return;
    }

    static const char* const kStyleLabels[5] = {"None", "S (Up)", "E (Right)", "X (Down)", "Y (Left)"};
    for (int at = 0; at <= 4; ++at) {
        const int slot = at - 1;
        const bool isOn = (slot < 0) ? (snap.active < 0) : (snap.active == slot);
        const bool isUsed = (slot < 0) || ((snap.used & (1u << slot)) != 0u);
        if (at > 0) ImGui::SameLine();
        ImGui::PushID(at);
        if (isOn) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.44f, 0.85f, 1.0f));
        }
        char btn[40];
        std::snprintf(btn, sizeof(btn), "%s%s", kStyleLabels[at], (!isUsed && slot >= 0) ? "*" : "");
        if (ImGui::Button(btn)) {
            gh_style_presets_select(at);
        }
        if (isOn) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    static const char* const kSetLabels[6] = {"Square chain", "Triangle", "Cross", "Down+Square", "Down+Triangle", "Down+Cross"};
    ImGui::Spacing();
    for (int s = 0; s < 6; ++s) {
        ImGui::TextWrapped("%s: %s", kSetLabels[s], snap.equipped[s].c_str());
    }
    if (!snap.status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 0.55f, 1.0f));
        ImGui::TextUnformatted(snap.status.c_str());
        ImGui::PopStyleColor();
    }
}
#endif

const app::GameInfo app::kGame = {
    .title = L"God Hand",
    .short_title = L"God Hand",
    .name = L"GodHand",
    .log = "godhand",
    .settings = "settings.toml",
    .splash = L"splash",
    .missing = L"Put the God Hand US disc image (.iso) in the assets folder.",
    .images = {{"SLUS_215.03", "GodHand"}},
    .options = {
        {"swap_sticks", &gh_swap_sticks, nullptr},
        {"fps60", &gh_fps60_setting, nullptr},
        {"tension_placable", &gh_tension_placable, nullptr},
        {"off_the_cuff", &gh_off_the_cuff, nullptr},
        {"ball_buster_women", &gh_ball_buster_women, nullptr},
        {"lift_chairs", &gh_lift_chairs, nullptr},
        {"l3_dash", &gh_l3_dash, nullptr},
        {"sprint_traversal", &gh_sprint_traversal, nullptr},
        {"roulette_target_cycle", &gh_roulette_target_cycle, nullptr},
        {"roulette_invert", &gh_roulette_invert, nullptr},
        {"roulette_no_orbs", &gh_roulette_no_orbs, nullptr},
        {"roulette_ratchet", &gh_roulette_ratchet, nullptr},
        {"skip_intro", &gh_skip_intro, nullptr},
        {"unlock_hard", &gh_unlock_hard, nullptr},
        {"menu_buttons", nullptr, &gh_menu_buttons},
        {"mash_assist", &gh_mash_assist, nullptr},
        {"hud_4_3", &gh_hud_4_3, nullptr},
        {"menu_stretch", &gh_menu_stretch, nullptr},
        {"sway_bar", &gh_sway_bar, nullptr},
        {"character_detail", &gh_character_detail, nullptr},
        {"smoke_effects", nullptr, &gh_smoke_effects},
        {"camera_preset", nullptr, &gh_camera_preset},
        {"steady_idle_cam", &gh_steady_idle_cam, nullptr},
        {"control_style", nullptr, &gh_control_style},
        {"control_switching", nullptr, &gh_control_switching},
        {"modern_auto", &gh_modern_auto, nullptr},
        {"camera_invert_x", &gh_cam_invert_x, nullptr},
        {"camera_invert_y", &gh_cam_invert_y, nullptr},
        {"style_switching", &gh_style_switching, nullptr},
        {"style_signal", &gh_style_signal, nullptr},
        {"buck_breaker", &gh_buck_breaker, nullptr},
        {"npc_poses", &gh_npc_poses, nullptr},
        {"cheat_god_mode", &cheats::kList[0].on, nullptr},
        {"cheat_invincible", &cheats::kList[1].on, nullptr},
        {"cheat_one_hit_kills", &cheats::kList[2].on, nullptr},
        {"cheat_enemies_no_death", &cheats::kList[3].on, nullptr},
        {"cheat_instant_dizzy", &cheats::kList[4].on, nullptr},
        {"cheat_free_god_hand", &cheats::kList[5].on, nullptr},
        {"cheat_all_reels", &cheats::kList[6].on, nullptr},
        {"cheat_all_techniques", &cheats::kList[7].on, nullptr},
        {"cheat_max_gold", &cheats::kList[8].on, nullptr},
        {"cheat_max_health_tension", &cheats::kList[9].on, nullptr},
        {"cheat_max_combo", &cheats::kList[10].on, nullptr},
        {"cheat_double_god_hand", &cheats::kList[11].on, nullptr},
        {"cheat_costume", nullptr, &cheats::g_costume},
        {"cheat_roulette_timer", nullptr, &cheats::g_roulette_timer},
    },
    .load = app::keys::Load,
    .save = app::keys::Save,
    .init = init,
    .loaded = install_overlays,
    .window = options_screen::window,
    .message = app::menu::HandleMessage,
    .ui = ui,
    .pad = pad,
    .rumble = nullptr,
    // 2D is narrowed by src/widescreen/hud_layout.cpp; SDK squeeze would double-squeeze fbp 0xE00.
    .widescreen_2d = false,
    .pair_fields = pair_fields,
    .movie_frame = movie_frame,
    .picture_4_3 = hud::picture4_3,
    .sliders = {
        {"left_stick_deadzone", "Left Stick Deadzone", "CONTROLS", &gh_left_deadzone, 0.0f, 0.0f, 0.50f, 0.05f, true},
        {"right_stick_deadzone", "Right Stick Deadzone", "CONTROLS", &gh_right_deadzone, 0.0f, 0.0f, 0.50f, 0.05f, true},
        {"camera_fov", "Field of View (%)", "CONTROLS", &gh_camera_fov, 100.0f, 50.0f, 200.0f, 5.0f, false},
        {"camera_fight_fov", "Fight FOV (%)", "CONTROLS", &gh_camera_fight_fov, 100.0f, 50.0f, 200.0f, 5.0f, false},
        {"camera_zoom_out", "Camera Distance (%)", "CONTROLS", &gh_camera_zoom_out, 0.0f, 0.0f, 100.0f, 5.0f, false},
        {"camera_tilt", "Camera Tilt (deg)", "CONTROLS", &gh_camera_tilt, 0.0f, -15.0f, 30.0f, 5.0f, false},
        {"camera_speed", "Free Cam Speed (deg/s)", "CONTROLS", &gh_cam_yaw_speed, 200.0f, 40.0f, 400.0f, 10.0f, false},
        {"camera_pitch_speed", "Free Cam Pitch (deg/s)", "CONTROLS", &gh_cam_pitch_speed, 80.0f, 20.0f, 250.0f, 10.0f, false},
        {"music_volume", "Music Volume", "AUDIO", &gh_music_volume, 1.0f, 0.0f, 1.0f, 0.05f, true},
        {"effects_volume", "Sound Effects Volume", "AUDIO", &gh_effects_volume, 1.0f, 0.0f, 1.0f, 0.05f, true},
        {"voices_volume", "Voices Volume", "AUDIO", &gh_voices_volume, 1.0f, 0.0f, 1.0f, 0.05f, true},
        {"money", "Money", "GAMEPLAY", &gh_money, 1.0f, 0.85f, 1.30f, 0.05f, true},
    },
    // Game toggles & choices (shared by Android Settings and PC F10 ImGui; same keys as .options).
    .toggles = {
        {"swap_sticks", "Swap Sticks", "CONTROLS", &gh_swap_sticks, false},
        {"mash_assist", "Mash Assistic", "CONTROLS", &gh_mash_assist, false},
        {"modern_auto", "Auto Brawl", "CONTROLS", &gh_modern_auto, true},
        {"camera_invert_x", "Invert Free Cam X", "CONTROLS", &gh_cam_invert_x, false},
        {"camera_invert_y", "Invert Free Cam Y", "CONTROLS", &gh_cam_invert_y, false},
        {"steady_idle_cam", "Steady Idle Cam", "CONTROLS", &gh_steady_idle_cam, false},
        {"character_detail", "Character Detail", "GRAPHICS", &gh_character_detail, true},
        {"hud_4_3", "4:3 HUD Layout", "INTERFACE", &gh_hud_4_3, false},
        {"menu_stretch", "Menu Stretch", "INTERFACE", &gh_menu_stretch, false},
        {"sway_bar", "Sway Bar", "INTERFACE", &gh_sway_bar, false},
        {"fps60", "60 FPS", "GAMEPLAY", &gh_fps60_setting, false},
        {"style_switching", "Moveset Presets (S/E/X/Y)", "GAMEPLAY", &gh_style_switching, false},
        {"style_signal", "Signal Style Switch", "GAMEPLAY", &gh_style_signal, true},
        {"buck_breaker", "Buck Breaker", "GAMEPLAY", &gh_buck_breaker, false},
        {"l3_dash", "Click-Stick Dash", "GAMEPLAY", &gh_l3_dash, false},
        {"sprint_traversal", "Busta-Chan Jive", "GAMEPLAY", &gh_sprint_traversal, false},
        {"tension_placable", "Tension is Placable", "GAMEPLAY", &gh_tension_placable, false},
        {"off_the_cuff", "Off the Cuff", "GAMEPLAY", &gh_off_the_cuff, false},
        {"ball_buster_women", "Cunt Punter", "GAMEPLAY", &gh_ball_buster_women, false},
        {"lift_chairs", "Wild Curry Funk", "GAMEPLAY", &gh_lift_chairs, false},
        {"roulette_target_cycle", "Target Select", "ROULETTE", &gh_roulette_target_cycle, false},
        {"roulette_invert", "Inverse Roulette", "ROULETTE", &gh_roulette_invert, false},
        {"roulette_no_orbs", "Dry Spinning", "ROULETTE", &gh_roulette_no_orbs, false},
        {"skip_intro", "Intro Skipper", "SKIP POKER", &gh_skip_intro, false},
        {"unlock_hard", "Hard-On (Unlock Hard)", "SKIP POKER", &gh_unlock_hard, false},
        {"npc_poses", "Better Shop & Casino Poses", "GAMEPLAY", &gh_npc_poses, false},
        {"roulette_ratchet", "Roulette Ratchet", "AUDIO", &gh_roulette_ratchet, false},
        {"cheat_god_mode", "God Mode", "CHEATS", &cheats::kList[0].on, false},
        {"cheat_invincible", "Invincible", "CHEATS", &cheats::kList[1].on, false},
        {"cheat_one_hit_kills", "One Hit Kills", "CHEATS", &cheats::kList[2].on, false},
        {"cheat_enemies_no_death", "Enemies Can't Die", "CHEATS", &cheats::kList[3].on, false},
        {"cheat_instant_dizzy", "Instant Dizzy", "CHEATS", &cheats::kList[4].on, false},
        {"cheat_free_god_hand", "Free God Hand", "CHEATS", &cheats::kList[5].on, false},
        {"cheat_all_reels", "All Roulette Reels", "CHEATS", &cheats::kList[6].on, false},
        {"cheat_all_techniques", "All Techniques", "CHEATS", &cheats::kList[7].on, false},
        {"cheat_max_gold", "Max Gold", "CHEATS", &cheats::kList[8].on, false},
        {"cheat_max_health_tension", "Max Health/Tension", "CHEATS", &cheats::kList[9].on, false},
        {"cheat_max_combo", "Max Combo", "CHEATS", &cheats::kList[10].on, false},
        {"cheat_double_god_hand", "Double God Hand", "CHEATS", &cheats::kList[11].on, false},
    },
    .choices = {
        {"control_style", "Control Style", "CONTROLS", &gh_control_style, 0, {"Classic Brawler", "Modern Rambler", "Strafing Tiger"}},
        {"control_switching", "Brawl Switching", "CONTROLS", &gh_control_switching, 1, {"Toggle (R3)", "Hold to Brawl (L1)", "Hold to Cam (L1)"}},
        {"camera_preset", "Camera Preset", "CONTROLS", &gh_camera_preset, 0, {"PS2", "Wider", "Widest", "Action", "Custom"}},
        {"menu_buttons", "Menu Controls", "CONTROLS", &gh_menu_buttons, 0, {"Classic", "Western", "Japanese"}},
        {"smoke_effects", "Smoke & Dust", "GRAPHICS", &gh_smoke_effects, 0, {"Full", "Reduced", "Off"}},
        {"cheat_costume", "Costume", "CHEATS", &cheats::g_costume, 0, {"Default", "Original", "Devil Hand", "Karate", "Carnival"}},
        {"cheat_roulette_timer", "Roulette Timer", "CHEATS", &cheats::g_roulette_timer, 0, {"Default", "2x", "3x", "Unlimited"}},
    },
#ifndef PS2RECOMP_ANDROID
    .menu_extra_rows = drawPcStylesMenuRows,
#endif
    .ui_active = screen_draw::active,
    .game_frame_count = gh_game_frame_count,
};
