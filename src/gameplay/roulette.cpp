// God Reel (roulette) features & timer control (SLUS_215.03):
// 1. D-pad spin (0x00145898): adds D-pad UP/DOWN (bits 24/25) to the spin mask.
// 2. Step direction & Inverse Roulette & Roulette Ratchet (0x001458CC replace, 0x001458E8, 0x00145C88):
//    Up steps back one slot with reversed slide animation (flipped when Inverse Roulette is on), optional tick SFX.
// 3. Dry Spinning (0x001FAC58 replace, 0x00125B84): opens the roulette even with 0 orbs (greying costing moves,
//    keeping Dead Pan 0xB ungreyed).
// 4. Target Select (gh_roulette_frame + sub_001F7900 / sub_001399A0 / sub_00158328 / sub_002CBA48):
//    cycle roulette targets left/right with RS or D-pad Left/Right, moves target flash, re-greys wheel, holds camera,
//    and replays Gene's opening pose & bark.
// 5. Roulette Timer pacer (0x001147CC, 0x0011495C, 0x00145310): paces 30/60 FPS & Default/2x/3x/Unlimited cheat.
#include "game_options.h"
#include "punish_fit.h"
#include "roulette_timer.h"
#include "strafing_tiger.h"
#include "style_presets.h"

#include "../cheats/cheats.h"
#include "../common/guest_call.h"
#include "../fps60/fps60.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

bool gh_roulette_target_cycle = false;
bool gh_roulette_invert = false;
bool gh_roulette_no_orbs = false;
bool gh_roulette_ratchet = false;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

constexpr uint64_t kDpadUp = 1ull << 24;
constexpr uint64_t kDpadDown = 1ull << 25;

constexpr uint32_t kPlRouletteFlags = 940u;      // cPl00 +0x3AC (u16, bit 0x100 = roulette hold pose)
constexpr uint32_t kPlRouletteTimer = 5552u;     // cPl00 +0x15B0 (s32, init 102)
constexpr uint32_t kPlRouletteConfirmed = 5560u; // cPl00 +0x15B8 (s32, 1 once a move is confirmed)

constexpr uint32_t kPadButtons = 0x5E8242u;
constexpr uint32_t kCommandTrg = 0x7474A0u + 0x1A0u;
constexpr uint32_t kCommandRep = 0x7474A0u + 0x1B0u;
constexpr uint32_t kPlayerObj = 0x7474A0u + 0x5F4u;
constexpr uint32_t kCoreSave = 0x569B70u;
constexpr uint32_t kNonZeroByte = 0x429890u; // '8' of "8cOmGlass" (.rodata)

constexpr uint32_t kSePlay = 0x2CB8A0u;
constexpr uint32_t kSeManager = 0x5FEE00u;
constexpr uint32_t kListBuilder = 0x125048u;
constexpr uint32_t kLinkTarget = 0x12CC70u;
constexpr uint32_t kKillEffectId = 0x306168u;
constexpr uint32_t kEffectRecord = 0x306030u;
constexpr uint32_t kLightDel = 0x2D9158u;
constexpr uint32_t kLightSet = 0x2D90B0u;
constexpr uint32_t kPartsCamera = 0x463970u;
constexpr uint32_t kSeCall = 0x2CBA48u;
constexpr uint32_t kSeqCtr = 0x2C7FD0u;
constexpr uint32_t kSeqCtrEnd = 0x2C8AD8u;
constexpr float kRouletteHold = 15.0f;

RouletteTimerPacer g_gamePacer;
RouletteTimerPacer g_hudPacer;

bool g_rouletteBack = false;
bool g_rouletteSwapped = false;
uint16_t g_rouletteSavedCursor = 0u;
float g_rouletteSavedP = 0.0f;
float g_rouletteSavedA = 0.0f;

bool g_regrey = false;

struct CameraHold {
    bool active = false;
    uint32_t parts[2] = {};
    float values[2][4] = {};
} g_cameraHold;

