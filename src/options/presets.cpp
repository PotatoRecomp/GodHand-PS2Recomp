#include "presets.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kamite::presets
{
    const Text kText[kCount] = {
        {"CLASSIC", "Classic", "Clover's Vanilla Thrilla",
         "Cinetastic 30FPS, 4:3, Classic Camera & Controls, as handed by God.", 13},
        {"REMASTERED", "Remastered", "Spitshine Edition",
         "Classic modernized with smooth sexy 60fps\nwidescreen, modern menu controls & more.", 17},
        {"REARMED", "Rearmed", "That's the Spice!",
         "New Controls & Camera, Moveset Presets,\nCombat & Cosmetic Additions, Same Difficulty.", 18},
        {"SLEAZY MODE", "Sleazy Mode", "...is Now Selectable!",
         "For fun, everything GHR has to offer! Expanded\ncombat options, but it makes the game easier...", 15},
    };
    const Text kCustomText = {"CUSTOM", "Custom", "You know what you like.", "Resets with a preset.", 1};

    const Text &text(int preset) { return preset >= 0 && preset < kCount ? kText[preset] : kCustomText; }

    namespace
    {
        struct Entry
        {
            const char *id;
            const char *value[kCount];
        };

        // Values match src/options/settings_table.cpp & src/options/options_screen.cpp on both PC and Android.
        constexpr Entry kTable[] = {
            {"Fps60",               {"0",       "1",       "1",       "1"}},
            {"PadStyle",            {"classic", "classic", "tiger",   "modern"}},
            {"Switching",           {"brawl",   "brawl",   "brawl",   "brawl"}},
            {"ModernAuto",          {"1",       "1",       "1",       "1"}},
            {"MenuButtons",         {"classic", "western", "western", "western"}},
            {"AspectRatio",         {"4:3",     "auto",    "auto",    "auto"}},
            {"CameraPreset",        {"ps2",     "wider",   "action",  "action"}},
            {"HudLayout",           {"4:3",     "16:9",    "16:9",    "16:9"}},
            {"SkipIntro",           {"0",       "1",       "1",       "1"}},
            {"UnlockHard",          {"0",       "1",       "1",       "1"}},
            {"RouletteRatchet",     {"0",       "1",       "1",       "1"}},
            {"L3Dash",              {"0",       "1",       "1",       "1"}},
            {"RouletteTargetCycle", {"0",       "0",       "1",       "1"}},
            {"RouletteNoOrbs",      {"0",       "0",       "1",       "1"}},
            {"SwayBar",             {"0",       "0",       "1",       "1"}},
            {"StyleSwitching",      {"0",       "0",       "1",       "1"}},
            {"StyleSignal",         {"1",       "1",       "1",       "1"}},
            {"BuckBreaker",         {"0",       "0",       "1",       "1"}},
            {"NpcPoses",            {"0",       "0",       "1",       "1"}},
            {"SprintTraversal",     {"0",       "0",       "1",       "1"}},
            {"TensionPlacable",     {"0",       "0",       "0",       "1"}},
            {"OffTheCuff",          {"1",       "1",       "1",       "1"}},
            {"BallBusterWomen",     {"0",       "0",       "0",       "1"}},
            {"LiftChairs",          {"0",       "0",       "0",       "1"}},
            {"Money",               {"100",     "101",     "101",     "101"}},
        };

        bool same(const std::string &a, const char *b)
        {
            if (a.size() != std::strlen(b))
                return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            return true;
        }

        const Entry *entryOf(const char *id)
        {
            for (const Entry &e : kTable)
                if (std::strcmp(e.id, id) == 0)
                    return &e;
            return nullptr;
        }

        bool countsIn(const settings::Setting &s, int preset)
        {
            if (std::strcmp(s.id, "HudLayout") == 0)
                return !same(entryOf("AspectRatio")->value[preset], "4:3");
            if (!s.parent)
                return true;
            const Entry *parent = entryOf(s.parent);
            if (!parent)
                return true;
            const char *pv = parent->value[preset];
            return s.parentValue ? settings::parentValueIs(pv, s.parentValue) : std::strcmp(pv, "0") != 0;
        }

        bool matches(const std::string &stored, const char *wanted)
        {
            if (same(stored, wanted))
                return true;
            char *end = nullptr;
            const double a = std::strtod(stored.c_str(), &end);
            if (stored.empty() || *end)
                return false;
            const double b = std::strtod(wanted, &end);
            return !*end && std::fabs(a - b) < 0.01;
        }
    }

    int current(const settings::Values &values)
    {
        for (int preset = 0; preset < kCount; ++preset)
        {
            bool all = true;
            for (const Entry &e : kTable)
            {
                const settings::Setting *s = settings::find(e.id);
                if (!s || !countsIn(*s, preset))
                    continue;
                if (!matches(settings::value(values, *s), e.value[preset]))
                {
                    all = false;
                    break;
                }
            }
            if (all)
                return preset;
        }
        return kCustom;
    }

    std::vector<const settings::Setting *> write(settings::Values &values, int preset)
    {
        std::vector<const settings::Setting *> changed;
        if (preset < 0 || preset >= kCount)
            return changed;
        for (const Entry &e : kTable)
        {
            const settings::Setting *s = settings::find(e.id);
            if (!s)
                continue;
            if (s->parent && !countsIn(*s, preset))
                continue;
            if (matches(settings::value(values, *s), e.value[preset]))
                continue;
            settings::write(values, *s, e.value[preset]);
            changed.push_back(s);
        }
        return changed;
    }

    std::string photoPath(int photo)
    {
        char path[48];
        std::snprintf(path, sizeof(path), "id/photo/orivia_tex%03d.tm2", photo);
        return path;
    }

    bool decodePhoto(const std::vector<uint8_t> &tm2, int &width, int &height, std::vector<uint8_t> &rgba)
    {
        const auto u8 = [&](size_t o) { return o < tm2.size() ? tm2[o] : uint8_t{0}; };
        const auto u16 = [&](size_t o) { return static_cast<uint32_t>(u8(o) | (u8(o + 1) << 8)); };
        const auto u32 = [&](size_t o) { return u16(o) | (u16(o + 2) << 16); };
        if (tm2.size() < 0x40 || std::memcmp(tm2.data(), "TIM2", 4) != 0)
            return false;
        const size_t header = u8(5) == 1 ? 0x80u : 0x10u;
        const uint32_t imageSize = u32(header + 8), headerSize = u16(header + 12), colours = u16(header + 14);
        const uint8_t clutType = u8(header + 18), imageType = u8(header + 19);
        const uint32_t w = u16(header + 20), h = u16(header + 22);
        constexpr uint32_t kLeft = 0, kTop = 13, kRight = 295, kBottom = 216;
        if (imageType != 5 || w < kRight || h < kBottom || colours < 256 || imageSize < w * h)
            return false;
        const size_t pixels = header + headerSize, clut = pixels + imageSize;
        const uint32_t clutFormat = clutType & 0x3Fu;
        const size_t entry = clutFormat == 1 ? 2u : clutFormat == 2 ? 3u : clutFormat == 3 ? 4u : 0u;
        if (!entry || clut + 256u * entry > tm2.size())
            return false;
        uint8_t palette[256][4];
        for (uint32_t i = 0; i < 256; ++i)
        {
            const uint32_t at = (clutType & 0x80u) ? i : ((i & 0xE7u) | ((i & 0x08u) << 1) | ((i & 0x10u) >> 1));
            const size_t o = clut + at * entry;
            if (entry == 2)
            {
                const uint32_t c = u16(o);
                palette[i][0] = static_cast<uint8_t>(((c & 0x1Fu) * 255u) / 31u);
                palette[i][1] = static_cast<uint8_t>((((c >> 5) & 0x1Fu) * 255u) / 31u);
                palette[i][2] = static_cast<uint8_t>((((c >> 10) & 0x1Fu) * 255u) / 31u);
            }
            else
            {
                for (int c = 0; c < 3; ++c)
                    palette[i][c] = u8(o + static_cast<size_t>(c));
            }
            palette[i][3] = 255u;
        }
        width = static_cast<int>(kRight - kLeft);
        height = static_cast<int>(kBottom - kTop);
        rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
        uint8_t *out = rgba.data();
        for (uint32_t y = kTop; y < kBottom; ++y)
            for (uint32_t x = kLeft; x < kRight; ++x, out += 4)
                std::memcpy(out, palette[u8(pixels + static_cast<size_t>(y) * w + x)], 4);
        return true;
    }
}
