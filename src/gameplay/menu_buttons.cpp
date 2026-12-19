// God Hand: Rearmed's "Menu Controls" (src/kamite/menu_buttons.cpp, GPL-3):
// Switches menu & roulette Confirm/Cancel between:
//   0 = Classic  (PS2 US default: Cross & Circle confirm, Triangle cancels)
//   1 = Western  (Cross confirms, Circle cancels)
//   2 = Japanese (Circle confirms, Cross cancels)
// Also applies the two US core_usa.bin text bugfixes (petit devil "Of course!!" and Stage 4 "Use the switch?"),
// updates core_usa.bin button hint icons live in RAM, plays the missing back sound on the pause map (0x1641E0),
// and lets the right stick rotate Gene on the Techniques & Shop preview screens!
#include "game_options.h"

#include "../common/guest_call.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// 0 = Classic (PS2 US default, preserves existing player muscle memory), 1 = Western, 2 = Japanese.
uint32_t gh_menu_buttons = 0u;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

constexpr uint32_t kTables[2] = {0x3C3D50u, 0x3C3E50u};
constexpr uint32_t kOkEntry = 28u;
constexpr uint32_t kCancelEntry = 29u;
constexpr uint32_t kRawTriangle = 0x10u;
constexpr uint32_t kRawCircle = 0x20u;
constexpr uint32_t kRawCross = 0x40u;

constexpr uint32_t kCorePointer = 0x7474A0u + 0x558u;  // GameWork.langData -> core_usa.bin
constexpr uint32_t kSubScrPtr = 0x3BD930u;             // cSubScr*
constexpr uint32_t kSubScrKind = 0x48u;

constexpr uint32_t kSePlay = 0x2CB8A0u;
constexpr uint32_t kSeManager = 0x5FEE00u;
constexpr uint32_t kSeBack = 0x161u;

constexpr uint16_t kCircle = 0u, kTriangle = 1u, kCross = 3u;
constexpr uint16_t kColourCode = 0xB602u, kWhite = 0xB301u;

bool inRam(uint32_t a, uint32_t bytes) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a + bytes <= kRamSize;
}
uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) {
    std::memcpy(ram + (a & kRamMask), &v, 4);
}
float rdF(const uint8_t* ram, uint32_t a) {
    float v;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* ram, uint32_t a, float v) {
    std::memcpy(ram + (a & kRamMask), &v, 4);
}

uint32_t styleNow() { return gh_menu_buttons <= 2u ? gh_menu_buttons : 0u; }

void writeEntry(uint8_t* ram, uint32_t table, uint32_t entry, uint32_t want) {
    const uint32_t at = table + entry * 4u;
    const uint32_t have = rd32(ram, at);
    if (have == want || have == 0u || (have & ~0xFFFFu) != 0u || want == 0u) return;
    wr32(ram, at, want);
}

void applyTables(uint8_t* ram) {
    const uint32_t style = styleNow();
    for (size_t i = 0; i < 2u; ++i) {
        const bool us = (i == 1u);
        const uint32_t ok = (style == 1u) ? kRawCross
                          : (style == 2u) ? kRawCircle
                          : us            ? (kRawCross | kRawCircle)
                                          : kRawCircle;
        const uint32_t cancel = (style == 1u) ? kRawCircle
                              : (style == 2u) ? kRawCross
                              : us            ? kRawTriangle
                                              : kRawCross;
        writeEntry(ram, kTables[i], kOkEntry, ok);
        writeEntry(ram, kTables[i], kCancelEntry, cancel);
    }
}

uint16_t glyph(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<uint16_t>(0x40 + (c - 'A'));
    if (c >= 'a' && c <= 'z') return static_cast<uint16_t>(0x5A + (c - 'a'));
    if (c >= '0' && c <= '9') return static_cast<uint16_t>(0x36 + (c - '0'));
    return 0x10u;
}
std::vector<uint16_t> makeText(std::initializer_list<uint16_t> icons, const char* word = nullptr) {
    std::vector<uint16_t> out(icons);
    for (const char* c = word; c && *c; ++c) out.push_back(glyph(*c));
    return out;
}
std::vector<uint16_t> japaneseOf(const std::vector<uint16_t>& western) {
    std::vector<uint16_t> out = western;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == kColourCode && i + 2 < out.size() && (out[i + 2] == kCross || out[i + 2] == kCircle)) {
            out[i + 1] = out[i + 2] == kCross ? 1u : 3u;
            out[i + 2] = out[i + 2] == kCross ? kCircle : kCross;
            i += 2;
        } else if (out[i] == kCross) {
            out[i] = kCircle;
        } else if (out[i] == kCircle) {
            out[i] = kCross;
        } else if (out[i] == kColourCode) {
            ++i;
        }
    }
    return out;
}

struct CorePatch {
    uint32_t offset;
    std::vector<uint16_t> classic;
    std::vector<uint16_t> western;
};