struct OpeningReplay {
    bool active = false;
    uint32_t gene = 0u;
    float clock = 0.0f;
    bool bark = false;
} g_replay;

struct OpeningSound {
    float at = 0.0f;
    uint32_t args[8] = {};
};
std::vector<OpeningSound> g_openingSounds;

bool inRam(uint32_t a, uint32_t size = 4u) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a + size <= kRamSize;
}
bool inGuest(uint32_t a) { return a >= 0x100000u && a < 0x1FF0000u; }

template <class T>
T rd(const uint8_t* ram, uint32_t a) {
    T v;
    std::memcpy(&v, ram + (a & kRamMask), sizeof v);
    return v;
}
template <class T>
void wr(uint8_t* ram, uint32_t a, T v) {
    std::memcpy(ram + (a & kRamMask), &v, sizeof v);
}

void holdCameraBones(const uint8_t* rdram) {
    g_cameraHold.active = false;
    for (int i = 0; i < 2; ++i) {
        const uint32_t part = rd<uint32_t>(rdram, kPartsCamera + 0x364u + 4u * static_cast<uint32_t>(i));
        if (!inGuest(part)) return;
        g_cameraHold.parts[i] = part;
        for (int k = 0; k < 3; ++k)
            g_cameraHold.values[i][k] = rd<float>(rdram, part + 0x30u + 4u * static_cast<uint32_t>(k));
        g_cameraHold.values[i][3] = rd<float>(rdram, part + 0x104u);
    }
    g_cameraHold.active = true;
}

bool moveFlash(ps2::CpuContext& ctx, uint32_t from, uint32_t to) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t est = callGuestValue(ctx, kEffectRecord, {0x7419A0u, 0u, 0x61u});
    const uint32_t fromPart = rd<uint32_t>(rdram, from + 0x144u);
    const uint32_t toPart = rd<uint32_t>(rdram, to + 0x144u);
    if (!inGuest(est) || !inGuest(toPart)) return false;
    const uint32_t record = est + 0x10u;
    bool moved = false;
    for (uint32_t slot = 0; slot < 1024u; ++slot) {
        if (((rd<uint32_t>(rdram, 0x71B7C0u + 4u * (slot >> 5)) >> (31u - (slot & 31u))) & 1u) == 0u) continue;
        const uint32_t obj = 0x61B7C0u + slot * 0x400u;
        if (rd<uint32_t>(rdram, obj + 0x110u) != record || rd<uint32_t>(rdram, obj + 0x114u) != from) continue;
        const uint16_t light = rd<uint16_t>(rdram, obj + 0x2B2u);
        const bool lit = (rd<uint32_t>(rdram, obj + 0x2B4u) == from);
        if (lit) callGuest(ctx, kLightDel, {0x604700u, light, from});
        for (uint32_t o : {0x108u, 0x114u, 0x2B4u, 0x3B4u})
            if (rd<uint32_t>(rdram, obj + o) == from) wr<uint32_t>(rdram, obj + o, to);
        if (rd<uint32_t>(rdram, obj + 0x350u) == fromPart) wr<uint32_t>(rdram, obj + 0x350u, toPart);
        if (lit) callGuest(ctx, kLightSet, {0x604700u, obj + 0x360u});
        moved = true;
    }
    return moved;
}
}  // namespace

