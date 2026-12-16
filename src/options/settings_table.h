#pragma once

// The OPTIONS screen's settings (God Hand: Rearmed's table, cut to what this port has). Data only: options_screen.cpp
// fills their values from the SDK's settings and the game's own options and applies a change. `fallback` is each
// setting's default.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace kamite::settings
{
    enum class Tab : uint8_t
    {
        Controls,
        Display,
        Graphics,
        Interface,
        Gameplay,
        Sound,
    };
    inline constexpr Tab kTabs[] = {Tab::Controls, Tab::Display, Tab::Graphics, Tab::Interface, Tab::Gameplay, Tab::Sound};
    const char *tabName(Tab tab); // "Controls"...

    enum class Kind : uint8_t
    {
        Toggle, // 0 / 1
        Choice, // one of `choices` (by value)
        Slider, // one of `values` (a number; the volumes)
        Custom, // drawn by hand (the launcher's Display Mode, Character, texture packs)
    };

    struct Choice
    {
        const char *value; // as Values holds it
        const char *label; // the launcher's
        const char *game;  // the in-game screen's (caps, short); a number for a slider-like choice
        bool planned = false; // listed as coming (the launcher's "(planned)"), never picked: left out in game
    };

    struct Setting
    {
        const char *id = "";          // unique: Values' key
        Tab tab = Tab::Gameplay;
        const char *category = "";    // the heading it sits under (upper case in game)
        const char *name = "";        // the launcher's name (upper case in game)
        const char *description = ""; // shared: the launcher's help, the in-game help line
        const char *note = nullptr;   // the launcher's "NOTE:" line
        const char *gameNote = nullptr; // in game only, after the description ("Applies in the next room.")
        const char *section = "";
        const char *key = "";
        const char *fallback = "";    // the shipped default
        Kind kind = Kind::Toggle;
        const Choice *choices = nullptr;
        int choiceCount = 0;
        const int *values = nullptr; // a Slider's stops
        int valueCount = 0;
        const char *unit = "";       // after a number ("%", degrees)
        const char *parent = nullptr;      // a sub-option of this id: listed while it is on (a Toggle) or set to
        const char *parentValue = nullptr; // this value (a Choice)
        bool live = false;       // on the in-game screen, applied at once
        bool greyed = false;     // the launcher shows it greyed (not hidden) while its parent is off
        bool wideOnly = false;   // greyed in the launcher / left out in game at 4:3
        bool gameSlider = false; // a Choice of numbers: a slider in game (its choices' values are the stops)
        bool applyOnLeave = false; // in game: saved at once, applied when the cursor leaves the row (a renderer rebuild)
        bool gameList = false;     // in game: < value > even with 3 or fewer choices (words too long for a row of three)
        // In game only while this device is the one in use (K, Nov 16: one Control Style that follows the device):
        // kPad / kKeyboard; -1 = always. The launcher lists both.
        int8_t device = -1;
        const char *gameName = nullptr; // the in-game name when it differs from the launcher's
        // Listed only while a Modern control style is picked (the free camera's own settings; K, Nov 21): in the launcher
        // either device's, in game the device in use's (modernStyle).
        bool freeCamera = false;
        // In game only: the launcher draws it elsewhere (Replacement Textures: the Mods tab's Texture Packs row).
        bool gameOnly = false;
        // Drawn nowhere.
        bool hidden = false;
    };
    inline constexpr int8_t kPad = 0, kKeyboard = 1;

    // The values by setting id (its fallback where there is none).
    using Values = std::map<std::string, std::string>;

    extern const Setting kSettings[];
    extern const size_t kSettingCount;

    const Setting *find(const char *id);
    std::string value(const Values &values, const Setting &setting);
    bool on(const Values &values, const Setting &setting); // a Toggle's value
    // Whether a sub-option's parent lets it show.
    bool parentAllows(const Values &values, const Setting &setting);
    // A sub-option's parentValue against its parent's value: one value, or several split by '|' ("modern|tiger").
    bool parentValueIs(const std::string &value, const char *parentValue);
    int choiceIndex(const Setting &setting, const std::string &value); // -1: none of them
    void write(Values &values, const Setting &setting, const std::string &value);
}
