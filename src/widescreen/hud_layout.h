#pragma once

// Widescreen HUD (hud_layout.cpp): the game's 2D narrowed where it is drawn, menus shown 4:3.
extern bool gh_menu_stretch; // OPTIONS > Menu Width: menus stretched to the screen, not shown 4:3
extern bool gh_hud_4_3;      // OPTIONS > HUD Layout: 4:3 keeps HUD widgets in the PS2 4:3 area instead of screen edges

namespace hud {
bool picture4_3();     // a menu is up and Menu Width is 4:3: the picture is pillarboxed (any thread)
bool menuActive();     // a menu is up: 2D stays un-narrowed so the 3D camera keeps the PS2's 4:3 width (any thread)
void claimOwnScreen(); // our OPTIONS screen draws this frame: nothing narrowed, the picture keeps its shape (game thread)
bool radarSlot(int& list, int& pos); // minimap's draw list & nearest position (for style letters over the minimap)
} // namespace hud
