#pragma once

// The in-game OPTIONS screen's category pages, built from the settings list (settings_table.cpp) and their values:
// what options_overlay draws.

#include "options_overlay.h"
#include "settings_table.h"

#include <deque>
#include <string>
#include <vector>

namespace kamite::options_pages
{
    // A category's page as the overlay draws it, rebuilt each frame from the values (sub-options come and go with
    // their parents). Strings live in deques so the rows' pointers stay put.
    struct PageData
    {
        std::deque<std::string> text;
        std::deque<std::vector<const char *>> choiceLists;
        std::deque<std::vector<int>> valueLists;
        std::vector<options_overlay::PageRow> rows;
        std::vector<const settings::Setting *> setting; // nullptr: a header (or the BUTTON MAPPING row)
        options_overlay::Page page;
        std::string name;

        const char *keep(std::string value)
        {
            text.push_back(std::move(value));
            return text.back().c_str();
        }
    };

    // The live settings of a tab under their categories' headers (upper case), sub-options only while their parent
    // allows them, the 4:3-only ones left out at 4:3.
    // keyboard: the keyboard & mouse is the device in use (its Control Style shows, not the controller's).
    void buildPage(PageData &d, settings::Tab tab, const settings::Values &ini, float aspect, bool keyboard = false);
    // The page's first option / the next one up (step -1) or down (+1), headers skipped; -1 when there is none.
    int firstOption(const PageData &d);
    int nextOption(const PageData &d, int from, int step);

    std::string upper(const char *text);
    // A description as the help box shows it: two lines at most at the text area's width ("..." past that).
    std::string wrapHelp(const char *text, float aspect);
}
