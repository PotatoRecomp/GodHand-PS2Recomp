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
// God Reel (roulette) timer duration: 0 = Default (1x), 1 = 2x, 2 = 3x, 3 = Unlimited (disabled).
extern uint32_t g_roulette_timer;
Cheat* find(const char* id);
}
