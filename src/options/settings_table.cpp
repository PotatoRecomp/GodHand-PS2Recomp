#include "settings_table.h"

#include <cctype>
#include <cstring>
#include <iterator>

// God Hand: Rearmed's settings table (GPL-3) cut to the rows this port has: their names, categories and help texts are
// Rearmed's, the values the SDK's (app::Settings) or the game's own options (options_screen.cpp applies them).
namespace kamite::settings
{
    namespace
    {
#ifndef PS2RECOMP_ANDROID
        // The SDK's display modes (app::DisplayMode), in its order.
        constexpr Choice kDisplayModes[] = {{"fullscreen", "Fullscreen", "FULLSCREEN"},
                                            {"borderless", "Borderless", "BORDERLESS"},
                                            {"window", "Window", "WINDOW"}};
#endif
        // The SDK's aspect modes (app::Settings::aspect_mode): 4:3, 16:9, the window's own shape.
        constexpr Choice kAspects[] = {{"4:3", "4:3 (the PS2's)", "4:3"}, {"16:9", "16:9", "16:9"}, {"16:10", "16:10", "16:10"}, {"21:9", "21:9", "21:9"},
                                       {"32:9", "32:9", "32:9"}, {"auto", "Match the screen", "MATCH SCREEN"}};
        constexpr Choice kMenuLayouts[] = {{"4:3", "4:3: as on the PS2, with side bars", "4:3"},
                                           {"stretch", "Stretched to the screen", "STRETCHED"}};
#ifndef PS2RECOMP_ANDROID
        constexpr Choice kVsyncs[] = {{"1", "On", "ON"}, {"0", "Off", "OFF"}};
#endif
#ifdef PS2RECOMP_ANDROID
        constexpr Choice kTouchModes[] = {{"0", "Auto (hides when gamepad used)", "AUTO"},
                                          {"1", "Always On", "ALWAYS ON"},
                                          {"2", "Off", "OFF"}};
        constexpr int kTouchOpacities[] = {15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100};
        constexpr Choice kFrameSkips[] = {{"0", "Off", "OFF"}, {"1", "Auto", "AUTO"}};
        constexpr int kRenderPercents[] = {35,  40,  45,  50,  55,  60,  65,  70,  75,  80,  85,  90,
                                           95,  100, 105, 110, 115, 120, 125, 130, 135, 140, 145, 150};
        constexpr Choice kFilters[] = {{"0", "Nearest", "NEAREST"},
                                       {"1", "Bilinear", "BILINEAR"},
                                       {"2", "CAS", "CAS"},
                                       {"3", "FSR 1", "FSR 1"}};
        constexpr Choice kAntiAliasing[] = {{"0", "Off", "OFF"},
                                            {"1", "FXAA", "FXAA"},
                                            {"2", "SMAA", "SMAA"},
                                            {"3", "MSAA 2X", "MSAA 2X"},
                                            {"4", "MSAA 4X", "MSAA 4X"},
                                            {"5", "MSAA 2X+FXAA", "MSAA 2X+FXAA"},
                                            {"6", "MSAA 4X+SMAA", "MSAA 4X+SMAA"}};
        constexpr Choice kMaxTexSizes[] = {{"0", "Full", "FULL"}, {"1024", "1024", "1024"}, {"512", "512", "512"}};
        constexpr Choice kDebugOverlays[] = {{"0", "Off", "OFF"}, {"1", "Minimal", "MINIMAL"}, {"2", "Full", "FULL"}};
        constexpr int kVolumes[] = {0,  5,  10, 15, 20, 25, 30, 35, 40, 45, 50,
                                    55, 60, 65, 70, 75, 80, 85, 90, 95, 100};
        constexpr Choice kAudioOutputs[] = {{"0", "Auto", "AUTO"},
                                            {"1", "Stereo", "STEREO"},
                                            {"2", "Surround", "SURROUND"},
                                            {"3", "Mono", "MONO"}};
#else
        // The SDK's three renderers (app::Renderer).
        constexpr Choice kGraphicsApis[] = {{"dx12", "Direct3D 12", "DX12"}, {"dx11", "Direct3D 11", "DX11"}, {"vulkan", "Vulkan", "VULKAN"}};
        // The SDK's render scales.
        constexpr Choice kResolutions[] = {{"1", "1x  native (512x448)", "1X"}, {"2", "2x  1024x896", "2X"},
                                           {"3", "3x  1536x1344", "3X"},        {"4", "4x  2048x1792", "4X"}};
#endif
        // The game's own (its OPTIONS > SOUND: 0 mono, 1 stereo, 2 Pro Logic II).
        constexpr Choice kSoundModes[] = {{"mono", "Mono", "MONO"}, {"stereo", "Stereo", "STEREO"},
                                          {"prologic2", "Dolby Pro Logic II", "PRO LOGIC II"}};
        constexpr Choice kCostumes[] = {{"0", "Default (save)", "DEFAULT"},
                                        {"1", "Original", "ORIGINAL"},
                                        {"2", "Devil Hand", "DEVIL HAND"},
                                        {"3", "Karate", "KARATE"},
                                        {"4", "Carnival", "CARNIVAL"}};
        constexpr Choice kRouletteTimers[] = {{"0", "Default (3.4s)", "DEFAULT"},
                                              {"1", "2x Longer", "2X"},
                                              {"2", "3x Longer", "3X"},
                                              {"3", "Unlimited", "UNLIMITED"}};

