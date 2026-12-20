// The title's and the pause menu's OPTIONS screens as God Hand: Rearmed's (src/kamite/options_screen.cpp, GPL-3):
// the game's screen object keeps running (its fades, its layout, LOAD GAME / RESET GAME through its result), its rows
// hidden, and our list drawn over the picture with the SDK's ImGui (screen_draw.cpp). The settings are the SDK's own
// (app::Settings, saved with it) and the game's own options (its save data), so nothing new is stored but Swap Sticks
// and 60 FPS (app::GameInfo::options).
#include "options_screen.h"

#include "options_overlay.h"
#include "options_pages.h"
#include "presets.h"
#include "screen_draw.h"
#include "settings_table.h"
#include "../cheats/cheats.h"
#include "../common/guest_call.h"
#include "../common/smoke_filter.h"
#include "../fps60/fps60.h"
#include "../gameplay/audio_mixer.h"
#include "../gameplay/bone_tweaks.h"
#include "../gameplay/buck_breaker.h"
#include "../gameplay/game_options.h"
#include "../gameplay/modern_controls.h"
#include "../gameplay/npc_poses.h"
#include "../gameplay/style_presets.h"
#include "../widescreen/hud_layout.h"

extern bool gh_tension_placable;

#include "app/app.h"
#include "app/menu.h"
#include "app/user_patches.h"
#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#include "gpu/texture_dumper.h"
#endif
#include "core/input.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#include "elf/iso9660.h"
#include "kernel/runtime.h"

#include <cmath>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

bool gh_swap_sticks = false;

namespace
{
    using namespace kamite;
    using options_pages::firstOption;
    using options_pages::nextOption;
    using options_pages::PageData;

    // ---- the game (US release; Rearmed's addresses) ------------------------------------------------------------
    constexpr uint32_t kFade = 0x747470u;     // classFADE
    constexpr uint32_t kIdTrans = 0x2AAC28u;  // cIDBase_trans(layout)
    constexpr uint32_t kIdMove = 0x2AAA40u;   // cIDBase_move(layout)
    constexpr uint32_t kSePlay = 0x2CB8A0u;   // (0x5FEE00, 0, id, -1, -1, 0, 0): the menus' sound calls
    constexpr uint32_t kSeManager = 0x5FEE00u;
    constexpr uint16_t kSeOk = 0x15Eu, kSeMove = 0x15Fu, kSeBack = 0x161u;
    constexpr uint32_t kGameWork = 0x7474A0u;
    constexpr uint32_t kCommand = kGameWork + 0x1A0u, kCommandRepeat = kGameWork + 0x1B0u; // the menus' words
    constexpr uint32_t kPadPressed = kGameWork + 0x08u; // the pad's buttons pressed this frame (bytes swapped)
    constexpr uint64_t kOk = 1ull << 28, kCancel = 1ull << 29, kStart = 1ull << 21;
    constexpr uint64_t kUp = 0x0001000001000000ull, kDown = 0x0002000002000000ull;
    constexpr uint64_t kLeft = 0x0004000008000000ull, kRight = 0x0008000004000000ull;
    constexpr uint16_t kPadL1 = 0x0004u, kPadR1 = 0x0008u;
    constexpr int32_t kResultBack = 0xA, kResultClose = -1, kResultReset = 0xB, kResultLoad = 0xD;
    // The sub-screen object: its layout (cIDBase) first, then these.
    constexpr uint32_t kLayoutEnt = 0x04u, kLayoutEntNum = 0x0Cu, kMode = 0x5Au, kResult = 0x60u, kIds = 0x80u;
    constexpr uint32_t kEntSize = 0xACu, kEntFlags = 0x2Cu, kEntPosX = 0x38u, kEntPosY = 0x3Cu, kEntColour = 0x64u;
    constexpr uint32_t kNoDraw = 0x08000000u;
    // The game's own options (its OPTIONS screen's rows), kept in its save data.
    constexpr uint32_t kCoreSavePtr = 0x569B70u;  // cCoreSave *
    constexpr uint32_t kSaveStateBits = 0xBBAu;   // u16; bit 0 = the enemy life gauge hidden
    constexpr uint32_t kSaveSoundMode = 0x170u;   // the saved sound mode
    constexpr uint32_t kSoundMode = 0x76A7A4u;    // the sound mode now
    constexpr uint32_t kSetSoundMode = 0x375700u; // (mode): 0 mono, 1 stereo, 2 Dolby Pro Logic II
    constexpr uint32_t kVibration = 0x5E85F8u;    // u8, 1 = on

    enum class Action : uint8_t
    {
        Presets, Controls, Display, Graphics, Interface, Gameplay, Sound, Patches, Credits, LoadGame, ResetGame, Restore, Exit,
    };
    using Row = options_overlay::Row;
    constexpr Row kPresetsText{"PRESETS", "Pre-configured settings templates for lazy\npeople who don't want to mess around."};
    constexpr Row kControlsText{"CONTROLS",
#ifdef PS2RECOMP_ANDROID
                                "Touch, vibration & input settings."
#else
                                "Camera & input settings."
#endif
    };
    constexpr Row kDisplayText{"DISPLAY",
#ifdef PS2RECOMP_ANDROID
                               "Screen, VSync & frame skip settings."
#else
                               "Window & screen settings."
#endif
    };
    constexpr Row kGraphicsText{"GRAPHICS",
#ifdef PS2RECOMP_ANDROID
                                "Resolution, dynamic scaling & filters."
#else
                                "Rendering & graphics settings."
#endif
    };
    constexpr Row kInterfaceText{"INTERFACE", "HUD options & button prompts."};
    constexpr Row kGameplayText{"GAMEPLAY", "Framerate & optional gameplay enhancements."};
    constexpr Row kSoundText{"SOUND", "Sound mode & volume levels."};
    constexpr Row kPatchesText{"PATCHES", "Enable or disable custom user\npatches grouped by category."};
    constexpr Row kCreditsText{"CREDITS", "Support the project & join the\nPotato Recomp community."};
    constexpr Row kLoadText{"LOAD GAME", "Select a save file and\nrestart the game."};
    constexpr Row kResetText{"RESET GAME", "Return to title screen"};
    constexpr Row kRestoreText{"RESTORE DEFAULTS", "Set every option back to\nits default."};
    constexpr Row kExitText{"EXIT GAME", "Quit game"};
    constexpr const char *kQuitQuestion = "Really? Quit the game?\nWhat are you, chicken?"; // a second confirm quits
    constexpr const char *kResetQuestion = "Would you really like to reset?";              // the game's own
    constexpr const char *kRestoreQuestion = "Set every option back to its default?";

    constexpr Row kPauseText[] = {kPresetsText,  kControlsText, kDisplayText, kGraphicsText, kInterfaceText, kGameplayText,
                                  kSoundText,    kPatchesText,  kCreditsText, kLoadText,     kResetText,     kRestoreText,
                                  kExitText};
    constexpr Action kPauseActions[] = {Action::Presets,  Action::Controls,  Action::Display,   Action::Graphics, Action::Interface,
                                        Action::Gameplay, Action::Sound,     Action::Patches,   Action::Credits,  Action::LoadGame,
                                        Action::ResetGame, Action::Restore,  Action::Exit};
    constexpr Row kTitleText[] = {kPresetsText,  kControlsText, kDisplayText, kGraphicsText, kInterfaceText, kGameplayText,
                                  kSoundText,    kPatchesText,  kCreditsText, kRestoreText,  kExitText};
    constexpr Action kTitleActions[] = {Action::Presets,  Action::Controls, Action::Display, Action::Graphics, Action::Interface,
                                        Action::Gameplay, Action::Sound,    Action::Patches, Action::Credits,  Action::Restore,
                                        Action::Exit};

    struct Kind
    {
        const Row *text;
        const Action *actions;
        int rowCount;
        uint32_t page; // the controller page's layout
        int ids;       // entries by id at +0x80
    };
    constexpr Kind kKinds[2] = {
        {kPauseText, kPauseActions, static_cast<int>(std::size(kPauseText)), 0xE0u, 24},
        {kTitleText, kTitleActions, static_cast<int>(std::size(kTitleText)), 0xC0u, 16},
    };
    constexpr int kPause = 0, kTitle = 1;

    // ---- guest memory and calls --------------------------------------------------------------------------------
    uint8_t *g_ram = nullptr;
    uint8_t *at(uint32_t address) { return g_ram + (address & 0x01FFFFFFu); }
    template <typename T>
    T rd(uint32_t address)
    {
        T v;
        std::memcpy(&v, at(address), sizeof(v));
        return v;
    }
    template <typename T>
    void wr(uint32_t address, T v) { std::memcpy(at(address), &v, sizeof(v)); }
    bool valid(uint32_t address, uint32_t bytes = 4u) { return address >= 0x100000u && address + bytes <= 0x02000000u; }

    void sound(ps2::CpuContext &c, uint16_t id) { callGuest(c, kSePlay, {kSeManager, 0u, id, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u}); }

    uint32_t idEntry(uint32_t self, int id) { return rd<uint32_t>(self + kIds + 4u * static_cast<uint32_t>(id)); }
    void hide(uint32_t entry)
    {
        if (valid(entry, kEntSize))
            wr(entry + kEntFlags, rd<uint32_t>(entry + kEntFlags) | kNoDraw);
    }

