#pragma once

#include <algorithm>

namespace ps2 {
struct CpuContext;
}

// Audio Mixers (Music / Sound Effects / Voices), ported from God Hand: Rearmed (SLUS_215.03).
extern float gh_music_volume;   // 0.0 .. 1.0 (stage, boss, menu & minigame ADX music)
extern float gh_effects_volume; // 0.0 .. 1.0 (SPU2 sound effects via Rd9Sound + style switch SFX)
extern float gh_voices_volume;  // 0.0 .. 1.0 (in-game voice streams + cutscene mixed streams)

// Audio taper: percent^2 (50% ~= -12 dB), matching Rearmed's gainOf().
inline float gh_volume_taper(float linear_0_to_1) {
    const float v = std::clamp(linear_0_to_1, 0.0f, 1.0f);
    return v * v;
}

inline float gh_music_gain() { return gh_volume_taper(gh_music_volume); }
inline float gh_effects_gain() { return gh_volume_taper(gh_effects_volume); }
inline float gh_voices_gain() { return gh_volume_taper(gh_voices_volume); }

// Re-applies Music / Voices volume live to every active CRI ADX stream node when sliders change.
void gh_audio_mixer_frame(ps2::CpuContext& ctx);
