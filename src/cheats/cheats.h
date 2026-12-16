#pragma once

// God Hand: Rearmed's F2 > Debug cheats (debug_tools.cpp, GPL-3) as OPTIONS > Gameplay > Cheats rows.
namespace cheats {
struct Cheat {
    const char* id;   // the OPTIONS row's id
    const char* key;  // its settings.toml key
    bool on;
};
extern Cheat kList[];
extern const int kCount;
Cheat* find(const char* id);
}