    // The backdrop: the full-screen entry at the layout's centre (its alpha is the screen's own fade in and out).
    uint32_t findBackdrop(uint32_t self)
    {
        const uint32_t entries = rd<uint32_t>(self + kLayoutEnt);
        const int32_t count = rd<int32_t>(self + kLayoutEntNum);
        if (!valid(entries) || count <= 0 || count > 256)
            return 0u;
        for (int32_t i = count - 1; i >= 0; --i)
        {
            const uint32_t e = entries + kEntSize * static_cast<uint32_t>(i);
            if (std::abs(rd<float>(e + kEntPosX) - 255.0f) < 2.0f && std::abs(rd<float>(e + kEntPosY) - 223.0f) < 2.0f)
                return e;
        }
        return 0u;
    }

    // How much of the picture the game's fade lets through (1 = all, 0 = black): our screen fades with it.
    float screenFade()
    {
        if ((*at(kFade + 0x1Cu) & 1u) == 0u)
            return 1.0f;
        const uint16_t time = rd<uint16_t>(kFade + 0x18u), count = rd<uint16_t>(kFade + 0x1Au);
        const float from = static_cast<float>(rd<uint32_t>(kFade + 0x10u) >> 24), to = static_cast<float>(rd<uint32_t>(kFade + 0x14u) >> 24);
        const float t = time ? std::min(1.0f, static_cast<float>(count) / static_cast<float>(time)) : 1.0f;
        return 1.0f - std::clamp((from + (to - from) * t) / 128.0f, 0.0f, 1.0f);
    }

    // ---- the settings --------------------------------------------------------------------------------------------
    settings::Values g_values; // read as the screen opens, a change applied at once (or as its row is left)
    const settings::Setting *g_pending = nullptr; // a change applied when the cursor leaves its row (a rebuild)
    std::string g_pendingFrom;
    bool g_saveDirty = false; // slider ticks apply live; disk save flushes on row leave, close, or 300ms idle
    std::chrono::steady_clock::time_point g_saveAt{};
    constexpr auto kSaveDebounce = std::chrono::milliseconds(300);

    void flushSave()
    {
        if (!g_saveDirty)
            return;
        g_saveDirty = false;
        std::lock_guard lock(app::UiLock());
        app::Save();
    }

#ifndef PS2RECOMP_ANDROID
    constexpr const char *kDisplayModes[] = {"fullscreen", "borderless", "window"}; // app::DisplayMode's order
    constexpr const char *kRenderers[] = {"dx11", "dx12", "vulkan"};                // app::Renderer's order
#endif
    constexpr const char *kAspects[] = {"4:3", "16:9", "auto", "16:10", "21:9", "32:9"}; // app::Settings::aspect_mode
    constexpr const char *kPadStyles[] = {"classic", "modern", "tiger"};
    constexpr const char *kSwitchings[] = {"toggle", "brawl", "cam"};
    constexpr const char *kCameraPresets[] = {"ps2", "wider", "widest", "action", "custom"};
    constexpr const char *kMenuButtons[] = {"classic", "western", "japanese"};
    constexpr const char *kSoundModes[] = {"mono", "stereo", "prologic2"};          // the game's 0, 1, 2
    template <size_t N>
    uint32_t indexOf(const char *const (&names)[N], const std::string &value, uint32_t fallback)
    {
        for (size_t i = 0; i < N; ++i)
            if (value == names[i])
                return static_cast<uint32_t>(i);
        return fallback;
    }

    void readValues()
    {
        std::lock_guard lock(app::UiLock());
        const app::Settings &s = app::Get();
        const auto flag = [](bool on) { return std::string(on ? "1" : "0"); };
#ifdef PS2RECOMP_ANDROID
        g_values["Vibration"] = flag(s.rumble);
#else
        g_values["Vibration"] = flag(*at(kVibration) != 0u);
#endif
        g_values["PadStyle"] = kPadStyles[std::min(gh_control_style, 2u)];
        g_values["Switching"] = kSwitchings[std::min(gh_control_switching, 2u)];
        g_values["ModernAuto"] = flag(gh_modern_auto);
        g_values["CameraSpeed"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_cam_yaw_speed)), 40, 400));
        g_values["CameraPitchSpeed"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_cam_pitch_speed)), 20, 250));
        g_values["CameraInvertX"] = flag(gh_cam_invert_x);
        g_values["CameraInvertY"] = flag(gh_cam_invert_y);
        g_values["CameraPreset"] = kCameraPresets[std::min(gh_camera_preset, 4u)];
        g_values["FieldOfView"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_fov)), 50, 200));
        g_values["FightFieldOfView"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_fight_fov)), 50, 200));
        g_values["CameraZoomOut"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_zoom_out)), 0, 100));
        g_values["CameraTilt"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_tilt)), -15, 30));
        g_values["SteadyIdleCamera"] = flag(gh_steady_idle_cam);
        g_values["MenuButtons"] = kMenuButtons[std::min(gh_menu_buttons, 2u)];
        g_values["LeftStickDeadzone"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_left_deadzone * 100.0f)), 0, 50));
        g_values["RightStickDeadzone"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_right_deadzone * 100.0f)), 0, 50));
        g_values["SwapSticks"] = flag(gh_swap_sticks);
        g_values["MashAssist"] = flag(gh_mash_assist);
        g_values["CharacterDetail"] = flag(gh_character_detail);
        {
            static constexpr const char *kSmokeModes[] = {"full", "reduced", "off"};
            g_values["SmokeEffects"] = kSmokeModes[std::min(gh_smoke_effects, 2u)];
        }
        g_values["HudLayout"] = gh_hud_4_3 ? "4:3" : "16:9";
        g_values["SwayBar"] = flag(gh_sway_bar);
        g_values["AspectRatio"] = kAspects[std::min(s.aspect_mode, 5u)];
        g_values["VSync"] = flag(s.vsync);
#ifdef PS2RECOMP_ANDROID
        g_values["TouchControls"] = std::to_string(std::min(s.touch_mode, 2u));
        {
            const int pct = std::clamp(static_cast<int>(std::lround(std::clamp(s.touch_opacity, 0.15f, 1.0f) * 100.0f)), 15, 100);
            g_values["TouchOpacity"] = std::to_string(pct);
        }
        g_values["FloatingStick"] = flag(s.stick_floating);
        g_values["FrameSkip"] = std::to_string(std::min(s.frame_skip, 1u));
        {
            const int rp = std::clamp(static_cast<int>(s.render_percent), 35, 150);
            g_values["RenderResolution"] = std::to_string(rp);
        }
        g_values["DynamicResolution"] = flag(s.dynamic_resolution);
        g_values["FilterMode"] = std::to_string(std::min(s.filter_mode, 3u));
        g_values["AntiAliasing"] = std::to_string(std::min(s.anti_aliasing, 6u));
        g_values["CustomTextures"] = flag(s.custom_textures);
        g_values["DumpTextures"] = flag(s.dump_textures);
        g_values["MaxTextureSize"] = std::to_string(s.texture_max_size == 1024u ? 1024u : (s.texture_max_size == 512u ? 512u : 0u));
        g_values["DebugOverlay"] = std::to_string(std::min(s.debug_overlay, 2u));
        {
            const int vol = std::clamp(static_cast<int>(std::lround(std::clamp(s.audio_volume, 0.0f, 1.0f) * 100.0f)), 0, 100);
            g_values["AudioVolume"] = std::to_string(vol);
        }
        g_values["AudioMute"] = flag(s.audio_muted);
        g_values["AudioOutput"] = std::to_string(std::min(s.audio_output, 3u));
#else
        g_values["DisplayMode"] = kDisplayModes[std::min(static_cast<uint32_t>(s.display_mode), 2u)];
        g_values["GraphicsAPI"] = kRenderers[std::min(static_cast<uint32_t>(s.renderer), 2u)];
        g_values["InternalResolution"] = std::to_string(std::clamp(static_cast<uint32_t>(std::lround(s.resolution_scale)), 1u, 4u));
        g_values["FpsCounter"] = flag(s.debug_overlay != 0u); // SDK debug overlay: 0 off, 1 minimal, 2 full