void gh_roulette_frame(ps2::CpuContext& ctx) {
    static bool s_flicked = false;
    static uint16_t s_dpadWas = 0u;
    static int s_ease = 0;

    uint8_t* rdram = ctx.rdram;
    const uint32_t gene = rd<uint32_t>(rdram, kPlayerObj);
    const bool roulette = inGuest(gene) && rdram[gene + 0x2F4u] == 0u && rdram[gene + 0x2F5u] == 0x2Bu;

    gh_punter_plate_frame(rdram);

    if (!roulette) {
        g_cameraHold.active = false;
        g_openingSounds.clear();
    }
    if (!gh_roulette_target_cycle || !roulette || rdram[gene + 0x2F6u] != 1u) {
        s_flicked = false;
        s_ease = 0;
        g_replay.active = false;
        return;
    }

    const float clock = rd<float>(rdram, gene + 0x430u);
    if (g_replay.active) {
        if (g_replay.gene != gene) {
            g_replay.active = false;
        } else {
            const float rate = rd<float>(rdram, 0x7474A0u + 0x574u) * (rdram[0x7474A0u + 0x569u] == 1u ? 0.5f : 1.0f);
            g_replay.clock += (rate > 0.0f) ? rate : 1.0f;
            if (g_replay.clock >= clock) g_replay.active = false;
        }
    }

    const uint32_t current = rd<uint32_t>(rdram, gene + 0x640u);
    const uint32_t genePos = rd<uint32_t>(rdram, gene + 0xF0u);
    if (!inGuest(genePos)) return;
    const float gx = rd<float>(rdram, genePos);
    const float gz = rd<float>(rdram, genePos + 8u);

    const uint32_t kRate = gh_fps60_on() ? 2u : 1u;
    if (s_ease > 0 && inGuest(current) && inGuest(rd<uint32_t>(rdram, current + 0xF0u))) {
        --s_ease;
        const uint32_t pos = rd<uint32_t>(rdram, current + 0xF0u);
        const float want = std::atan2(rd<float>(rdram, pos) - gx, rd<float>(rdram, pos + 8u) - gz);
        float heading = rd<float>(rdram, gene + 0x104u);
        float d = want - heading;
        while (d > 3.14159265f) d -= 6.2831853f;
        while (d < -3.14159265f) d += 6.2831853f;
        if (std::fabs(d) < 0.005f) s_ease = 0;
        const float pull = gh_fps60_on() ? 0.19377422f : 0.35f; // 1 - sqrt(1 - 0.35) at 60 FPS
        heading += d * pull;
        while (heading > 3.14159265f) heading -= 6.2831853f;
        while (heading < -3.14159265f) heading += 6.2831853f;
        wr<float>(rdram, gene + 0x104u, heading);
    }

    const uint8_t rx = rdram[0x5E8144u];
    int dir = 0;
    if (rx > 0x60u && rx < 0xA0u) {
        s_flicked = false;
    } else if (!s_flicked && (rx >= 0xC0u || rx <= 0x40u)) {
        s_flicked = true;
        dir = (rx >= 0xC0u) ? 1 : -1;
    }
    const uint16_t dpad = rd<uint16_t>(rdram, kPadButtons) & 0xA0u;
    const uint16_t pressed = static_cast<uint16_t>(dpad & ~s_dpadWas);
    s_dpadWas = dpad;
    if (dir == 0 && pressed == 0x20u) dir = 1;
    else if (dir == 0 && pressed == 0x80u) dir = -1;
    if (dir == 0) return;

    const uint32_t camera = rd<uint32_t>(rdram, 0x5CAFF0u);
    if (!inGuest(camera)) return;
    const float ex = rd<float>(rdram, camera + 0x210u);
    const float ez = rd<float>(rdram, camera + 0x218u);
    const float camYaw = std::atan2(rd<float>(rdram, camera + 0x200u) - ex, rd<float>(rdram, camera + 0x208u) - ez);

    struct Candidate {
        uint32_t em;
        float side;
    };
    std::vector<Candidate> list;
    uint32_t slot = rd<uint32_t>(rdram, 0x5864F0u + 0x500u);
    for (int guard = 0; guard < 64 && inGuest(slot); ++guard) {
        const uint32_t em = rd<uint32_t>(rdram, slot + 8u);
        slot = rd<uint32_t>(rdram, slot + 4u);
        if (!inGuest(em)) continue;
        const uint16_t kind = rd<uint16_t>(rdram, em + 0x2FEu);
        const int16_t hp = rd<int16_t>(rdram, em + 0x54Au);
        const uint32_t pos = rd<uint32_t>(rdram, em + 0xF0u);
        if (kind < 0x200u || kind >= 0x300u || hp <= 0 || rdram[em + 0x617u] != 0u || !inGuest(pos)) continue;
        const float x = rd<float>(rdram, pos);
        const float z = rd<float>(rdram, pos + 8u);
        if ((x - gx) * (x - gx) + (z - gz) * (z - gz) > 12.0f * 12.0f) continue;
        float rel = std::atan2(x - ex, z - ez) - camYaw;
        while (rel > 3.14159265f) rel -= 6.2831853f;
        while (rel < -3.14159265f) rel += 6.2831853f;
        if (std::fabs(rel) > 1.5707963f) continue;
        list.push_back({em, -rel});
    }
    if (list.size() < 2u) return;
    std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) { return a.side < b.side; });

    int at = -1;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].em == current) at = static_cast<int>(i);
    const int n = static_cast<int>(list.size());
    int next = 0;
    if (at < 0) {
        for (int i = 0; i < n; ++i)
            if (std::fabs(list[i].side) < std::fabs(list[next].side)) next = i;
    } else {
        next = (at + dir + n) % n;
    }
    if (list[next].em == current) return;

    wr<uint32_t>(rdram, gene + 0x640u, list[next].em);

    const uint32_t linked = rd<uint32_t>(rdram, gene + 0x644u);
    const uint32_t to = list[next].em;
    if (inGuest(linked) && rd<uint32_t>(rdram, linked + 0x564u) != 0x26Au && rd<uint32_t>(rdram, to + 0x564u) != 0x26Au &&
        moveFlash(ctx, linked, to)) {
        wr<uint32_t>(rdram, gene + 0x644u, to);
    } else if (inGuest(linked)) {
        if (rd<uint32_t>(rdram, linked + 0x564u) == 0x26Au) callGuest(ctx, kKillEffectId, {0u, 0x79u, 2u});
        callGuest(ctx, kKillEffectId, {0u, 0x61u, 2u});
        wr<uint32_t>(rdram, gene + 0x644u, 0u);
        callGuest(ctx, kLinkTarget, {gene});
    }

    g_regrey = true;
    callGuest(ctx, kListBuilder, {gene});
    g_regrey = false;

    if (clock >= kRouletteHold) {
        if (!g_cameraHold.active) holdCameraBones(rdram);
        g_replay.bark = true;
        g_replay.active = true;
        g_replay.gene = gene;
        g_replay.clock = 0.0f;
    }
    s_ease = 20 * static_cast<int>(kRate);
}

