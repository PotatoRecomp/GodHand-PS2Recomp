#pragma once

#include <algorithm>
#include <cstdint>

// Fixed-point countdown pacer (denominator = 12) for the God Reel timers so 30 FPS (step = 12 / mult)
// and 60 FPS (step = 6 / mult) share identical wall-clock durations (~3.4s / ~6.8s / ~10.2s) and stay
// exact across dynamic 60 <-> 30 FPS catch-up transitions.
// Mode: 0 = Default (1x), 1 = 2x, 2 = 3x, 3 = Unlimited (timer disabled).
struct RouletteTimerPacer {
    int32_t prev_val = 0;
    uint32_t acc = 0;

    // Returns true if this frame should decrement the timer, false if it should hold `old_val`.
    bool should_tick(int32_t old_val, uint32_t mode, bool fps60) {
        if (old_val > prev_val) acc = 0;  // freshly opened roulette
        prev_val = old_val;

        const uint32_t m = std::min(mode, 3u);
        if (m == 3u) return false;  // Unlimited

        constexpr uint32_t kDenom = 12u;
        constexpr uint32_t kStep30[3] = {12u, 6u, 4u};
        constexpr uint32_t kStep60[3] = {6u, 3u, 2u};
        acc += fps60 ? kStep60[m] : kStep30[m];
        if (acc >= kDenom) {
            acc -= kDenom;
            if (old_val > 0) prev_val = old_val - 1;
            return true;
        }
        return false;
    }
};
