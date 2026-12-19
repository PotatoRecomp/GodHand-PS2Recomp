#pragma once

#include <cstdint>

// Radar Free-Camera Glow: paints a subtle warm-yellow rim glow inside the minimap disc in core_usa.bin
// RDRAM whenever Modern/Tiger free camera is active, and restores the original PS2 radar in Brawl/Classic mode.
void gh_radar_glow_frame(uint8_t* rdram);