// 0x00145898 (sub_00145810): allow D-pad UP/DOWN to spin the wheel.
EE_MID_HOOK(gh_roulette_dpad) {
    ctx.gpr[4].u64[0] |= kDpadUp | kDpadDown;
}

// Replaces addiu v1, v1, 1 at 0x001458CC (cCockRoulette step):
// Up steps backward, Down steps forward (swapped when Inverse Roulette is on), optional ratchet click SFX.
EE_MID_HOOK_BOOL(gh_roulette_step) {
    const int32_t cursor = ctx.gpr[3].s32[0];
    const int32_t count = ctx.gpr[4].s32[0];
    const uint16_t buttons = rd<uint16_t>(ctx.rdram, kPadButtons);
    const uint64_t trg = rd<uint64_t>(ctx.rdram, kCommandTrg);
    const uint64_t rep = rd<uint64_t>(ctx.rdram, kCommandRep);
    const uint64_t cmds = trg | rep;
    const bool stickUp = (cmds & ((1ull << 49) | kDpadUp)) != 0ull;
    const bool stickDown = (cmds & ((1ull << 48) | kDpadDown)) != 0ull;
    const bool dpadUp = (buttons & 0x10u) != 0u;
    const bool dpadDown = (buttons & 0x40u) != 0u;
    const bool goBack = gh_roulette_invert ? (stickDown || (!stickUp && dpadDown))
                                           : (stickUp || (!stickDown && dpadUp));
    g_rouletteBack = goBack && count > 1;
    const int32_t next = (goBack && count > 0) ? ((cursor + count - 1) % count) : (cursor + 1);
    if (gh_roulette_ratchet && count > 1)
        callGuest(ctx, kSePlay, {kSeManager, 0u, 0x164u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u});
    ctx.gpr[3].s64[0] = next;
    return true;
}