const std::vector<CorePatch>& corePatches() {
    static const std::vector<CorePatch> patches = {
        {0x591DCu, makeText({kCross, kCircle}, "OK"), makeText({kCross, kWhite}, "OK")},
        {0x591E6u, {kTriangle}, {kCircle}},
        {0x59224u, {kColourCode, 2u, kTriangle, kWhite}, {kColourCode, 1u, kCircle, kWhite}},
        {0x591F8u, makeText({kCross, kCircle}, "Change"), makeText({kCross, kWhite}, "Change")},
        {0x59238u, makeText({kCross, kCircle}, "Select"), makeText({kCross, kWhite}, "Select")},
        {0x577A8u, {kCircle, 0xFFFFu, 0xFFFFu}, {kCross, 0xFFFFu, 0xFFFFu}},
        {0x577C8u, {kTriangle, 0xFFFFu, 0xFFFFu}, {kCircle, 0xFFFFu, 0xFFFFu}},
        {0x57820u, {kCircle, 0xFFFFu, 0xFFFFu}, {kCross, 0xFFFFu, 0xFFFFu}},
        {0x57830u, {kTriangle, 0xFFFFu, 0xFFFFu}, {kCircle, 0xFFFFu, 0xFFFFu}},
        {0x57866u, {kCircle, 0xFFFFu, 0xFFFFu}, {kCross, 0xFFFFu, 0xFFFFu}},
        {0x57876u, {kTriangle, 0xFFFFu, 0xFFFFu}, {kCircle, 0xFFFFu, 0xFFFFu}},
    };
    return patches;
}

void applyCoreText(uint8_t* ram) {
    const uint32_t core = rd32(ram, kCorePointer);
    if (!inRam(core, 0x60000u) || (core & 0xFu) != 0u) return;
    const uint32_t style = styleNow();
    for (const CorePatch& p : corePatches()) {
        const size_t bytes = p.classic.size() * 2u;
        if (core + p.offset + bytes > kRamSize) continue;
        uint8_t* guest = ram + core + p.offset;
        const std::vector<uint16_t> jp = japaneseOf(p.western);
        const std::vector<uint16_t>& want = (style == 1u) ? p.western : (style == 2u) ? jp : p.classic;
        if (std::memcmp(guest, want.data(), bytes) == 0) continue;
        const bool known = (std::memcmp(guest, p.classic.data(), bytes) == 0) ||
                           (std::memcmp(guest, p.western.data(), bytes) == 0) ||
                           (std::memcmp(guest, jp.data(), bytes) == 0);
        if (known) std::memcpy(guest, want.data(), bytes);
    }
}

// US core_usa.bin cursor bugs (petit devil challenge & Stage 4 switch): [A804 3] / [A804 0] -> 0 / 1.
void applyCoreFixes(uint8_t* ram) {
    const uint32_t core = rd32(ram, kCorePointer);
    if (!inRam(core, 0x60000u) || (core & 0xFu) != 0u) return;
    struct Fix {
        uint32_t offset;
        std::vector<uint16_t> text;
    };
    static const Fix kFixes[] = {
        {0x577A6u,
         {0xA804u, 0x0003u, 0xFFFFu, 0xFFFFu, 0x004Eu, 0x005Fu, 0x0035u, 0x005Cu, 0x0068u, 0x006Eu, 0x006Bu, 0x006Cu,
          0x005Eu, 0x0023u, 0x0023u, 0x0010u, 0xA804u, 0x0000u}},
        {0x57864u, {0xA804u, 0x0003u, 0xFFFFu, 0xFFFFu, 0x0058u, 0x005Eu, 0x006Cu, 0x0010u, 0xA804u, 0x0000u}},
    };
    for (const Fix& f : kFixes) {
        const size_t bytes = f.text.size() * 2u;
        if (core + f.offset + bytes > kRamSize) continue;
        uint8_t* guest = ram + core + f.offset;
        if (std::memcmp(guest, f.text.data(), bytes) != 0) continue;
        const uint16_t first = 0u, second = 1u;
        std::memcpy(guest + 2u, &first, 2u);
        std::memcpy(guest + bytes - 2u, &second, 2u);
    }
}

uint32_t rouletteCancelBit() {
    const uint32_t style = styleNow();
    return style == 1u ? kRawCircle : style == 2u ? kRawCross : kRawTriangle;
}

// Right-stick turntable on Techniques (cSubScr kind 1) & Shop (kind 7) preview screens.
std::atomic<uint8_t> g_rightX{0x80u};
float g_turn = 0.0f, g_turnBase = 0.0f, g_turnWritten = 0.0f, g_shopTurn = 0.0f;
bool g_turnHasBase = false;
std::chrono::steady_clock::time_point g_turnTime{};

