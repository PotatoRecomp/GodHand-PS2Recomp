// God Hand: Rearmed's "Mash Assistic" (src/kamite/mash_assist.cpp, GPL-3):
// Makes button-mashing and stick-waggling struggles accessible by holding the button/stick:
// 1. Struggles (15 sites across enemy grabs & stun recovery): holding any face button or tilting the left stick
//    pulses the pressed word (GameWork +0x08) at a steady 30-FPS-equivalent cadence (~6 presses/sec).
// 2. Mashable moves (12 sites across pummel, headbutt, dragon kick, etc.): holding the move's button pulses
//    GameWork +0x08 at ~7.5 presses/sec.
// 3. Azel clash count (0x00238644): scales clash count contribution cleanly while held.
// Both 30 FPS and 60 FPS use the game's vblank divider (GameWork +0x569) so mash speed stays identical in both modes.
#include "game_options.h"

#include "cpu/ee_abi.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

bool gh_mash_assist = false;

namespace {
constexpr uint32_t kRamMask = 0x1FFFFFFu;
constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kPadHeld = kGameWork + 0x00u;
constexpr uint32_t kPadPressed = kGameWork + 0x08u;
constexpr uint32_t kFrameCount = kGameWork + 0x210u;
constexpr uint32_t kVblankDivider = kGameWork + 0x569u;
constexpr uint32_t kStickX = 0x5E8146u;
constexpr uint32_t kStickY = 0x5E8147u;

// Face buttons in GameWork raw pad word (Triangle 0x10, Circle 0x20, Cross 0x40, Square 0x80).
constexpr uint32_t kFaceMask = 0x00F0u;
// D-pad directions in GameWork raw pad word (Up 0x1000, Right 0x2000, Down 0x4000, Left 0x8000).
constexpr uint32_t kDpadMask = 0xF000u;

uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) {
    std::memcpy(ram + (a & kRamMask), &v, 4);
}

// Returns true once every `period30` 30-FPS ticks (scaled by 60 FPS divider automatically).
bool pulseDue(const uint8_t* ram, uint32_t period30) {
    const uint32_t frame = rd32(ram, kFrameCount);
    const uint8_t div = ram[kVblankDivider & kRamMask];
    const uint32_t scale = (div == 1u) ? 2u : 1u;
    const uint32_t period = std::max(1u, period30 * scale);
    return (frame % period) == 0u;
}

bool stickTilted(const uint8_t* ram) {
    const int dx = static_cast<int>(ram[kStickX & kRamMask]) - 128;
    const int dy = static_cast<int>(ram[kStickY & kRamMask]) - 128;
    return (dx * dx + dy * dy) >= (48 * 48);
}

// Alternating synthetic stick / face pulse for struggles (every 5 ticks at 30 FPS = 6/sec).
void injectStruggle(uint8_t* ram) {
    if (!gh_mash_assist) return;
    const uint32_t held = rd32(ram, kPadHeld);
    const bool faceHeld = (held & kFaceMask) != 0u;
    const bool dpadHeld = (held & kDpadMask) != 0u;
    const bool stickHeld = stickTilted(ram);
    if (!faceHeld && !dpadHeld && !stickHeld) return;
    if (!pulseDue(ram, 5u)) return;

    uint32_t pressed = rd32(ram, kPadPressed);
    if (faceHeld)
        pressed |= (held & kFaceMask);
    else
        pressed |= 0x40u;  // Cross
    if (dpadHeld)
        pressed |= (held & kDpadMask);
    else if (stickHeld) {
        const uint32_t phase = (rd32(ram, kFrameCount) / 5u) & 3u;
        static constexpr uint32_t kDirs[4] = {0x1000u, 0x2000u, 0x4000u, 0x8000u};
        pressed |= kDirs[phase];
    }
    wr32(ram, kPadPressed, pressed);
}

// Synthetic pulse for mashable techniques / pummels (every 4 ticks at 30 FPS = 7.5/sec).
void injectMove(uint8_t* ram) {
    if (!gh_mash_assist) return;
    const uint32_t held = rd32(ram, kPadHeld);
    const uint32_t heldFace = held & kFaceMask;
    if (!heldFace) return;
    if (!pulseDue(ram, 4u)) return;
    wr32(ram, kPadPressed, rd32(ram, kPadPressed) | heldFace);
}
}  // namespace

EE_MID_HOOK(gh_mash_struggle) { injectStruggle(ctx.rdram); }
EE_MID_HOOK(gh_mash_move) { injectMove(ctx.rdram); }

// 0x00238644 (Azel clash): when Mash Assistic is active and a face button is held, keep mash progress advancing.
EE_MID_HOOK(gh_mash_azel_count) {
    if (!gh_mash_assist) return;
    const uint32_t held = rd32(ctx.rdram, kPadHeld);
    if ((held & kFaceMask) == 0u && !stickTilted(ctx.rdram)) return;
    if (pulseDue(ctx.rdram, 4u))
        ctx.gpr[2].s64[0] = ctx.gpr[2].s32[0] + 1;
}