#endif
        const uint32_t save = rd<uint32_t>(kCoreSavePtr);
        g_values["EnemyLifeGauge"] = flag(!valid(save, kSaveStateBits + 2u) || (rd<uint16_t>(save + kSaveStateBits) & 1u) == 0u);
        g_values["Fps60"] = flag(gh_fps60_setting);
        g_values["StyleSwitching"] = flag(gh_style_switching);
        g_values["StyleSignal"] = flag(gh_style_signal);
        g_values["BuckBreaker"] = flag(gh_buck_breaker);
        g_values["L3Dash"] = flag(gh_l3_dash);
        g_values["SprintTraversal"] = flag(gh_sprint_traversal);
        g_values["BallBusterWomen"] = flag(gh_ball_buster_women);
        g_values["TensionPlacable"] = flag(gh_tension_placable);
        g_values["OffTheCuff"] = flag(gh_off_the_cuff);
        g_values["LiftChairs"] = flag(gh_lift_chairs);
        g_values["RouletteTargetCycle"] = flag(gh_roulette_target_cycle);
        g_values["RouletteInvert"] = flag(gh_roulette_invert);
        g_values["RouletteNoOrbs"] = flag(gh_roulette_no_orbs);
        g_values["RouletteRatchet"] = flag(gh_roulette_ratchet);
        g_values["SkipIntro"] = flag(gh_skip_intro);
        g_values["UnlockHard"] = flag(gh_unlock_hard);
        g_values["NpcPoses"] = flag(gh_npc_poses);
        g_values["Money"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_money * 100.0f)), 85, 130));
        g_values["MenuLayout"] = gh_menu_stretch ? "stretch" : "4:3";
        for (int i = 0; i < cheats::kCount; ++i)
            g_values[cheats::kList[i].id] = flag(cheats::kList[i].on);
        g_values["CheatCostume"] = std::to_string(std::min(cheats::g_costume, 4u));
        g_values["CheatRouletteTimer"] = std::to_string(std::min(cheats::g_roulette_timer, 3u));
        g_values["MusicVolume"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_music_volume * 100.0f)), 0, 100));
        g_values["EffectsVolume"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_effects_volume * 100.0f)), 0, 100));
        g_values["VoicesVolume"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_voices_volume * 100.0f)), 0, 100));
        g_values["SoundMode"] = kSoundModes[std::min(rd<uint32_t>(kSoundMode), 2u)];
    }

    // A changed setting takes effect: the SDK's (saved with its settings) or the game's (in its save data).
    void apply(ps2::CpuContext &c, const settings::Setting &setting, bool saveNow = true, bool applyHost = true)
    {
        const std::string id = setting.id, value = settings::value(g_values, setting);
        const bool on = value == "1";
        const uint32_t save = rd<uint32_t>(kCoreSavePtr);
        if (id == "Vibration")
        {
            *at(kVibration) = on ? 1u : 0u;
#ifdef PS2RECOMP_ANDROID
            std::lock_guard lock(app::UiLock());
            app::Get().rumble = on;
            if (applyHost)
                ps2::android_host::ApplySettings();
            if (saveNow)
                app::Save();
            else
                g_saveDirty = true, g_saveAt = std::chrono::steady_clock::now();
#endif
        }
        else if (id == "EnemyLifeGauge" && valid(save, kSaveStateBits + 2u))
        {
            const uint16_t bits = rd<uint16_t>(save + kSaveStateBits);
            wr<uint16_t>(save + kSaveStateBits, on ? static_cast<uint16_t>(bits & ~1u) : static_cast<uint16_t>(bits | 1u));
        }
        else if (id == "SoundMode")
        {
            const uint32_t mode = indexOf(kSoundModes, value, 1u);
            if (valid(save, kSaveSoundMode + 4u))
                wr(save + kSaveSoundMode, mode);
            callGuest(c, kSetSoundMode, {mode});
        }
#ifndef PS2RECOMP_ANDROID
        else if (id == "GraphicsAPI")
            app::RequestRendererSwitch(static_cast<app::Renderer>(indexOf(kRenderers, value, 1u))); // it saves
#endif
        else
        {
            std::lock_guard lock(app::UiLock());
            app::Settings &s = app::Get();
            if (id == "PadStyle")
            {
                const uint32_t prev = gh_control_style;
                gh_control_style = indexOf(kPadStyles, value, 0u);
                if (prev == 0u && gh_control_style >= 1u && gh_control_switching > 2u)
                    gh_control_switching = 1u;
            }
            else if (id == "Switching")
                gh_control_switching = indexOf(kSwitchings, value, 1u);
            else if (id == "ModernAuto")
                gh_modern_auto = on;
            else if (id == "CameraSpeed")
                gh_cam_yaw_speed = std::clamp(static_cast<float>(std::atoi(value.c_str())), 40.0f, 400.0f);
            else if (id == "CameraPitchSpeed")
                gh_cam_pitch_speed = std::clamp(static_cast<float>(std::atoi(value.c_str())), 20.0f, 250.0f);
            else if (id == "CameraInvertX")
                gh_cam_invert_x = on;
            else if (id == "CameraInvertY")
                gh_cam_invert_y = on;
            else if (id == "CameraPreset")
            {
                const uint32_t idx = indexOf(kCameraPresets, value, 0u);
                gh_camera_apply_preset(idx);
                g_values["FieldOfView"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_fov)), 50, 200));
                g_values["FightFieldOfView"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_fight_fov)), 50, 200));
                g_values["CameraZoomOut"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_zoom_out)), 0, 100));
                g_values["CameraTilt"] = std::to_string(std::clamp(static_cast<int>(std::lround(gh_camera_tilt)), -15, 30));
            }
            else if (id == "FieldOfView")
                gh_camera_fov = std::clamp(static_cast<float>(std::atoi(value.c_str())), 50.0f, 200.0f);
            else if (id == "FightFieldOfView")
                gh_camera_fight_fov = std::clamp(static_cast<float>(std::atoi(value.c_str())), 50.0f, 200.0f);
            else if (id == "CameraZoomOut")
                gh_camera_zoom_out = std::clamp(static_cast<float>(std::atoi(value.c_str())), 0.0f, 100.0f);
            else if (id == "CameraTilt")
                gh_camera_tilt = std::clamp(static_cast<float>(std::atoi(value.c_str())), -15.0f, 30.0f);
            else if (id == "SteadyIdleCamera")
                gh_steady_idle_cam = on;
            else if (id == "SwapSticks")
                gh_swap_sticks = on;
            else if (id == "MenuButtons")
                gh_menu_buttons = indexOf(kMenuButtons, value, 0u);
            else if (id == "LeftStickDeadzone")
                gh_left_deadzone = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 0.50f);
            else if (id == "RightStickDeadzone")
                gh_right_deadzone = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 0.50f);
            else if (id == "MashAssist")
                gh_mash_assist = on;
            else if (id == "CharacterDetail")
                gh_character_detail = on;
            else if (id == "SmokeEffects")
            {
                static constexpr const char *kSmokeModes[] = {"full", "reduced", "off"};
                gh_smoke_effects = indexOf(kSmokeModes, value, 0u);
            }
            else if (id == "HudLayout")
                gh_hud_4_3 = (value == "4:3");
            else if (id == "SwayBar")
                gh_sway_bar = on;
            else if (id == "AspectRatio")
                s.aspect_mode = indexOf(kAspects, value, 2u);
            else if (id == "VSync")
                s.vsync = on;
#ifdef PS2RECOMP_ANDROID
            else if (id == "TouchControls")
                s.touch_mode = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 2));
            else if (id == "TouchOpacity")
                s.touch_opacity = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.15f, 1.0f);
            else if (id == "FloatingStick")
                s.stick_floating = on;
            else if (id == "FrameSkip")
                s.frame_skip = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 1));
            else if (id == "RenderResolution")
                s.render_percent = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 35, 150));
            else if (id == "DynamicResolution")
                s.dynamic_resolution = on;
            else if (id == "FilterMode")
                s.filter_mode = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 3));
            else if (id == "AntiAliasing")
                s.anti_aliasing = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 6));
            else if (id == "CustomTextures")
            {
                const bool changed = (s.custom_textures != on);
                s.custom_textures = on;
                if (changed)
                    ps2::gpu::TextureStore::instance().notify_settings_changed();
            }
            else if (id == "DumpTextures")
                s.dump_textures = on;
            else if (id == "MaxTextureSize")
            {
                const int raw = std::atoi(value.c_str());
                const uint32_t sz = (raw == 1024) ? 1024u : (raw == 512 ? 512u : 0u);
                s.texture_max_size = sz;
                ps2::gpu::TextureStore::instance().set_max_texture_size(sz);
            }
            else if (id == "DebugOverlay")
                s.debug_overlay = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 2));
            else if (id == "AudioVolume")
                s.audio_volume = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 1.0f);
            else if (id == "AudioMute")
                s.audio_muted = on;
            else if (id == "AudioOutput")
                s.audio_output = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 3));
#else
            else if (id == "DisplayMode")
            {
                s.display_mode = static_cast<app::DisplayMode>(indexOf(kDisplayModes, value, 1u));
                app::ApplyDisplay();
            }
            else if (id == "InternalResolution")
                s.resolution_scale = static_cast<float>(std::clamp(static_cast<uint32_t>(std::atoi(value.c_str())), 1u, 4u));
            else if (id == "FpsCounter")
                s.debug_overlay = on ? std::max(s.debug_overlay, 1u) : 0u;