        constexpr Setting base(const char *id, Tab tab, const char *category, const char *name, const char *description,
                               const char *fallback, Kind kind)
        {
            Setting s;
            s.id = id, s.tab = tab, s.category = category, s.name = name, s.description = description;
            s.fallback = fallback, s.kind = kind, s.live = true;
            return s;
        }
        constexpr Setting toggle(Tab tab, const char *category, const char *name, const char *description, const char *id, bool on)
        {
            return base(id, tab, category, name, description, on ? "1" : "0", Kind::Toggle);
        }
        template <size_t N>
        constexpr Setting choice(Tab tab, const char *category, const char *name, const char *description, const char *id,
                                 const char *fallback, const Choice (&choices)[N])
        {
            Setting s = base(id, tab, category, name, description, fallback, Kind::Choice);
            s.choices = choices, s.choiceCount = static_cast<int>(N);
            return s;
        }
        constexpr Setting gameList(Setting s) { return s.gameList = true, s; }
#ifdef PS2RECOMP_ANDROID
        template <size_t N>
        constexpr Setting slider(Tab tab, const char *category, const char *name, const char *description, const char *id,
                                 const char *fallback, const int (&values)[N], const char *unit = "%")
        {
            Setting s = base(id, tab, category, name, description, fallback, Kind::Slider);
            s.values = values, s.valueCount = static_cast<int>(N), s.unit = unit;
            return s;
        }
#else
        // Applied when the cursor leaves the row (a window or renderer rebuild), with the help's second line saying so.
        constexpr Setting onLeave(Setting s) { return s.applyOnLeave = true, s.gameNote = "\nChanges when you leave this line.", s; }
#endif
    }