// 0x001458E8: play wheel slide animation backwards on back-step.
EE_MID_HOOK(gh_roulette_slide_begin) {
    g_rouletteSwapped = false;
    const uint32_t wheel = ctx.gpr[17].u32[0];
    if (!inRam(wheel, 0x430u)) return;
    const float p = rd<float>(ctx.rdram, wheel + 0x338u);
    const float a = rd<float>(ctx.rdram, wheel + 0x2A4u);
    if (!g_rouletteBack || !(a > 1.0f)) return;
    const int16_t count = rd<int16_t>(ctx.rdram, wheel + 0x3B2u);
    const uint16_t cursor = rd<uint16_t>(ctx.rdram, wheel + 0x422u);
    if (count <= 1) return;
    g_rouletteSavedCursor = cursor;
    g_rouletteSavedP = p;
    g_rouletteSavedA = a;
    g_rouletteSwapped = true;
    const uint16_t next = static_cast<uint16_t>((cursor + 1) % count);
    const float back = 1.0f - p;
    wr<uint16_t>(ctx.rdram, wheel + 0x422u, next);
    wr<float>(ctx.rdram, wheel + 0x338u, back);
    wr<float>(ctx.rdram, wheel + 0x2A4u, 32.0f * back);
    const uint32_t incoming = rd<uint32_t>(ctx.rdram, wheel + 0xE4u);
    if (!inRam(incoming, 0x30u)) return;
    uint32_t flags = rd<uint32_t>(ctx.rdram, incoming + 0x2Cu);
    flags = (32.0f * back > 1.0f) ? (flags & ~8u) : (flags | 8u);
    wr<uint32_t>(ctx.rdram, incoming + 0x2Cu, flags);
}

// 0x00145C88: restore wheel cursor & slide progress after slot draw loop.
EE_MID_HOOK(gh_roulette_slide_end) {
    if (!g_rouletteSwapped) return;
    g_rouletteSwapped = false;
    const uint32_t wheel = ctx.gpr[17].u32[0];
    if (!inRam(wheel, 0x430u)) return;
    wr<uint16_t>(ctx.rdram, wheel + 0x422u, g_rouletteSavedCursor);
    wr<float>(ctx.rdram, wheel + 0x338u, g_rouletteSavedP);
    wr<float>(ctx.rdram, wheel + 0x2A4u, g_rouletteSavedA);
}

// Replaces lw v1, 0x0(a0) at 0x001FAC58 (cCoreSave::getGodItem) for Dry Spinning.
EE_MID_HOOK_BOOL(gh_roulette_no_orbs_hook) {
    uint32_t save = rd<uint32_t>(ctx.rdram, ctx.gpr[4].u32[0]);
    if (gh_roulette_no_orbs && save != 0u && ctx.rdram[(save + 0xA8u) & kRamMask] == 0u)
        save = kNonZeroByte - 0xA8u;
    ctx.gpr[3].s64[0] = static_cast<int32_t>(save);
    return true;
}