#endif
            else if (id == "Fps60")
                gh_fps60_setting = on;
            else if (id == "StyleSwitching")
                gh_style_switching = on;
            else if (id == "StyleSignal")
                gh_style_signal = on;
            else if (id == "BuckBreaker")
                gh_buck_breaker = on;
            else if (id == "MusicVolume")
                gh_music_volume = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 1.0f);
            else if (id == "EffectsVolume")
                gh_effects_volume = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 1.0f);
            else if (id == "VoicesVolume")
                gh_voices_volume = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.0f, 1.0f);
            else if (id == "L3Dash")
                gh_l3_dash = on;
            else if (id == "SprintTraversal")
                gh_sprint_traversal = on;
            else if (id == "BallBusterWomen")
                gh_ball_buster_women = on;
            else if (id == "TensionPlacable")
                gh_tension_placable = on;
            else if (id == "OffTheCuff")
                gh_off_the_cuff = on;
            else if (id == "LiftChairs")
                gh_lift_chairs = on;
            else if (id == "RouletteTargetCycle")
                gh_roulette_target_cycle = on;
            else if (id == "RouletteInvert")
                gh_roulette_invert = on;
            else if (id == "RouletteNoOrbs")
                gh_roulette_no_orbs = on;
            else if (id == "RouletteRatchet")
                gh_roulette_ratchet = on;
            else if (id == "SkipIntro")
                gh_skip_intro = on;
            else if (id == "UnlockHard")
                gh_unlock_hard = on;
            else if (id == "NpcPoses")
                gh_npc_poses = on;
            else if (id == "Money")
                gh_money = std::clamp(static_cast<float>(std::atoi(value.c_str())) / 100.0f, 0.85f, 1.30f);
            else if (id == "MenuLayout")
                gh_menu_stretch = value == "stretch";
            else if (id == "CheatCostume")
                cheats::g_costume = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 4));
            else if (id == "CheatRouletteTimer")
                cheats::g_roulette_timer = static_cast<uint32_t>(std::clamp(std::atoi(value.c_str()), 0, 3));
            else if (cheats::Cheat *cheat = cheats::find(setting.id))
                cheat->on = on;
#ifdef PS2RECOMP_ANDROID
            if (applyHost)
                ps2::android_host::ApplySettings();
#else
            (void)applyHost;