    // The order is Rearmed's.
    const Setting kSettings[] = {
        // ---- Controls -------------------------------------------------------------------------------------------
        toggle(Tab::Controls, "Controller", "Vibration", "Controller rumble.\nGirls know what it's for.", "Vibration", true),
        toggle(Tab::Controls, "Controller", "Swap Sticks",
               "For leftists: RS moves Gene, LS dodges & freecams.\nStick presses swap too.", "SwapSticks", false),
#ifdef PS2RECOMP_ANDROID
        gameList(choice(Tab::Controls, "Touch", "Touch Controls", "Auto hides touch controls when a gamepad is used.", "TouchControls", "0",
                        kTouchModes)),
        slider(Tab::Controls, "Touch", "Touch Opacity", "Visibility of the on-screen touch overlay (15% - 100%).", "TouchOpacity", "65",
               kTouchOpacities),
        toggle(Tab::Controls, "Touch", "Floating Stick", "Move the left stick anchor wherever your thumb touches.", "FloatingStick", false),

        // ---- Display --------------------------------------------------------------------------------------------
        gameList(choice(Tab::Display, "Screen", "Aspect Ratio", "Screen width from 4:3 to wider than yo momma!", "AspectRatio",
                        "auto", kAspects)),
        toggle(Tab::Display, "Screen", "VSync", "On: no screen tearing.\nOff: lower latency and higher speed on mobile.",
               "VSync", false),
        choice(Tab::Display, "Screen", "Frame Skip", "Auto drops queued frames when the GPU falls behind.", "FrameSkip", "0",
               kFrameSkips),

        // ---- Graphics -------------------------------------------------------------------------------------------
        slider(Tab::Graphics, "Renderer", "Render Resolution",
               "Scale relative to the phone's screen height (35% - 150%).", "RenderResolution", "75", kRenderPercents),
        toggle(Tab::Graphics, "Renderer", "Dynamic Resolution",
               "Automatically lowers render resolution when FPS drops.", "DynamicResolution", false),
        gameList(choice(Tab::Graphics, "Post-Processing", "Scaling Filter", "Upscaling & sharpening filter applied to the frame.",
                        "FilterMode", "1", kFilters)),
        gameList(choice(Tab::Graphics, "Post-Processing", "Anti-Aliasing",
                        "Edge smoothing. Higher modes cost more GPU time.", "AntiAliasing", "0", kAntiAliasing)),
        toggle(Tab::Graphics, "Textures", "Custom Textures", "Load replacement textures from textures/replacements/.", "CustomTextures",
               true),
        toggle(Tab::Graphics, "Textures", "Dump Textures", "Save textures seen in-game into textures/dumps/.", "DumpTextures", false),
        choice(Tab::Graphics, "Textures", "Max Texture Size", "Limit custom replacement texture dimensions.", "MaxTextureSize", "0",
               kMaxTexSizes),

        // ---- Interface ------------------------------------------------------------------------------------------
        toggle(Tab::Interface, "HUD", "Enemy Life Gauge", "Select whether to display\nan enemy's life gauge.", "EnemyLifeGauge",
               true), // the game's own help
        choice(Tab::Interface, "Menus & Prompts", "Menu Width",
               "Menus & screens (pause, options, roulette setup) are drawn for 4:3:\nshown 4:3 with side bars, or stretched to the screen.",
               "MenuLayout", "4:3", kMenuLayouts),
        gameList(choice(Tab::Interface, "Overlays", "Debug Overlay", "FPS, frame time & renderer statistics.", "DebugOverlay", "0",
                        kDebugOverlays)),
#else
        // ---- Display --------------------------------------------------------------------------------------------
        onLeave(gameList(choice(Tab::Display, "Game Window", "Display Mode", "Window, borderless, or fullscreen.", "DisplayMode",
                                "borderless", kDisplayModes))),
        gameList(choice(Tab::Display, "Game Window", "Aspect Ratio", "Screen width from 4:3 to wider than yo momma!", "AspectRatio",
                        "auto", kAspects)),
        choice(Tab::Display, "Game Window", "VSync", "On: no screen tearing.\nOff: for G-Sync | FreeSync. The rest get torn up.",
               "VSync", "1", kVsyncs),

        // ---- Graphics -------------------------------------------------------------------------------------------
        onLeave(choice(Tab::Graphics, "Renderer", "Graphics API", "Default: DX12 | Fallbacks: DX11, Vulkan", "GraphicsAPI", "dx12",
                       kGraphicsApis)),
        onLeave(choice(Tab::Graphics, "Renderer", "Internal Resolution", "1x: 448p | 2x: 896p | 3x: 1344p | 4x: 1792p",
                       "InternalResolution", "2", kResolutions)),

        // ---- Interface ------------------------------------------------------------------------------------------
        toggle(Tab::Interface, "HUD", "Enemy Life Gauge", "Select whether to display\nan enemy's life gauge.", "EnemyLifeGauge",
               true), // the game's own help
        choice(Tab::Interface, "Menus & Prompts", "Menu Width",
               "Menus & screens (pause, options, roulette setup) are drawn for 4:3:\nshown 4:3 with side bars, or stretched to the screen.",
               "MenuLayout", "4:3", kMenuLayouts),
        toggle(Tab::Interface, "Overlays", "FPS Counter", "Framerate & game speed statistics.", "FpsCounter", false),
#endif

        // ---- Gameplay -------------------------------------------------------------------------------------------
        toggle(Tab::Gameplay, "Speed & Feed", "60 FPS", "Play at a smooth sexy silky 60FPS.\nLeave OFF if you want the OG experience.",
               "Fps60", false),
        toggle(Tab::Gameplay, "Fightin' Excitement", "Tension is Placable",
               "After unleashing the God Hand, pull the trigger again\nto leash it early & keep your remaining Tension.", "TensionPlacable", false),
        toggle(Tab::Gameplay, "Cheats", "God Mode", "Gene's health never runs out.", "CheatGodMode", false),
        toggle(Tab::Gameplay, "Cheats", "Invincible", "Hits, grabs and hazards pass through Gene.", "CheatInvincible", false),
        toggle(Tab::Gameplay, "Cheats", "One-Hit Kills", "Every enemy dies of its first hit.", "CheatOneHitKills", false),
        toggle(Tab::Gameplay, "Cheats", "Enemies Can't Die", "Their bars move. They don't die.", "CheatEnemiesNoDeath", false),
        toggle(Tab::Gameplay, "Cheats", "Instant Dizzy", "Any stun hit makes an enemy dizzy at once.", "CheatInstantDizzy", false),
        toggle(Tab::Gameplay, "Cheats", "Free God Hand", "Tension and roulette orbs stay full.", "CheatFreeGodHand", false),
        toggle(Tab::Gameplay, "Cheats", "All Reels", "Every roulette move can be set up.", "CheatAllReels", false),
        toggle(Tab::Gameplay, "Cheats", "All Techniques", "Every technique is owned.", "CheatAllTechniques", false),
        toggle(Tab::Gameplay, "Cheats", "Max Gold", "Gold at 999,999.\nWritten into your save data!", "CheatMaxGold", false),
        toggle(Tab::Gameplay, "Cheats", "Max Health & Tension", "Health and tension upgrades at max.\nWritten into your save data!", "CheatMaxHealthTension", false),
        toggle(Tab::Gameplay, "Cheats", "Max Combo", "Longest combo string.\nWritten into your save data!", "CheatMaxCombo", false),
        toggle(Tab::Gameplay, "Cheats", "Double God Hand", "Both God Hands & +25% tension gain.\nModel updates on next room load.", "CheatDoubleGodHand", false),
        gameList(choice(Tab::Gameplay, "Cheats", "Costume", "Override Gene's outfit (pair with Double God Hand for twin).\nModel updates on next room load.", "CheatCostume", "0", kCostumes)),
        gameList(choice(Tab::Gameplay, "Cheats", "Roulette Timer", "Extend or disable the God Reel selection countdown.", "CheatRouletteTimer", "0", kRouletteTimers)),

        // ---- Sound ----------------------------------------------------------------------------------------------
#ifdef PS2RECOMP_ANDROID
        gameList(choice(Tab::Sound, "Sound", "Mode", "Select between monaural,\nstereo, or surround sound.", "SoundMode", "stereo",
                        kSoundModes)), // the game's own help (its SOUND row)
        slider(Tab::Sound, "Output", "Master Volume", "Master audio volume (0% - 100%).", "AudioVolume", "85", kVolumes),
        toggle(Tab::Sound, "Output", "Mute Audio", "Silence all game audio.", "AudioMute", false),
        gameList(choice(Tab::Sound, "Output", "Audio Output", "Speaker channel layout.", "AudioOutput", "0", kAudioOutputs)),
#else
        choice(Tab::Sound, "Sound", "Mode", "Select between monaural,\nstereo, or surround sound.", "SoundMode", "stereo",
               kSoundModes), // the game's own help (its SOUND row)
#endif
    };
    const size_t kSettingCount = std::size(kSettings);

