#pragma once
// One thing drawn over the picture: what options_overlay.cpp lays out and screen_draw.cpp draws with the SDK's ImGui.
// x values are fractions of the picture's width; y values and every size are fractions of its height. Colours are
// RGBA with R in the low byte; an alpha of 0 turns a stroke or shadow off.
#include <cstdint>

namespace screen
{
    enum Kind : uint32_t
    {
        Text = 0,     // text in a font file: the baseline's anchor at x y
        Triangle = 1, // filled: points x y, x1 y1, x2 y2
        Rect = 2,     // filled: x y top left, x1 y1 bottom right (blur > 0: a softened edge)
        Image = 3,    // a picture (path in text): x y top left, x1 y1 bottom right, tinted by fill. size > 0: that
                      // share of its height at the top and the bottom keeps its proportions, the middle stretches
        Line = 4,     // from x y to x1 y1, stroke_width thick, in fill (a picture laid along it: u x2..y2)
        Rounded = 5,  // a box x y .. x1 y1 with corners of radius size: fill, then an outline inside its edge
    };
    enum Align : uint32_t
    {
        AlignLeft = 0,
        AlignCentre = 1,
        AlignRight = 2,
        AlignAfterText = 3,  // starts x (a share of the height) after the right end of the last text drawn
        AlignBeforeLast = 4, // ends x before the left end of the last text or picture drawn
    };

    struct Item
    {
        uint32_t kind;
        uint32_t align;  // text: which end of the line x is
        uint32_t text;   // text: byte offset of its UTF-8 string in the strings block; a picture: its file's path
        uint32_t font;   // text: byte offset of the font file's path in the strings block
        uint32_t fill;
        uint32_t stroke; // drawn round the shape (text: round each letter)
        uint32_t shadow; // the shape again under it, at shadow_x shadow_y
        float x, y;
        float size;      // text: cap height
        float scale_x;   // text: horizontal scale of the letters
        float tracking;  // text: extra space after each letter but the last
        float stroke_width;
        float shadow_x, shadow_y;
        float blur;      // softening radius (0 = sharp)
        float max_width; // text: wider lines are squeezed to fit (0 = no limit)
        float x1, y1, x2, y2;
    };
}