#endif
            if (saveNow)
                g_saveDirty = false, app::Save();
            else
                g_saveDirty = true, g_saveAt = std::chrono::steady_clock::now();
        }
        LOGI("options: %s = %s", setting.id, value.c_str());
    }

    void flushPending(ps2::CpuContext &c)
    {
        if (const settings::Setting *s = std::exchange(g_pending, nullptr); s && settings::value(g_values, *s) != g_pendingFrom)
            apply(c, *s);
        flushSave();
    }

    bool commit(ps2::CpuContext &c, const settings::Setting &s, const std::string &before, const std::string &value, bool saveNow = true)
    {
        settings::write(g_values, s, value);
        if (!s.applyOnLeave)
            apply(c, s, saveNow);
        else if (g_pending != &s)
            g_pending = &s, g_pendingFrom = before;
        return true;
    }

    // Left / right (dir) or OK on a page's row: ON is on the left; sliders clamp at their ends (no wrap); choices
    // shown in a row stop at their ends, < value > lists go round.
    bool change(ps2::CpuContext &c, const PageData &d, int row, int dir, bool ok)
    {
        if (row < 0 || row >= static_cast<int>(d.rows.size()) || !d.setting[static_cast<size_t>(row)])
            return false;
        const settings::Setting &s = *d.setting[static_cast<size_t>(row)];
        const std::string before = settings::value(g_values, s);
        std::string value;
        bool saveNow = true;
        if (s.kind == settings::Kind::Toggle)
        {
            const bool now = settings::on(g_values, s), next = ok ? !now : dir < 0;
            if (next == now)
                return false;
            value = next ? "1" : "0";
        }
        else if (s.kind == settings::Kind::Slider)
        {
            if (!s.values || s.valueCount <= 0)
                return false;
            const int now = std::atoi(before.c_str());
            const int step = ok ? 1 : dir;
            int target = now;
            if (step < 0)
            {
                for (int i = s.valueCount - 1; i >= 0; --i)
                    if (s.values[i] < now)
                    {
                        target = s.values[i];
                        break;
                    }
            }
            else if (step > 0)
            {
                for (int i = 0; i < s.valueCount; ++i)
                    if (s.values[i] > now)
                    {
                        target = s.values[i];
                        break;
                    }
            }
            if (target == now)
                return false;
            value = std::to_string(target);
            saveNow = false; // apply live; save on row leave, close, or idle debounce
        }
        else
        {
            const int n = s.choiceCount, now = settings::choiceIndex(s, before);
            const bool wrap = ok || n > 3 || s.gameList;
            int next = now < 0 ? (dir < 0 ? n - 1 : 0) : now + (ok ? 1 : dir);
            next = wrap ? (next % n + n) % n : std::clamp(next, 0, n - 1);
            if (next == now)
                return false;
            value = s.choices[next].value;
        }
        return commit(c, s, before, value, saveNow);
    }

    // Whether Left has nowhere further to go on a page's row: a toggle on ON, a slider at its minimum, choices in a row on the first.
    bool atLeftEnd(const PageData &d, int row)
    {
        if (row < 0 || row >= static_cast<int>(d.rows.size()) || d.rows[static_cast<size_t>(row)].header)
            return false;
        const settings::Setting *s = d.setting[static_cast<size_t>(row)];
        if (!s)
            return true;
        if (s->kind == settings::Kind::Toggle)
            return settings::on(g_values, *s);
        if (s->kind == settings::Kind::Slider)
            return !s->values || s->valueCount <= 0 || std::atoi(settings::value(g_values, *s).c_str()) <= s->values[0];
        return !s->gameList && s->choiceCount <= 3 && settings::choiceIndex(*s, settings::value(g_values, *s)) == 0;
    }

    void restoreDefaults(ps2::CpuContext &c)
    {
        g_pending = nullptr;
        bool any = false;
        for (size_t i = 0; i < settings::kSettingCount; ++i)
        {
            const settings::Setting &s = settings::kSettings[i];
            if (settings::value(g_values, s) != s.fallback)
            {
                settings::write(g_values, s, s.fallback);
                apply(c, s, false, false);
                any = true;
            }
        }
        if (any)
        {
#ifdef PS2RECOMP_ANDROID
            std::lock_guard lock(app::UiLock());
            ps2::android_host::ApplySettings();
#endif
            flushSave();
        }
    }

    // ---- the screen ----------------------------------------------------------------------------------------------
    struct Screen
    {
        uint32_t self = 0;
        int row = 0;
        uint32_t backdrop = 0;
        int confirmRow = -1; // asking Yes / No for this row
        bool confirmYes = false;
        bool quitArmed = false; // EXIT confirmed once: a second confirm quits
        bool inPage = false;
        int pageCursor = 0, pageScroll = 0;
        // PRESETS carousel state
        int presetShown = 0, presetFrom = 0, presetDir = 0;
        std::chrono::steady_clock::time_point presetTurnStart{};
        bool presetAsking = false, presetYes = false;
    };
    Screen g_screen[2];
    struct TitleSwitch
    {
        int fromRow = -1, dir = 0;
        std::chrono::steady_clock::time_point start;
    };
    TitleSwitch g_titleSwitch;
    PageData g_page;
    std::vector<const char *> g_creditUrls;
    std::vector<std::string> g_patchRowIds;
    std::vector<bool> g_patchRowEnabled;
    constexpr int kCustomSlot = presets::kCount;
    std::string g_presetPhoto[presets::kCount + 1];
    struct PresetTextCache
    {
        int slot = -1;
        float aspect = 0.0f;
        options_overlay::PresetFit fit;
    };
    PresetTextCache g_presetText[presets::kCount + 1];
    options_overlay::PresetsView g_presetsView;
    options_overlay::Page g_presetsPage{"PRESETS", nullptr, 0};
    constexpr const char *kPresetAskQuestion = "Replace your custom settings?";
    float g_aspect = 16.0f / 9.0f;

    int presetOfSlot(int slot) { return slot >= presets::kCount ? presets::kCustom : slot; }
    int slotOfPreset(int preset) { return preset < 0 ? kCustomSlot : preset; }

    const options_overlay::PresetFit &presetFit(int slot)
    {
        PresetTextCache &t = g_presetText[std::clamp(slot, 0, kCustomSlot)];
        if (t.slot != slot || std::fabs(t.aspect - g_aspect) > 0.001f)
        {
            const presets::Text &text = presets::text(presetOfSlot(slot));
            t.fit = options_overlay::fitPresetText(text.tagline, text.band, g_aspect, presetOfSlot(slot) != presets::kCustom);
            t.slot = slot;
            t.aspect = g_aspect;
        }
        return t.fit;
    }

    void openPresets(Screen &s)
    {
        s.presetShown = slotOfPreset(presets::current(g_values));
        s.presetFrom = s.presetShown;
        s.presetDir = 0;
        s.presetAsking = false;
        s.presetYes = false;
    }

    void buildPresetsView(const Screen &s)
    {
        const int now = presets::current(g_values);
        const int slot = s.inPage ? s.presetShown : slotOfPreset(now);
        const presets::Text &text = presets::text(presetOfSlot(slot));
        const options_overlay::PresetFit &fit = presetFit(slot);
        options_overlay::PresetsView &v = g_presetsView;
        v = options_overlay::PresetsView{};
        v.name = text.title;
        v.art = g_presetPhoto[static_cast<size_t>(std::clamp(slot, 0, kCustomSlot))].c_str();
        v.artAspect = presets::kPhotoAspect;
        v.inUse = (slot == slotOfPreset(now));
        v.tagline = text.tagline;
        v.help = fit.band.c_str();
        v.helpCap = fit.bandCap;
        v.taglineCap = fit.taglineCap;
        v.asking = s.inPage && s.presetAsking;
        v.yes = s.presetYes;
        v.question = kPresetAskQuestion;
        if (s.inPage && s.presetDir != 0)
        {
            const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - s.presetTurnStart).count() /
                            options_overlay::kPresetTurnSeconds;
            if (t < 1.0f)
            {
                const int from = std::clamp(s.presetFrom, 0, kCustomSlot);
                v.fromName = presets::text(presetOfSlot(from)).title;
                v.fromArt = g_presetPhoto[static_cast<size_t>(from)].c_str();
                v.turnDir = s.presetDir;
                v.turnT = std::max(t, 0.0f);
            }
        }
    }

    void applyPreset(ps2::CpuContext &c, int preset)
    {
        const auto changed = presets::write(g_values, preset);
        for (const settings::Setting *st : changed)
        {
            if (st)
                apply(c, *st, false, false);
        }
        if (!changed.empty())
        {
#ifdef PS2RECOMP_ANDROID
            {
                std::lock_guard lock(app::UiLock());
                ps2::android_host::ApplySettings();
            }
#endif
            g_saveDirty = true;
            flushSave();
        }
        readValues();
    }

    void preparePresetPhotos()
    {
        ps2::Runtime *rt = app::ActiveRuntime();
        if (!rt || !rt->iso || !rt->iso->is_open())
            return;
        auto afsOpt = rt->iso->find_file("_DATA.AFS");
        auto fstOpt = rt->iso->find_file("GODHAND.FST");
        if (!afsOpt || !fstOpt || fstOpt->size < 16u || fstOpt->size > 8u * 1024u * 1024u)
            return;

        auto le32 = [](const std::vector<uint8_t> &b, size_t o) -> uint32_t {
            if (o + 4u > b.size())
                return 0u;
            return static_cast<uint32_t>(b[o]) | (static_cast<uint32_t>(b[o + 1]) << 8) |
                   (static_cast<uint32_t>(b[o + 2]) << 16) | (static_cast<uint32_t>(b[o + 3]) << 24);
        };

        std::vector<uint8_t> head(8u);
        if (rt->iso->read_file_bytes(*afsOpt, 0u, head.data(), 8u) != 8u || std::memcmp(head.data(), "AFS", 3) != 0)
            return;
        const uint32_t afsCount = le32(head, 4u);
        if (afsCount == 0u || afsCount > 100000u)
            return;

        std::vector<uint8_t> toc(16u + 8u * static_cast<size_t>(afsCount));
        if (rt->iso->read_file_bytes(*afsOpt, 0u, toc.data(), toc.size()) != toc.size())
            return;

        std::vector<uint8_t> fst(fstOpt->size);
        if (rt->iso->read_file_bytes(*fstOpt, 0u, fst.data(), fst.size()) != fst.size() ||
            std::memcmp(fst.data(), "FST", 3) != 0)
            return;
        const uint32_t stringsOff = le32(fst, 8u), entriesOff = le32(fst, 12u);
        if (stringsOff > fst.size() || entriesOff > fst.size() || stringsOff > entriesOff)
            return;

        auto lowerStr = [](std::string s) {
            for (char &ch : s)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        };
        auto nameAt = [&](uint32_t o) {
            std::string s;
            for (size_t i = stringsOff + o; i < entriesOff && fst[i] != 0u; ++i)
                s.push_back(static_cast<char>(fst[i]));
            return s;
        };
        std::map<std::string, uint32_t> paths;
        std::function<void(uint32_t, const std::string &, int)> walk = [&](uint32_t o, const std::string &prefix, int depth) {
            if (depth > 16)
                return;
            for (;; o += 12u)
            {
                const size_t at = entriesOff + o;
                if (at + 12u > fst.size())
                    return;
                const uint8_t type = fst[at];
                const uint32_t name = le32(fst, at + 4u), val = le32(fst, at + 8u);
                if (type == 3u)
                    return;
                const std::string p = prefix.empty() ? nameAt(name) : prefix + "/" + nameAt(name);
                if (type == 1u)
                    walk(val, p, depth + 1);
                else if (type == 2u)
                    paths[lowerStr(p)] = val;
                else
                    return;
            }
        };
        walk(0u, {}, 0);

        int loaded = 0;
        std::string firstFail;
        for (int slot = 0; slot <= kCustomSlot; ++slot)
        {
            const presets::Text &pt = presets::text(presetOfSlot(slot));
            const std::string discPath = presets::photoPath(pt.photo);
            const auto it = paths.find(discPath);
            if (it == paths.end() || it->second >= afsCount)
            {
                if (firstFail.empty())
                    firstFail = discPath + " missing in FST";
                continue;
            }
            const uint32_t off = le32(toc, 8u + 8u * it->second);
            const uint32_t sz = le32(toc, 12u + 8u * it->second);
            if (sz < 0x40u || sz > 4u * 1024u * 1024u)
            {
                if (firstFail.empty())
                    firstFail = discPath + " bad toc sz=" + std::to_string(sz);
                continue;
            }
            std::vector<uint8_t> tm2(sz);
            const size_t got = rt->iso->read_file_bytes(*afsOpt, off, tm2.data(), sz);
            if (got != sz)
            {
                if (firstFail.empty())
                {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf), "%s short read %zu/%u at afs_off=0x%08X",
                                  discPath.c_str(), got, sz, off);
                    firstFail = buf;
                }
                continue;
            }
            int w = 0, h = 0;
            std::vector<uint8_t> rgba;
            if (!presets::decodePhoto(tm2, w, h, rgba))
            {
                if (firstFail.empty())
                {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf), "%s bad TIM2 magic=%02X%02X%02X%02X at afs_off=0x%08X",
                                  discPath.c_str(), tm2[0], tm2[1], tm2[2], tm2[3], off);
                    firstFail = buf;
                }
                continue;
            }
            const std::string key = "preset_photo_" + std::to_string(pt.photo);
            screen_draw::wantRgba(key, w, h, std::move(rgba));
            g_presetPhoto[static_cast<size_t>(slot)] = key;
            ++loaded;
        }
        LOGR("options: decoded %d/%d preset Olivia photos from disc", loaded, kCustomSlot + 1);

        // Quick _DATA.AFS integrity probe for pl/pl00.dat (Gene's model/moveset) when preset photos fail
        // or to catch corrupted/incomplete ISOs early in bug reports.
        bool pl00Ok = false;
        std::string pl00Diag = "missing in FST";
        if (const auto pit = paths.find("pl/pl00.dat"); pit != paths.end() && pit->second < afsCount)
        {
            const uint32_t poff = le32(toc, 8u + 8u * pit->second);
            const uint32_t psz = le32(toc, 12u + 8u * pit->second);
            uint8_t phdr[8]{};
            const size_t pgot = (psz >= 16u) ? rt->iso->read_file_bytes(*afsOpt, poff, phdr, 8u) : 0u;
            if (pgot == 8u)
            {
                const uint32_t pcnt = static_cast<uint32_t>(phdr[0]) | (static_cast<uint32_t>(phdr[1]) << 8) |
                                      (static_cast<uint32_t>(phdr[2]) << 16) | (static_cast<uint32_t>(phdr[3]) << 24);
                const uint32_t pfirst = static_cast<uint32_t>(phdr[4]) | (static_cast<uint32_t>(phdr[5]) << 8) |
                                        (static_cast<uint32_t>(phdr[6]) << 16) | (static_cast<uint32_t>(phdr[7]) << 24);
                pl00Ok = (pcnt > 0u && pcnt <= 0x10000u && pfirst >= 4u + 4u * pcnt && pfirst < psz);
                char buf[128];
                std::snprintf(buf, sizeof(buf), "%s(cnt=0x%X first=0x%X off=0x%08X sz=%u)",
                              pl00Ok ? "ok" : "bad", pcnt, pfirst, poff, psz);
                pl00Diag = buf;
            }
            else
            {
                char buf[128];
                std::snprintf(buf, sizeof(buf), "short-read(%zu/8 off=0x%08X sz=%u)", pgot, poff, psz);
                pl00Diag = buf;
            }
        }
        if (loaded < kCustomSlot + 1 || !pl00Ok)
        {
            LOGE("iso-check: _DATA.AFS mismatch/corruption (olivia=%d/%d [%s], pl00=%s, afs_lsn=%u afs_sz=%u fst_lsn=%u fst_sz=%u cnt=%u)",
                 loaded, kCustomSlot + 1, firstFail.empty() ? "ok" : firstFail.c_str(), pl00Diag.c_str(),
                 afsOpt->lsn, afsOpt->size, fstOpt->lsn, fstOpt->size, afsCount);
        }
    }

    Screen &screenOf(int kind, uint32_t self)
    {
        Screen &s = g_screen[kind];
        if (s.self != self)
            s = Screen{self};
        return s;
    }

    struct CreditLink
    {
        const char *section;
        const char *label;
        const char *help;
        const char *url;
    };
    constexpr CreditLink kCredits[] = {
        {"SUPPORT", "DONATE (SOCIABUZZ)", "Support Potato Recomp development.\nhttps://sociabuzz.com/chizuui/tribe",
         "https://sociabuzz.com/chizuui/tribe"},
        {"COMMUNITY", "DISCORD POTATO RECOMP", "Join the Potato Recomp Discord server.\nhttps://discord.gg/QUMGWeJDbr",
         "https://discord.gg/QUMGWeJDbr"},
        {"COMMUNITY", "TELEGRAM CHAT", "Indonesia Recomp Community group chat.\nhttps://t.me/indonesiarecompcomunity",
         "https://t.me/indonesiarecompcomunity"},
        {"COMMUNITY", "TELEGRAM CHANNEL", "Official Potato Recomp news & releases.\nhttps://t.me/potatorecomp",
         "https://t.me/potatorecomp"},
        {"CREDITS", "GOD HAND: REARMED (ORIGINAL)",
         "Original PC recomp project whose 60 FPS & gameplay features were adapted here.\nhttps://github.com/God-Hand-Rearmed/God-Hand-Rearmed",
         "https://github.com/God-Hand-Rearmed/God-Hand-Rearmed"},
    };

    void buildCreditsPage(PageData &d)
    {
        d = PageData{};
        g_creditUrls.clear();
        d.name = "CREDITS";
        const char *section = nullptr;
        for (const CreditLink &link : kCredits)
        {
            if (!section || std::strcmp(section, link.section) != 0)
            {
                section = link.section;
                options_overlay::PageRow header;
                header.name = section;
                header.header = true;
                d.rows.push_back(header);
                d.setting.push_back(nullptr);
                g_creditUrls.push_back(nullptr);
            }
            options_overlay::PageRow row;
            row.name = link.label;
            row.help = link.help;
            d.choiceLists.push_back({"OPEN"});
            row.choices = d.choiceLists.back().data();
            row.choiceCount = 1;
            row.choice = 0;
            d.rows.push_back(row);
            d.setting.push_back(nullptr);
            g_creditUrls.push_back(link.url);
        }
        d.page.name = d.name.c_str();
        d.page.rows = d.rows.data();
        d.page.rowCount = static_cast<int>(d.rows.size());
    }

    void buildPatchesPage(PageData &d)
    {
        d = PageData{};
        g_patchRowIds.clear();
        g_patchRowEnabled.clear();
        d.name = "PATCHES";

        const auto patches = app::user_patches::Snapshot();
        const auto cats = app::user_patches::Categories();
        if (patches.empty())
        {
            options_overlay::PageRow header;
            header.name = "CUSTOM PATCHES";
            header.header = true;
            d.rows.push_back(header);
            d.setting.push_back(nullptr);
            g_patchRowIds.emplace_back();
            g_patchRowEnabled.push_back(false);

            options_overlay::PageRow row;
            row.name = "NO PATCHES YET";
#ifdef PS2RECOMP_ANDROID
            row.help = "Add or import .pnach patches in\nthe Settings sidebar > Patches tab.";
#else
            row.help = "Add or import .pnach patches in\nthe F10 Settings menu > Patches.";
#endif
            d.choiceLists.push_back({"EMPTY"});
            row.choices = d.choiceLists.back().data();
            row.choiceCount = 1;
            row.choice = 0;
            d.rows.push_back(row);
            d.setting.push_back(nullptr);
            g_patchRowIds.emplace_back();
            g_patchRowEnabled.push_back(false);
        }
        else
        {
            for (const auto &cat : cats)
            {
                options_overlay::PageRow header;
                header.name = d.keep(options_pages::upper(cat.c_str()));
                header.header = true;
                d.rows.push_back(header);
                d.setting.push_back(nullptr);
                g_patchRowIds.emplace_back();
                g_patchRowEnabled.push_back(false);

                for (const auto &p : patches)
                {
                    if (p.category != cat)
                        continue;
                    options_overlay::PageRow row;
                    row.name = d.keep(options_pages::upper(p.name.c_str()));
                    std::string help = "Category: " + p.category + "  |  " + std::to_string(p.op_count) + " line(s)\n"
                                       "Toggle live without restarting.";
                    row.help = d.keep(std::move(help));
                    d.choiceLists.push_back({"ON", "OFF"});
                    row.choices = d.choiceLists.back().data();
                    row.choiceCount = 2;
                    row.choice = p.enabled ? 0 : 1;
                    d.rows.push_back(row);
                    d.setting.push_back(nullptr);
                    g_patchRowIds.push_back(p.id);
                    g_patchRowEnabled.push_back(p.enabled);
                }
            }
        }
        d.page.name = d.name.c_str();
        d.page.rows = d.rows.data();
        d.page.rowCount = static_cast<int>(d.rows.size());
    }

    bool isCategory(Action a) { return a <= Action::Credits; }
    settings::Tab tabOf(Action a) { return static_cast<settings::Tab>(static_cast<int>(a) - 1); } // Controls..Sound match Tabs 0..5
    void buildPage(PageData &d, Action a)
    {
        if (a == Action::Presets)
            d = PageData{};
        else if (a == Action::Patches)
            buildPatchesPage(d);
        else if (a == Action::Credits)
            buildCreditsPage(d);
        else
            options_pages::buildPage(d, tabOf(a), g_values, g_aspect);
    }
    bool splitView() { return g_aspect >= options_overlay::kSplitAspect; }

    void scrollToCursor(Screen &s, const PageData &d)
    {
        s.pageScroll = std::clamp(s.pageScroll, 0, std::max(static_cast<int>(d.rows.size()) - 1, 0));
        if (s.pageCursor < s.pageScroll)
        {
            s.pageScroll = s.pageCursor;
            if (s.pageScroll > 0 && d.rows[static_cast<size_t>(s.pageScroll - 1)].header)
                --s.pageScroll; // a header right above the first option stays in view with it
        }
        while (s.pageScroll < s.pageCursor && s.pageCursor >= s.pageScroll + options_overlay::pageRowsShown(d.page, s.pageScroll))
            ++s.pageScroll;
    }

    void enterPage(ps2::CpuContext &c, int kind, Screen &s)
    {
        const Action a = kKinds[kind].actions[s.row];
        if (!isCategory(a))
            return;
        if (a == Action::Presets)
        {
            openPresets(s);
            s.inPage = true;
            sound(c, kSeOk);
            return;
        }
        buildPage(g_page, a);
        const int first = firstOption(g_page);
        if (first < 0)
            return;
        s.inPage = true;
        s.pageCursor = first;
        s.pageScroll = 0;
        sound(c, kSeOk);
    }

    // L1 / R1 in an open page: the neighbouring category's (none past the ends).
    void switchCategory(ps2::CpuContext &c, int kind, Screen &s, int step)
    {
        const Kind &k = kKinds[kind];
        const int next = s.row + step;
        if (next < 0 || next >= k.rowCount || !isCategory(k.actions[next]))
            return;
        g_titleSwitch = TitleSwitch{s.row, step, std::chrono::steady_clock::now()};
        s.row = next;
        if (k.actions[s.row] == Action::Presets)
        {
            openPresets(s);
        }
        else
        {
            buildPage(g_page, k.actions[s.row]);
            s.pageCursor = std::max(firstOption(g_page), 0);
            s.pageScroll = 0;
        }
        sound(c, kSeBack); // the swoosh, as left / right on the title screen
    }

    void presetsInput(ps2::CpuContext &c, int kind, Screen &s, uint64_t pressed, uint64_t repeat)
    {
        const int now = presets::current(g_values);
        if (s.presetAsking)
        {
            if ((pressed & (kOk | kCancel)) == kCancel || ((pressed & kOk) && !s.presetYes))
            {
                s.presetAsking = false;
                sound(c, kSeBack);
            }
            else if (pressed & kOk)
            {
                s.presetAsking = false;
                sound(c, kSeOk);
                applyPreset(c, presetOfSlot(s.presetShown));
            }
            else if ((repeat & kLeft) && !s.presetYes)
            {
                s.presetYes = true;
                sound(c, kSeMove);
            }
            else if ((repeat & kRight) && s.presetYes)
            {
                s.presetYes = false;
                sound(c, kSeMove);
            }
            return;
        }
        if ((pressed & kCancel) && !(pressed & kOk))
        {
            s.inPage = false;
            sound(c, kSeBack);
            return;
        }
        const uint16_t pad = rd<uint16_t>(kPadPressed);
        if (pad & (kPadL1 | kPadR1))
        {
            switchCategory(c, kind, s, (pad & kPadR1) ? 1 : -1);
            return;
        }
        const int slots = (now == presets::kCustom) ? (kCustomSlot + 1) : presets::kCount;
        if (s.presetShown >= slots)
            s.presetShown = 0;
        const int dir = (repeat & kLeft) ? -1 : (repeat & kRight) ? 1 : 0;
        if (dir != 0)
        {
            s.presetFrom = s.presetShown;
            s.presetShown = ((s.presetShown + dir) % slots + slots) % slots;
            s.presetDir = dir;
            s.presetTurnStart = std::chrono::steady_clock::now();
            sound(c, kSeMove);
        }
        else if (pressed & kOk)
        {
            if (s.presetShown == slotOfPreset(now))
                return;
            sound(c, kSeOk);
            if (now == presets::kCustom)
            {
                s.presetAsking = true;
                s.presetYes = false;
            }
            else
            {
                applyPreset(c, presetOfSlot(s.presetShown));
            }
        }
    }

    void pageInput(ps2::CpuContext &c, int kind, Screen &s, uint64_t pressed, uint64_t repeat)
    {
        const int row = s.row, cursor = s.pageCursor;
        const Kind &k = kKinds[kind];
        if (k.actions[s.row] == Action::Presets)
        {
            presetsInput(c, kind, s, pressed, repeat);
            return;
        }
        buildPage(g_page, k.actions[s.row]);
        if (firstOption(g_page) < 0)
            s.inPage = false;
        else if (s.pageCursor >= static_cast<int>(g_page.rows.size()) || g_page.rows[static_cast<size_t>(s.pageCursor)].header)
            s.pageCursor = firstOption(g_page); // a sub-option above went away
        const uint16_t pad = rd<uint16_t>(kPadPressed);
        if (!s.inPage)
        {
        }
        else if ((pressed & kCancel) && !(pressed & kOk))
        {
            s.inPage = false;
            sound(c, kSeBack);
        }
        else if (pad & (kPadL1 | kPadR1))
            switchCategory(c, kind, s, (pad & kPadR1) ? 1 : -1);
        else if (repeat & (kUp | kDown))
        {
            const int move = (repeat & kUp) ? -1 : 1;
            int next = nextOption(g_page, s.pageCursor, move); // round from the last option to the first and back
            if (next < 0)
                next = move > 0 ? firstOption(g_page) : nextOption(g_page, static_cast<int>(g_page.rows.size()), -1);
            if (next >= 0 && next != s.pageCursor)
            {
                s.pageCursor = next;
                sound(c, kSeMove);
            }
        }
        else if (k.actions[s.row] == Action::Patches)
        {
            const bool validPatchRow = s.pageCursor >= 0 &&
                                       static_cast<size_t>(s.pageCursor) < g_patchRowIds.size() &&
                                       !g_patchRowIds[static_cast<size_t>(s.pageCursor)].empty();
            if (validPatchRow)
            {
                const std::string &pid = g_patchRowIds[static_cast<size_t>(s.pageCursor)];
                const bool nowOn = g_patchRowEnabled[static_cast<size_t>(s.pageCursor)];
                if ((pressed & kOk) && !(pressed & kCancel))
                {
                    if (app::user_patches::SetEnabled(pid, !nowOn))
                        sound(c, kSeMove);
                }
                else if ((pressed & kLeft) && splitView() && nowOn)
                {
                    s.inPage = false;
                    sound(c, kSeBack);
                }
                else if ((repeat & kLeft) && !nowOn)
                {
                    if (app::user_patches::SetEnabled(pid, true))
                        sound(c, kSeMove);
                }
                else if ((repeat & kRight) && nowOn)
                {
                    if (app::user_patches::SetEnabled(pid, false))
                        sound(c, kSeMove);
                }
            }
            else if ((pressed & kLeft) && splitView())
            {
                s.inPage = false;
                sound(c, kSeBack);
            }
        }
        else if (k.actions[s.row] == Action::Credits && (pressed & kOk) && !(pressed & kCancel))
        {
            if (s.pageCursor >= 0 && static_cast<size_t>(s.pageCursor) < g_creditUrls.size() &&
                g_creditUrls[static_cast<size_t>(s.pageCursor)])
            {
                sound(c, kSeOk);
                app::OpenUrl(g_creditUrls[static_cast<size_t>(s.pageCursor)]);
            }
        }
        else if ((pressed & kOk) && change(c, g_page, s.pageCursor, 1, true))
            sound(c, kSeMove);
        else if ((pressed & kLeft) && splitView() && atLeftEnd(g_page, s.pageCursor))
        {
            s.inPage = false; // Left at the row's left end: back to the list
            sound(c, kSeBack);
        }
        else if (((repeat & kLeft) && change(c, g_page, s.pageCursor, -1, false)) ||
                 ((repeat & kRight) && change(c, g_page, s.pageCursor, 1, false)))
            sound(c, kSeMove);
        if (s.inPage)
        {
            buildPage(g_page, k.actions[s.row]); // the change may add or drop sub-options
            if (s.pageCursor >= static_cast<int>(g_page.rows.size()))
                s.pageCursor = std::max(firstOption(g_page), 0);
            scrollToCursor(s, g_page);
        }
        if (!s.inPage || s.row != row || s.pageCursor != cursor)
            flushPending(c);
    }

    void act(ps2::CpuContext &c, int kind, Screen &s)
    {
        const Action a = kKinds[kind].actions[s.row];
        if (isCategory(a))
            return enterPage(c, kind, s); // with its own sound
        sound(c, kSeOk);
        switch (a)
        {
        case Action::LoadGame:
            wr(s.self + kResult, kResultLoad);
            break;
        case Action::ResetGame:
        case Action::Restore: // Yes / No first, No selected
            s.confirmRow = s.row;
            s.confirmYes = false;
            break;
        default: // EXIT: the first confirm asks; a second quits
            s.quitArmed = true;
            break;
        }
    }

    void confirm(ps2::CpuContext &c, int kind, Screen &s, uint64_t pressed, uint64_t repeat)
    {
        if ((pressed & (kOk | kCancel)) == kCancel || ((pressed & kOk) && !s.confirmYes))
        {
            sound(c, kSeBack);
            s.confirmRow = -1;
        }
        else if (pressed & kOk)
        {
            sound(c, kSeOk);
            if (kKinds[kind].actions[s.confirmRow] == Action::ResetGame)
                wr(s.self + kResult, kResultReset);
            else
                restoreDefaults(c);
            s.confirmRow = -1;
        }
        else if ((repeat & kLeft) && !s.confirmYes)
            s.confirmYes = true, sound(c, kSeMove);
        else if ((repeat & kRight) && s.confirmYes)
            s.confirmYes = false, sound(c, kSeMove);
    }

    // ---- what is drawn -----------------------------------------------------------------------------------------
    std::string g_dir; // resources/, '/' separated: the overlay builds its paths from it and screen_draw finds them
    std::string res(const char *path) { return g_dir + path; }
    std::string g_confirmArt[2], g_cancelArt, g_l1Art, g_r1Art;
    std::vector<screen::Item> g_items;
    std::string g_strings;

    float windowAspect()
    {
        const app::Mode m = app::WindowSize();
        return m.width && m.height ? static_cast<float>(m.width) / static_cast<float>(m.height) : 16.0f / 9.0f;
    }

    void sendOverlay(int kind, Screen &s, float backdrop, float fade)
    {
        const Kind &k = kKinds[kind];
        options_overlay::View view;
        view.aspect = g_aspect;
        view.fade = backdrop * fade;
        view.pause = kind == kPause;
        view.rows = k.text;
        view.rowCount = k.rowCount;
        view.cursor = s.row;
        view.confirmRow = s.confirmRow;
        view.confirmYes = s.confirmYes;
        view.helpOverride = s.quitArmed ? kQuitQuestion : nullptr;
        if (s.confirmRow >= 0)
            view.question = k.actions[s.confirmRow] == Action::ResetGame ? kResetQuestion : kRestoreQuestion;
        if (isCategory(k.actions[s.row]))
        {
            if (k.actions[s.row] == Action::Presets)
            {
                buildPresetsView(s);
                view.page = &g_presetsPage;
                view.presets = &g_presetsView;
                view.inPage = s.inPage;
            }
            else
            {
                buildPage(g_page, k.actions[s.row]);
                view.page = &g_page.page;
                view.inPage = s.inPage;
                view.pageCursor = s.inPage ? s.pageCursor : -1;
                view.pageScroll = s.inPage ? s.pageScroll : 0;
            }
        }
        // Button prompt hints match the active Menu Controls style (0 Classic, 1 Western, 2 Japanese).
        if (gh_menu_buttons == 1u)
        {
            view.confirmHint.art[0] = g_confirmArt[0].c_str();
            view.confirmHint.art[1] = nullptr;
            view.cancelHint.art[0] = g_confirmArt[1].c_str();
        }
        else if (gh_menu_buttons == 2u)
        {
            view.confirmHint.art[0] = g_confirmArt[1].c_str();
            view.confirmHint.art[1] = nullptr;
            view.cancelHint.art[0] = g_confirmArt[0].c_str();
        }
        else
        {
            view.confirmHint.art[0] = g_confirmArt[0].c_str();
            view.confirmHint.art[1] = g_confirmArt[1].c_str();
            view.cancelHint.art[0] = g_cancelArt.c_str();
        }
        view.confirmHint.word = "Confirm";
        view.cancelHint.word = "Cancel";
        if (s.inPage && g_titleSwitch.dir != 0 && g_titleSwitch.fromRow >= 0 && g_titleSwitch.fromRow < k.rowCount)
        {
            const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - g_titleSwitch.start).count() /
                            options_overlay::kTitleSwitchSeconds;
            if (t < 1.0f)
            {
                view.titleFrom = k.text[g_titleSwitch.fromRow].name;
                view.titleDir = g_titleSwitch.dir;
                view.titleT = t;
            }
            else
                g_titleSwitch = TitleSwitch{};
        }
        if (s.inPage)
        {
            if (s.row > 0 && isCategory(k.actions[s.row - 1]))
                view.prevHint.art[0] = g_l1Art.c_str(), view.prevHint.word = k.text[s.row - 1].name;
            if (s.row + 1 < k.rowCount && isCategory(k.actions[s.row + 1]))
                view.nextHint.art[0] = g_r1Art.c_str(), view.nextHint.word = k.text[s.row + 1].name;
        }
        options_overlay::build(view, g_items, g_strings);
        // The wall comes in with the screen's backdrop and goes dark with the game's fades.
        screen_draw::set(g_items, g_strings, backdrop, fade);
    }

    // ---- the screen's functions (vtable entries 2..6) -----------------------------------------------------------
    int8_t mode(uint32_t self) { return static_cast<int8_t>(*at(self + kMode)); }

    template <int N>
    void open(ps2::CpuContext &c, void (*original)(ps2::CpuContext &))
    {
        const uint32_t self = c.gpr[4].u32[0];
        g_ram = c.rdram;
        original(c);
        g_screen[N] = Screen{self};
        g_titleSwitch = TitleSwitch{};
        readValues();
        LOGR("options: the %s OPTIONS screen opened", N == kPause ? "pause" : "title");
    }

    template <int N>
    void close(ps2::CpuContext &c, void (*original)(ps2::CpuContext &))
    {
        flushPending(c); // closed on a row with a change waiting
        screen_draw::clear();
        g_screen[N] = Screen{};
        original(c);
    }

    // The pad: ours in the list (mode 0), the game's in its own modes.
    template <int N>
    void move(ps2::CpuContext &c, void (*original)(ps2::CpuContext &))
    {
        const uint32_t self = c.gpr[4].u32[0];
        g_ram = c.rdram;
        if (mode(self) != 0)
            return original(c);
        Screen &s = screenOf(N, self);
        const Kind &k = kKinds[N];
        const uint64_t pressed = rd<uint64_t>(kCommand), repeat = rd<uint64_t>(kCommandRepeat);
        if (s.quitArmed)
        {
            if ((pressed & kOk) && !(pressed & kCancel) && k.actions[s.row] == Action::Exit)
            {
                LOGR("options: Quit game");
                app::RequestExit();
                return;
            }
            if (pressed & kCancel)
            {
                sound(c, kSeBack);
                s.quitArmed = false;
                return;
            }
            if (pressed || (repeat & (kUp | kDown)))
                s.quitArmed = false;
        }
        if ((pressed & (kOk | kStart)) == kStart)
        {
            sound(c, kSeBack);
            wr(self + kResult, kResultClose);
        }
        else if (s.confirmRow >= 0)
            confirm(c, N, s, pressed, repeat);
        else if (s.inPage)
            pageInput(c, N, s, pressed, repeat);
        else if (pressed & kOk)
            act(c, N, s);
        else if (pressed & kCancel)
        {
            sound(c, kSeBack);
            wr(self + kResult, kResultBack);
        }
        else if ((pressed & kRight) && splitView() && isCategory(k.actions[s.row]))
            enterPage(c, N, s); // the page beside the list
        else if ((repeat & (kUp | kDown)) && k.rowCount > 1)
        {
            s.row = (s.row + ((repeat & kUp) ? k.rowCount - 1 : 1)) % k.rowCount; // round from the last to the first
            sound(c, kSeMove);
        }
    }

    // What is shown: in the list only the backdrop (the game's rows hidden), then the layouts move as the game's do.
    template <int N>
    void update(ps2::CpuContext &c, void (*original)(ps2::CpuContext &))
    {
        const uint32_t self = c.gpr[4].u32[0];
        g_ram = c.rdram;
        if (mode(self) != 0)
            return original(c);
        Screen &s = screenOf(N, self);
        if (s.backdrop == 0u)
            s.backdrop = findBackdrop(self);
        for (int id = 0; id < kKinds[N].ids; ++id)
            hide(idEntry(self, id));
        callGuest(c, kIdMove, {self + kKinds[N].page});
        callGuest(c, kIdMove, {self});
    }

    template <int N>
    void draw(ps2::CpuContext &c, void (*original)(ps2::CpuContext &))
    {
        const uint32_t self = c.gpr[4].u32[0];
        g_ram = c.rdram;
        if (mode(self) != 0)
        {
            screen_draw::clear();
            return original(c);
        }
        Screen &s = screenOf(N, self);
        if (s.backdrop == 0u)
            s.backdrop = findBackdrop(self);
        hud::claimOwnScreen(); // laid out for the window: no narrowing, no 4:3 picture
        callGuest(c, kIdTrans, {self});
        g_aspect = std::clamp(windowAspect(), 1.0f, 4.0f);
        const float backdrop = valid(s.backdrop, kEntSize) ? static_cast<float>(*at(s.backdrop + kEntColour + 3u)) / 128.0f : 1.0f;
        if (g_saveDirty && std::chrono::steady_clock::now() - g_saveAt >= kSaveDebounce)
            flushSave();
#ifdef PS2RECOMP_ANDROID
        if (!g_pending && !g_saveDirty)
            readValues(); // stay synced if the Android sidebar menu was edited while paused here
#endif
        sendOverlay(N, s, std::min(backdrop, 1.0f), screenFade());
    }
}

