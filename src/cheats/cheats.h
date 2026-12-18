#pragma once

#include <cstdint>

// God Hand: Rearmed's F2 > Debug cheats (debug_tools.cpp, GPL-3) as OPTIONS > Gameplay > Cheats rows.
namespace cheats {
struct Cheat {
    const char* id;   // the OPTIONS row's id
    const char* key;  // its settings.toml key
    bool on;
};
extern Cheat kList[];
extern const int kCount;
// 0 = Default (save), 1 = Original (0), 2 = Devil Hand (2), 3 = Karate (4), 4 = Carnival (6).
// Pairs with CheatDoubleGodHand (sets odd bit -> 1/3/5/7); updates on next room load.
extern uint32_t g_costume;
Cheat* find(const char* id);
}
