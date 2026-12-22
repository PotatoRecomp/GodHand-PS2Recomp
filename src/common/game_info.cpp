#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "core/input.h"
#include "core/log.h"
#include "elf/iso9660.h"
#include <cctype>
#include <cstring>
#include <functional>
#include <map>
#ifndef PS2RECOMP_ANDROID
#include <imgui.h>
#endif
#include "../common/smoke_filter.h"
#include "../fps60/fps60.h"
#include "../cheats/cheats.h"
#include "../gameplay/audio_mixer.h"
#include "../gameplay/bone_tweaks.h"
#include "../gameplay/buck_breaker.h"
#include "../gameplay/button_prompts.h"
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

static bool validateGodHandIso(ps2::host::Iso9660Reader& iso,
                               const std::filesystem::path& iso_path,
                               std::string& reason) {
    auto afsOpt = iso.find_file("_DATA.AFS");
    auto fstOpt = iso.find_file("GODHAND.FST");
    if (!afsOpt || !fstOpt || fstOpt->size < 16u || fstOpt->size > 8u * 1024u * 1024u) {
        reason = "_DATA.AFS or GODHAND.FST missing";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }

    auto le32 = [](const std::vector<uint8_t>& b, size_t o) -> uint32_t {
        if (o + 4u > b.size()) return 0u;
        return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1]) << 8) |
               (static_cast<uint32_t>(b[o + 2]) << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
    };

    std::vector<uint8_t> head(8u);
    if (iso.read_file_bytes(*afsOpt, 0u, head.data(), 8u) != 8u || std::memcmp(head.data(), "AFS", 3) != 0) {
        reason = "_DATA.AFS header invalid";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }
    const uint32_t afsCount = le32(head, 4u);
    if (afsCount == 0u || afsCount > 100000u) {
        reason = "_DATA.AFS entry count invalid";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }

    std::vector<uint8_t> toc(16u + 8u * static_cast<size_t>(afsCount));
    if (iso.read_file_bytes(*afsOpt, 0u, toc.data(), toc.size()) != toc.size()) {
        reason = "_DATA.AFS TOC unreadable";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }

    std::vector<uint8_t> fst(fstOpt->size);
    if (iso.read_file_bytes(*fstOpt, 0u, fst.data(), fst.size()) != fst.size() ||
        std::memcmp(fst.data(), "FST", 3) != 0) {
        reason = "GODHAND.FST unreadable";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }
    const uint32_t stringsOff = le32(fst, 8u), entriesOff = le32(fst, 12u);
    if (stringsOff > fst.size() || entriesOff > fst.size() || stringsOff > entriesOff) {
        reason = "GODHAND.FST table invalid";
        LOGE("iso-check: FAILED on %s: %s", iso_path.filename().string().c_str(), reason.c_str());
        return false;
    }

    auto lowerStr = [](std::string s) {
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };
    auto nameAt = [&](uint32_t o) {
        std::string s;
        for (size_t i = stringsOff + o; i < entriesOff && fst[i] != 0u; ++i) s.push_back(static_cast<char>(fst[i]));
        return s;
    };
    std::map<std::string, uint32_t> paths;
    std::function<void(uint32_t, const std::string&, int)> walk = [&](uint32_t o, const std::string& prefix, int depth) {
        if (depth > 16) return;
        for (;; o += 12u) {
            const size_t at = entriesOff + o;
            if (at + 12u > fst.size()) return;
            const uint8_t type = fst[at];
            const uint32_t name = le32(fst, at + 4u), val = le32(fst, at + 8u);
            if (type == 3u) return;
            const std::string p = prefix.empty() ? nameAt(name) : prefix + "/" + nameAt(name);
            if (type == 1u) walk(val, p, depth + 1);
            else if (type == 2u) paths[lowerStr(p)] = val;
            else return;
        }
    };
    walk(0u, {}, 0);

    std::error_code ec;
    const uint64_t isoBytes = std::filesystem::file_size(iso_path, ec);

    // 1. Probe pl/pl00.dat (Gene's model & moveset, ~997.8 MB in Redump _DATA.AFS)
    const auto pit = paths.find("pl/pl00.dat");
    if (pit == paths.end() || pit->second >= afsCount) {
        reason = "pl/pl00.dat missing in FST";
        LOGE("iso-check: FAILED on %s (%llu bytes): %s", iso_path.filename().string().c_str(),
             static_cast<unsigned long long>(ec ? 0ull : isoBytes), reason.c_str());
        return false;
    }
    const uint32_t poff = le32(toc, 8u + 8u * pit->second);
    const uint32_t psz = le32(toc, 12u + 8u * pit->second);
    uint8_t phdr[8]{};
    if (psz < 16u || iso.read_file_bytes(*afsOpt, poff, phdr, 8u) != 8u) {
        reason = "pl/pl00.dat unreadable (ISO truncated)";
        LOGE("iso-check: FAILED on %s (%llu bytes): %s (off=0x%08X sz=%u)",
             iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
             reason.c_str(), poff, psz);
        return false;
    }
    const uint32_t pcnt = static_cast<uint32_t>(phdr[0]) | (static_cast<uint32_t>(phdr[1]) << 8) |
                          (static_cast<uint32_t>(phdr[2]) << 16) | (static_cast<uint32_t>(phdr[3]) << 24);
    const uint32_t pfirst = static_cast<uint32_t>(phdr[4]) | (static_cast<uint32_t>(phdr[5]) << 8) |
                            (static_cast<uint32_t>(phdr[6]) << 16) | (static_cast<uint32_t>(phdr[7]) << 24);
    if (pcnt == 0u || pcnt > 0x10000u || pfirst < 4u + 4u * pcnt || pfirst >= psz) {
        reason = "pl/pl00.dat header corrupted";
        LOGE("iso-check: FAILED on %s (%llu bytes): %s (cnt=0x%X first=0x%X off=0x%08X sz=%u)",
             iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
             reason.c_str(), pcnt, pfirst, poff, psz);
        return false;
    }

    // 2. Probe all 5 preset Olivia TIM2 photos (~996 MB in Redump _DATA.AFS) to catch partial corruption
    static constexpr const char* kOliviaPhotos[] = {
        "id/photo/orivia_tex001.tm2",
        "id/photo/orivia_tex013.tm2",
        "id/photo/orivia_tex015.tm2",
        "id/photo/orivia_tex017.tm2",
        "id/photo/orivia_tex018.tm2",
    };
    for (const char* photoPath : kOliviaPhotos) {
        const auto oit = paths.find(photoPath);
        if (oit != paths.end() && oit->second < afsCount) {
            const uint32_t ooff = le32(toc, 8u + 8u * oit->second);
            const uint32_t osz = le32(toc, 12u + 8u * oit->second);
            uint8_t ohdr[8]{};
            if (osz < 0x40u || iso.read_file_bytes(*afsOpt, ooff, ohdr, 8u) != 8u ||
                std::memcmp(ohdr, "TIM2", 4) != 0) {
                reason = std::string("_DATA.AFS data corrupted (") + photoPath + " TIM2 mismatch)";
                LOGE("iso-check: FAILED on %s (%llu bytes): %s (magic=%02X%02X%02X%02X off=0x%08X sz=%u)",
                     iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
                     reason.c_str(), ohdr[0], ohdr[1], ohdr[2], ohdr[3], ooff, osz);
                return false;
            }
        }
    }

    // 3. Probe st1/r100.dat and se/r100.afs (~1035 MB in Redump _DATA.AFS) to catch Stage 1-1 loading hangs
    const auto st1It = paths.find("st1/r100.dat");
    if (st1It != paths.end() && st1It->second < afsCount) {
        const uint32_t soff = le32(toc, 8u + 8u * st1It->second);
        const uint32_t ssz = le32(toc, 12u + 8u * st1It->second);
        uint8_t shdr[8]{};
        if (ssz < 16u || iso.read_file_bytes(*afsOpt, soff, shdr, 8u) != 8u) {
            reason = "st1/r100.dat unreadable (ISO truncated)";
            LOGE("iso-check: FAILED on %s (%llu bytes): %s (off=0x%08X sz=%u)",
                 iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
                 reason.c_str(), soff, ssz);
            return false;
        }
        const uint32_t scnt = static_cast<uint32_t>(shdr[0]) | (static_cast<uint32_t>(shdr[1]) << 8) |
                              (static_cast<uint32_t>(shdr[2]) << 16) | (static_cast<uint32_t>(shdr[3]) << 24);
        const uint32_t sfirst = static_cast<uint32_t>(shdr[4]) | (static_cast<uint32_t>(shdr[5]) << 8) |
                                (static_cast<uint32_t>(shdr[6]) << 16) | (static_cast<uint32_t>(shdr[7]) << 24);
        if (scnt == 0u || scnt > 0x10000u || sfirst < 4u + 4u * scnt || sfirst >= ssz) {
            reason = "st1/r100.dat header corrupted";
            LOGE("iso-check: FAILED on %s (%llu bytes): %s (cnt=0x%X first=0x%X off=0x%08X sz=%u)",
                 iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
                 reason.c_str(), scnt, sfirst, soff, ssz);
            return false;
        }
    }

    const auto se1It = paths.find("se/r100.afs");
    if (se1It != paths.end() && se1It->second < afsCount) {
        const uint32_t aoff = le32(toc, 8u + 8u * se1It->second);
        const uint32_t asz = le32(toc, 12u + 8u * se1It->second);
        uint8_t ahdr[8]{};
        if (asz < 16u || iso.read_file_bytes(*afsOpt, aoff, ahdr, 8u) != 8u ||
            std::memcmp(ahdr, "AFS", 3) != 0) {
            reason = "se/r100.afs header corrupted";
            LOGE("iso-check: FAILED on %s (%llu bytes): %s (magic=%02X%02X%02X%02X off=0x%08X sz=%u)",
                 iso_path.filename().string().c_str(), static_cast<unsigned long long>(ec ? 0ull : isoBytes),
                 reason.c_str(), ahdr[0], ahdr[1], ahdr[2], ahdr[3], aoff, asz);
            return false;
        }
    }

    LOGR("iso-check: OK (%s, %llu bytes, pl00 cnt=%u)", iso_path.filename().string().c_str(),
         static_cast<unsigned long long>(ec ? 0ull : isoBytes), pcnt);
    return true;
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

    ImGui::Spacing();
    if (ImGui::Button("Save Global Presets")) {
        gh_style_presets_save_global();
    }
    ImGui::SameLine();
    if (!snap.hasGlobalFile) ImGui::BeginDisabled();
    if (ImGui::Button("Load Global Presets")) {
        gh_style_presets_load_global();
    }
    if (!snap.hasGlobalFile) ImGui::EndDisabled();
    if (snap.hasGlobalFile) {
        static constexpr char kLetters[5] = "SEXY";
        std::string saved;
        for (int i = 0; i < 4; ++i) {
            if (snap.globalUsed & (1u << i)) {
                if (!saved.empty()) saved += "/";
                saved.push_back(kLetters[i]);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(%s on disk, survives New Game)", saved.empty() ? "default" : saved.c_str());
    } else {
        ImGui::SameLine();
        ImGui::TextDisabled("(no global file yet)");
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
        {"cheat_unlimited_orbs", &cheats::kList[6].on, nullptr},
        {"cheat_all_reels", &cheats::kList[7].on, nullptr},
        {"cheat_all_techniques", &cheats::kList[8].on, nullptr},
        {"cheat_max_gold", &cheats::kList[9].on, nullptr},
        {"cheat_max_health_tension", &cheats::kList[10].on, nullptr},
        {"cheat_max_combo", &cheats::kList[11].on, nullptr},
        {"cheat_double_god_hand", &cheats::kList[12].on, nullptr},
        {"cheat_costume", nullptr, &cheats::g_costume},
        {"cheat_roulette_timer", nullptr, &cheats::g_roulette_timer},
        {"button_prompts", nullptr, &gh_button_prompts},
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
        {"cheat_unlimited_orbs", "Unlimited Roulette Orbs", "CHEATS", &cheats::kList[6].on, false},
        {"cheat_all_reels", "All Roulette Reels", "CHEATS", &cheats::kList[7].on, false},
        {"cheat_all_techniques", "All Techniques", "CHEATS", &cheats::kList[8].on, false},
        {"cheat_max_gold", "Max Gold", "CHEATS", &cheats::kList[9].on, false},
        {"cheat_max_health_tension", "Max Health/Tension", "CHEATS", &cheats::kList[10].on, false},
        {"cheat_max_combo", "Max Combo", "CHEATS", &cheats::kList[11].on, false},
        {"cheat_double_god_hand", "Double God Hand", "CHEATS", &cheats::kList[12].on, false},
    },
    .choices = {
        {"control_style", "Control Style", "CONTROLS", &gh_control_style, 0, {"Classic Brawler", "Modern Rambler", "Strafing Tiger"}},
        {"control_switching", "Brawl Switching", "CONTROLS", &gh_control_switching, 1, {"Toggle (R3)", "Hold to Brawl (L1)", "Hold to Cam (L1)"}},
        {"camera_preset", "Camera Preset", "CONTROLS", &gh_camera_preset, 0, {"PS2", "Wider", "Widest", "Action", "Custom"}},
        {"menu_buttons", "Menu Controls", "CONTROLS", &gh_menu_buttons, 0, {"Classic", "Western", "Japanese"}},
        {"smoke_effects", "Smoke & Dust", "GRAPHICS", &gh_smoke_effects, 0, {"Full", "Reduced", "Off"}},
        {"button_prompts", "Button Prompts", "INTERFACE", &gh_button_prompts, 0, {"Auto", "PlayStation", "Xbox", "Keyboard"}},
        {"cheat_costume", "Costume", "CHEATS", &cheats::g_costume, 0, {"Default", "Original", "Devil Hand", "Karate", "Carnival"}},
        {"cheat_roulette_timer", "Roulette Timer", "CHEATS", &cheats::g_roulette_timer, 0, {"Default", "2x", "3x", "Unlimited"}},
    },
#ifndef PS2RECOMP_ANDROID
    .menu_extra_rows = drawPcStylesMenuRows,
#endif
    .ui_active = screen_draw::active,
    .game_frame_count = gh_game_frame_count,
    .validate_iso = validateGodHandIso,
};
