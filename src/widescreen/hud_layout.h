#pragma once

// Widescreen HUD (hud_layout.cpp): the game's 2D narrowed where it is drawn, menus shown 4:3.
extern bool gh_menu_stretch; // OPTIONS > Menu Width: menus stretched to the screen, not shown 4:3

namespace hud {
bool picture4_3();     // a menu is up: the picture is shown 4:3 and the camera keeps the PS2's width (any thread)
void claimOwnScreen(); // our OPTIONS screen draws this frame: nothing narrowed, the picture keeps its shape (game thread)
} // namespace hud