// The pause menu's OPTIONS screen (cSubScrOption) and the title screen's (cSubScrOptionT).
EE_FUNC(sub_00166638) { open<kPause>(ctx, __imp__sub_00166638); }
EE_FUNC(sub_00166730) { close<kPause>(ctx, __imp__sub_00166730); }
EE_FUNC(sub_00166780) { update<kPause>(ctx, __imp__sub_00166780); }
EE_FUNC(sub_00166BB8) { move<kPause>(ctx, __imp__sub_00166BB8); }
EE_FUNC(sub_00166B60) { draw<kPause>(ctx, __imp__sub_00166B60); }
EE_FUNC(sub_001673D0) { open<kTitle>(ctx, __imp__sub_001673D0); }
EE_FUNC(sub_001674C8) { close<kTitle>(ctx, __imp__sub_001674C8); }
EE_FUNC(sub_00167518) { update<kTitle>(ctx, __imp__sub_00167518); }
EE_FUNC(sub_00167908) { move<kTitle>(ctx, __imp__sub_00167908); }
EE_FUNC(sub_001678B8) { draw<kTitle>(ctx, __imp__sub_001678B8); }

namespace options_screen
{
    void window(void *)
    {
        static bool assets = false;
        if (!assets)
        {
            assets = true;
#ifdef PS2RECOMP_ANDROID
            g_dir.clear(); // bundled directly under APK assets/ (fonts/, options/, prompts/)
#else
            const std::u8string dir = (app::ExeDir() / "resources").generic_u8string() + u8"/";
            g_dir.assign(dir.begin(), dir.end());
#endif
            options_overlay::setAssets(res("fonts/ArchivoNarrow-SemiBold.ttf"), res("fonts/DejaVuSans-Bold.ttf"), res("options"));
            options_overlay::setScrollBar(res("options/scroll_track.png"), res("options/scroll_thumb.png"));
            options_overlay::setSliderFill(res("options/slider_fill.png"));
            // The titles' letters in their full-size canvas (measured from their alpha, the glow left out): where the
            // L1 / R1 hints go beside them.
            struct Letters
            {
                const char *name;
                float left, right;
            };
            constexpr Letters kLetters[] = {{"options", 278.1f, 2188.9f},  {"presets", 258.0f, 2207.0f},  {"controls", 58.0f, 2409.0f},
                                            {"display", 320.1f, 2140.9f},  {"graphics", 116.0f, 2349.0f}, {"interface", 30.0f, 2435.0f},
                                            {"gameplay", 56.0f, 2407.0f},  {"sound", 478.2f, 1990.8f},    {"credits", 295.0f, 2171.0f},
                                            {"patches", 213.0f, 2253.0f}};
            for (const Letters &l : kLetters)
                options_overlay::setTitleLetters(l.name, l.left, l.right);
            g_confirmArt[0] = res("prompts/PS3_Cross.png");
            g_confirmArt[1] = res("prompts/PS3_Circle.png");
            g_cancelArt = res("prompts/PS3_Triangle.png");
            g_l1Art = res("prompts/PS3_L1.png");
            g_r1Art = res("prompts/PS3_R1.png");

            screen_draw::wantFont(res("fonts/ArchivoNarrow-SemiBold.ttf"));
            screen_draw::wantFont(res("fonts/DejaVuSans-Bold.ttf"));
            screen_draw::setBackdrop(res("options/wall.jpg"));
            // Each picture at about the share of the screen's height it is drawn at (no mipmaps: no shimmer smaller).
            constexpr float kTitle = 535.0f / 8.72f / 448.0f;
            for (const char *name : {"options", "presets", "controls", "display", "graphics", "interface", "gameplay", "sound", "patches", "credits"})
            {
                screen_draw::wantPicture(res("options/title_") + name + ".png", kTitle);
                if (std::strcmp(name, "options") != 0)
                    screen_draw::wantPicture(res("options/title_") + name + "_blur.png", kTitle);
            }
            for (const std::string *art : {&g_confirmArt[0], &g_confirmArt[1], &g_cancelArt, &g_l1Art, &g_r1Art})
                screen_draw::wantPicture(*art, 36.0f / 448.0f);
            for (const char *bar : {"options/scroll_track.png", "options/scroll_thumb.png", "options/slider_fill.png"})
                screen_draw::wantPicture(res(bar), 1.0f);
            preparePresetPhotos();
        }
        screen_draw::buildAtlas();
    }

    void pad(input::Pad &p)
    {
        if (!gh_swap_sticks)
            return;
        std::swap(p.lx, p.rx);
        std::swap(p.ly, p.ry);
        // L3 (bit 1) and R3 (bit 2) too
        const uint16_t b = p.buttons;
        p.buttons = static_cast<uint16_t>((b & ~0x0006u) | ((b & 0x0002u) << 1) | ((b & 0x0004u) >> 1));
    }
}