float wrapPi(float a) {
    constexpr float kPi = 3.14159265f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

float turnStick() {
    const float x = (static_cast<float>(g_rightX.load(std::memory_order_relaxed)) - 128.0f) / 127.0f;
    constexpr float kDead = 0.2f;
    return std::fabs(x) < kDead ? 0.0f : (x - std::copysign(kDead, x)) / (1.0f - kDead);
}

void turnTechniquesGene(uint8_t* ram) {
    const auto now = std::chrono::steady_clock::now();
    const float dt = g_turnTime.time_since_epoch().count()
                         ? std::min(0.1f, std::chrono::duration<float>(now - g_turnTime).count())
                         : 0.0f;
    g_turnTime = now;
    const uint32_t subScr = rd32(ram, kSubScrPtr);
    const int32_t kind = inRam(subScr, 0x1000u) ? static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) : -1;

    if (kind == 7) {
        if (ram[(subScr + 0xC40u + 0x5Au) & kRamMask] == 3u)
            g_shopTurn = wrapPi(g_shopTurn + turnStick() * 3.14159265f * dt);
    } else {
        g_shopTurn = 0.0f;
    }

    const bool open = (kind == 1);
    const uint32_t player = open ? rd32(ram, subScr + 0x310u + 0x264u) : 0u;
    if (!open || !inRam(player, 0x700u) || ram[(subScr + 0x310u + 0x5Au) & kRamMask] == 2u) {
        if (!open) {
            g_turn = 0.0f;
            g_turnHasBase = false;
        }
        return;
    }
    const uint32_t heading = player + 0x104u;
    const float cur = rdF(ram, heading);
    const float x = turnStick();
    if (x != 0.0f && !g_turnHasBase) {
        g_turnBase = cur;
        g_turnWritten = cur;
        g_turnHasBase = true;
    }
    if (!g_turnHasBase) return;
    const float step = x * 3.14159265f * dt;
    float want = cur;
    if (g_turn != 0.0f && std::fabs(wrapPi(cur - g_turnBase)) < 1e-4f && std::fabs(wrapPi(cur - g_turnWritten)) > 1e-4f)
        want = g_turnBase + g_turn;
    g_turn = wrapPi(g_turn + step);
    want = wrapPi(want + step);
    if (want != cur) wrF(ram, heading, want);
    g_turnWritten = want;
}
}  // namespace

void gh_menu_buttons_note_rx(uint8_t rx) {
    g_rightX.store(rx, std::memory_order_relaxed);
}

void gh_menu_buttons_frame(uint8_t* rdram) {
    static uint32_t ticks = 0u;
    ++ticks;
    applyTables(rdram);
    turnTechniquesGene(rdram);
    if ((ticks % 30u) == 0u) {
        applyCoreText(rdram);
        applyCoreFixes(rdram);
    }
}

// Replaces ori v1, zero, 0xA000 at 0x00145CE8 (cCockRoulette OK bitmask).
EE_MID_HOOK_BOOL(gh_roulette_ok) {
    const uint32_t style = styleNow();
    ctx.gpr[3].s64[0] = static_cast<int32_t>(style == 2u ? 0x8000u : style == 1u ? 0x2000u : 0xA000u);
    return true;
}

// Replaces andi v0, v0, 0x10 at 0x00108FA0 (Gene +0x626 roulette cancel window source).
EE_MID_HOOK_BOOL(gh_roulette_cancel_source) {
    ctx.gpr[2].u64[0] &= rouletteCancelBit();
    return true;
}

// 0x00114904 (before clearing attack windows on roulette cancel): clear the cancel button's attack window too.
EE_MID_HOOK(gh_roulette_cancel_window) {
    if (styleNow() == 0u) return;
    const uint32_t bit = rouletteCancelBit();
    const uint32_t win = (bit == 0x80u) ? 0x621u
                       : (bit == 0x10u) ? 0x622u
                       : (bit == 0x40u) ? 0x623u
                       : (bit == 0x08u) ? 0x624u
                       : (bit == 0x20u) ? 0x625u
                                        : 0u;
    if (win != 0u) ctx.rdram[(ctx.gpr[17].u32[0] + win) & kRamMask] = 0u;
}

// Replaces addiu v0, zero, 0xA at 0x001641E0 (cSubScrMap back-out): play the standard menu back sound.
EE_MID_HOOK_BOOL(gh_map_back_sound) {
    callGuest(ctx, kSePlay, {kSeManager, 0u, kSeBack, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u});
    ctx.gpr[2].s64[0] = 0xA;
    return true;
}

// Shop Techniques preview turntable (func_0016BCE0 called from 0x169DBC, $ra = 0x169DC4).
EE_FUNC(sub_0016BCE0) {
    if (ctx.gpr[31].u32[0] == 0x00169DC4u && g_shopTurn != 0.0f) {
        const uint32_t player = rd32(ctx.rdram, (ctx.gpr[4].u32[0] & kRamMask) + 0x1D8u);
        if (inRam(player, 0x700u)) wrF(ctx.rdram, player + 0x104u, g_shopTurn);
    }
    __imp__sub_0016BCE0(ctx);
}
