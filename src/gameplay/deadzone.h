#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gh_input {

// Radial stick deadzone rescaling for PS2 DualShock 2 byte axes (0..255, centre 128).
// deadzone is in [0.0f, 0.50f] (fraction of full deflection). Inside the deadzone the stick
// snaps cleanly to centre (128, 128); outside it is rescaled linearly to [0, 1] so full tilt
// still reaches the edges without a sudden jump.
inline void applyRadialDeadzone(uint8_t& ax, uint8_t& ay, float deadzone) {
    const float dz = std::clamp(deadzone, 0.0f, 0.50f);
    if (dz <= 0.0001f) return;
    const float nx = std::clamp((static_cast<float>(ax) - 128.0f) / 127.0f, -1.0f, 1.0f);
    const float ny = std::clamp((static_cast<float>(ay) - 128.0f) / 127.0f, -1.0f, 1.0f);
    const float mag = std::sqrt(nx * nx + ny * ny);
    if (mag <= dz) {
        ax = 128u;
        ay = 128u;
        return;
    }
    const float clampedMag = std::min(mag, 1.0f);
    const float scaled = std::clamp((clampedMag - dz) / (1.0f - dz), 0.0f, 1.0f);
    const float k = scaled / mag;
    const int rx = static_cast<int>(std::lround(128.0f + nx * k * 127.0f));
    const int ry = static_cast<int>(std::lround(128.0f + ny * k * 127.0f));
    ax = static_cast<uint8_t>(std::clamp(rx, 0, 255));
    ay = static_cast<uint8_t>(std::clamp(ry, 0, 255));
}

}  // namespace gh_input