// 0x00125B84 (func_00125048): grey costing moves when Dry Spinning opened the wheel with 0 orbs (Dead Pan 0xB stays free).
EE_MID_HOOK(gh_roulette_grey_no_orbs) {
    if (!gh_roulette_no_orbs) return;
    const uint32_t save = rd<uint32_t>(ctx.rdram, kCoreSave);
    if (save == 0u || ctx.rdram[(save + 0xA8u) & kRamMask] != 0u) return;
    const uint32_t index = ctx.gpr[18].u32[0];
    if (rd<uint32_t>(ctx.rdram, ctx.gpr[21].u32[0] + index * 0xCu) == 0xBu) return;
    ctx.rdram[(ctx.gpr[29].u32[0] + 0x30u + index * 0xCu + 8u) & kRamMask] = 1u;
}

// Roulette Timer pacer hooks (existing).
EE_MID_HOOK(gh_roulette_timer_game) {
    const int32_t old_val = ctx.gpr[2].s32[0] + 1;
    if (old_val <= 0) return;
    if (!g_gamePacer.should_tick(old_val, cheats::g_roulette_timer, gh_fps60_on()))
        ctx.gpr[2].s64[0] = old_val;
}

EE_MID_HOOK(gh_roulette_timer_hud) {
    const int32_t old_val = ctx.gpr[2].s32[0] + 1;
    if (old_val <= 0) {
        g_hudPacer.prev_val = 0;
        return;
    }
    if (!g_hudPacer.should_tick(old_val, cheats::g_roulette_timer, gh_fps60_on()))
        ctx.gpr[2].s64[0] = old_val;
}

EE_MID_HOOK(gh_roulette_pose_hold) {
    if (cheats::g_roulette_timer == 0u || ctx.gpr[2].u64[0] == 0ull) return;
    const uint32_t gene = ctx.gpr[17].u32[0];
    if (!inRam(gene, kPlRouletteConfirmed + 4u)) return;
    const int32_t timer = rd<int32_t>(ctx.rdram, gene + kPlRouletteTimer);
    const int32_t confirmed = rd<int32_t>(ctx.rdram, gene + kPlRouletteConfirmed);
    const uint16_t flags = rd<uint16_t>(ctx.rdram, gene + kPlRouletteFlags);
    if (timer > 0 && confirmed == 0 && (flags & 0x100u) != 0u)
        ctx.gpr[2].u64[0] = 0ull;
}

// cActionButton::setCommandList (0x001F7900): swaps Ball Buster / Cunt Punter plate & handles Target Select re-grey.
EE_FUNC(sub_001F7900) {
    if (!g_regrey) {
        if (ctx.gpr[5].u32[0] == 0xDu && inGuest(ctx.gpr[7].u32[0]))
            gh_punter_plate_apply(ctx.rdram, ctx.gpr[7].u32[0], ctx.gpr[8].u32[0]);
        __imp__sub_001F7900(ctx);
        return;
    }
    uint8_t* rdram = ctx.rdram;
    const uint32_t list = ctx.gpr[7].u32[0];
    const uint32_t count = ctx.gpr[8].u32[0];
    const uint32_t game = rd<uint32_t>(rdram, 0x3BD6E8u);
    if (inGuest(game) && list >= 0x100000u && list + 12u * count <= kRamSize && count <= 36u) {
        const uint32_t wheel = game + 0xEA0u;
        const uint16_t n = rd<uint16_t>(rdram, wheel + 0x3B2u);
        for (uint32_t i = 0; i < n && i < 36u; ++i) {
            const uint16_t id = rd<uint16_t>(rdram, wheel + 0x36Cu + 2u * i);
            for (uint32_t j = 0; j < count; ++j) {
                if (rd<uint16_t>(rdram, list + 12u * j + 4u) != id) continue;
                rdram[wheel + 0x3FAu + i] = rdram[list + 12u * j + 8u];
                rdram[0x5686A0u + i] = rdram[list + 12u * j + 8u];
                break;
            }
        }
    }
    ctx.gpr[2].u64[0] = 0ull;
}

