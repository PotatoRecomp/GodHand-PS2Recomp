#pragma once

#include <cstdint>

// Reshapes the roulette hint bar ("[R1]Select [X]OK [O]Cancel", core_usa.bin message 0x30F2) when Menu Controls
// is Western or Japanese (gh_menu_buttons != 0): restores full glyph width (sclX <= sclY), right-aligns the text
// inside the bar, and trims the left edge of the backing bar symmetrically.
namespace gh_roulette_bar {

void onEntry(uint8_t* rdram, uint32_t layout, uint32_t entry);
void onDraw(uint32_t layout, uint32_t entry, float x0, float x1, float y0, float y1, bool glyph);
void onPlaced(uint32_t layout, uint32_t entry, float x0, float x1);
bool cutBar(uint32_t layout, uint32_t entry, float x0, float x1, float y0, float y1, float& newX0);
void onFrame();
void resetForTest();

}  // namespace gh_roulette_bar