    const char *tabName(Tab tab)
    {
        constexpr const char *kNames[] = {"Controls", "Display", "Graphics", "Interface", "Gameplay", "Sound"};
        return kNames[static_cast<size_t>(tab)];
    }

    const Setting *find(const char *id)
    {
        for (const Setting &s : kSettings)
            if (std::strcmp(s.id, id) == 0)
                return &s;
        return nullptr;
    }

    namespace
    {
        bool same(const std::string &a, const char *b)
        {
            if (a.size() != std::strlen(b))
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            return true;
        }
    }

    std::string value(const Values &values, const Setting &setting)
    {
        const auto it = values.find(setting.id);
        return it != values.end() ? it->second : setting.fallback;
    }

    bool on(const Values &values, const Setting &setting)
    {
        const std::string text = value(values, setting);
        return !text.empty() && text != "0";
    }

    int choiceIndex(const Setting &setting, const std::string &text)
    {
        for (int i = 0; i < setting.choiceCount; ++i)
            if (same(text, setting.choices[i].value))
                return i;
        return -1;
    }

    bool parentAllows(const Values &values, const Setting &setting)
    {
        if (!setting.parent)
            return true;
        const Setting *parent = find(setting.parent);
        if (!parent)
            return true;
        if (!parentAllows(values, *parent))
            return false;
        if (setting.parentValue)
            return parentValueIs(value(values, *parent), setting.parentValue);
        return on(values, *parent);
    }

    bool parentValueIs(const std::string &value, const char *parentValue)
    {
        for (const char *at = parentValue;;)
        {
            const char *bar = std::strchr(at, '|');
            const size_t n = bar ? static_cast<size_t>(bar - at) : std::strlen(at);
            if (n == value.size() && same(value, std::string(at, n).c_str()))
                return true;
            if (!bar)
                return false;
            at = bar + 1;
        }
    }

    void write(Values &values, const Setting &setting, const std::string &value) { values[setting.id] = value; }
}
