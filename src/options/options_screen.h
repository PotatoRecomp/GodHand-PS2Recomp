#pragma once
// The title's and the pause menu's OPTIONS screens as God Hand: Rearmed's (options_screen.cpp).
namespace input
{
    struct Pad;
}

extern bool gh_swap_sticks; // CONTROLS > Swap Sticks (app::GameInfo::options)

namespace options_screen
{
    void window(void *hwnd);   // app::GameInfo::window: the fonts and pictures into ImGui's atlas
    void pad(input::Pad &pad); // app::GameInfo::pad: Swap Sticks
}