// cPartsCamera update (0x001399A0): holds settled roulette camera bones during Target Select pose replay.
EE_FUNC(sub_001399A0) {
    if (g_cameraHold.active && ctx.gpr[4].u32[0] == kPartsCamera) {
        uint8_t* rdram = ctx.rdram;
        bool valid = true;
        for (int i = 0; i < 2; ++i) {
            if (rd<uint32_t>(rdram, kPartsCamera + 0x364u + 4u * static_cast<uint32_t>(i)) != g_cameraHold.parts[i]) {
                g_cameraHold.active = false;
                valid = false;
                break;
            }
        }
        if (valid) {
            for (int i = 0; i < 2; ++i) {
                for (int k = 0; k < 3; ++k)
                    wr<float>(rdram, g_cameraHold.parts[i] + 0x30u + 4u * static_cast<uint32_t>(k), g_cameraHold.values[i][k]);
                wr<float>(rdram, g_cameraHold.parts[i] + 0x104u, g_cameraHold.values[i][3]);
            }
        }
    }
    __imp__sub_001399A0(ctx);
}

// Motion pose evaluator (0x00158328): chains Punish Fit float sampling, Strafing Tiger side-steps (innermost),
// Roulette Target Select opening replay, and Signal Style Switch arm-swing pose blending (outermost).
EE_FUNC(sub_00158328) {
    gh_punish_fit::onMotionSample(ctx);
    const uint32_t obj = ctx.gpr[4].u32[0];
    if (!g_replay.active || obj != g_replay.gene || !inGuest(obj)) {
        gh_strafing_tiger_pose(ctx, __imp__sub_00158328);
        gh_style_pose_apply(ctx);
        return;
    }
    uint8_t* rdram = ctx.rdram;
    gh_strafing_tiger_pose(ctx, __imp__sub_00158328);
    if (g_replay.bark) {
        g_replay.bark = false;
        for (const OpeningSound& s : g_openingSounds)
            callGuest(ctx, kSeCall, {s.args[0], s.args[1], s.args[2], s.args[3], s.args[4], s.args[5], s.args[6], s.args[7]});
    }
    uint8_t root[3][16];
    for (uint32_t i = 0; i < 3u; ++i) std::memcpy(root[i], rdram + obj + 0x310u + 0x30u * i, 16);
    const float real = rd<float>(rdram, obj + 0x430u);
    wr<float>(rdram, obj + 0x430u, std::min(g_replay.clock, real));
    ctx.gpr[4].s64[0] = static_cast<int32_t>(obj);
    gh_strafing_tiger_pose(ctx, __imp__sub_00158328);
    wr<float>(rdram, obj + 0x430u, real);
    for (uint32_t i = 0; i < 3u; ++i) std::memcpy(rdram + obj + 0x310u + 0x30u * i, root[i], 16);
    gh_style_pose_apply(ctx);
}

// cSnd::SeCall (0x002CBA48): captures Gene's roulette opening bark for Target Select replay.
EE_FUNC(sub_002CBA48) {
    const uint32_t ra = ctx.gpr[31].u32[0];
    if (ra >= kSeqCtr && ra < kSeqCtrEnd && gh_roulette_target_cycle && g_openingSounds.size() < 8u) {
        const uint32_t gene = rd<uint32_t>(ctx.rdram, kPlayerObj);
        if (inGuest(gene) && ctx.gpr[7].u32[0] == gene && ctx.rdram[gene + 0x2F4u] == 0u &&
            ctx.rdram[gene + 0x2F5u] == 0x2Bu) {
            const float at = rd<float>(ctx.rdram, gene + 0x430u);
            if (at < kRouletteHold) {
                OpeningSound s;
                s.at = at;
                for (int i = 0; i < 8; ++i) s.args[i] = ctx.gpr[4 + i].u32[0];
                g_openingSounds.push_back(s);
            }
        }
    }
    __imp__sub_002CBA48(ctx);
}
