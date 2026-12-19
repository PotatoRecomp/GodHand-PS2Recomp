#pragma once

// OPTIONS > PRESETS: Classic, Remastered, Rearmed, Sleazy Mode (plus Custom when modified).
// Game-side preset definitions and TIM2 Olivia photo decoder adapted from God Hand: Rearmed (GPL-3) onto our SDK.

#include "settings_table.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kamite::presets
{
    enum : int
    {
        kClassic = 0,
        kRemastered,
        kRearmed,
        kSleazy,
        kCount,
        kCustom = -1,
    };

    struct Text
    {
        const char *title;
        const char *name;
        const char *tagline;
        const char *band;
        int photo;  // id/photo/orivia_tex0NN.tm2
    };

    extern const Text kText[kCount];
    extern const Text kCustomText;

    const Text &text(int preset);

    // Returns the matching preset (0..kCount-1), or kCustom (-1).
    int current(const settings::Values &values);

    // Writes the preset's settings into `values` and returns the list of modified settings to apply live.
    std::vector<const settings::Setting *> write(settings::Values &values, int preset);

    // Disc path ("id/photo/orivia_tex013.tm2") and TIM2 (8-bit indexed CSM1) decoder -> 295x203 RGBA8.
    std::string photoPath(int photo);
    bool decodePhoto(const std::vector<uint8_t> &tm2, int &width, int &height, std::vector<uint8_t> &rgba);

    inline constexpr float kPhotoAspect = 295.0f / 203.0f;
}
