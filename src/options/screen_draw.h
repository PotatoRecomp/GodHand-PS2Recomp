#pragma once
// The OPTIONS screen's items (options_overlay.cpp) over the picture, drawn with the SDK's ImGui (screen_draw.cpp).
#include "screen_item.h"

#include <string>
#include <vector>

namespace screen_draw
{
    // Before the first window (app::GameInfo::init): the font files and pictures the items may name, a picture with
    // the share of the screen's height it is drawn at (it is kept that size: ImGui's textures have no mipmaps).
    void wantFont(const std::string &path);
    void wantPicture(const std::string &path, float heightShare);
    void wantRgba(const std::string &path, int w, int h, std::vector<uint8_t> rgba);
    // The backdrop drawn under the items, cropped to the window's shape (the wall).
    void setBackdrop(const std::string &path);
    // app::GameInfo::window: a new ImGui context (the first window, a renderer switch). Puts the fonts and pictures in
    // its font atlas before the renderer builds it.
    void buildAtlas();
    // EE thread: the items to draw over the backdrop at this alpha and brightness (0..1), or none.
    void set(const std::vector<screen::Item> &items, const std::string &strings, float wallAlpha, float wallBright);
    void clear();
    // Lock-free hint: true when the overlay has items or backdrop to draw (skips ImGui work when false).
    bool active();
    // UI thread, in an ImGui frame: the items over the whole window.
    void draw();
}
