// God Hand: Rearmed's "Sway Bar" (src/kamite/game_options.cpp, GPL-3):
// Draws each enemy's, mid-boss's, boss's, and final boss's stun gauge (+0x5B4 / 200, dizzy timer +0x17CC / 150)
// by reusing the game's own cIDBase health bar layout through cIDBase_trans (0x2AAC28), scaled to half height
// right beneath their health bar (or half width to the right of the vertical final-boss bar).
#include "game_options.h"

#include "../common/guest_call.h"
#include "cpu/ee_abi.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

bool gh_sway_bar = false;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kIdBaseTrans = 0x2AAC28u;
constexpr float kStunFull = 200.0f;
constexpr float kStunTime = 150.0f;
constexpr float kSwayLagStep = 0.08f;
constexpr uint32_t kSwayYellow = 0x0000C0FFu;
constexpr uint32_t kLastBossTint = 0x00086080u;
constexpr uint32_t kLastBossTrack = 0x50000000u;
constexpr uint32_t kEntActive = 0x80000000u;
constexpr uint32_t kEntNoDraw = 0x08000000u;

bool inGuest(uint32_t a) { return a >= 0x100000u && a < 0x1FF0000u; }
uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
float rdF(const uint8_t* ram, uint32_t a) {
    float v;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* ram, uint32_t a, float v) { std::memcpy(ram + (a & kRamMask), &v, 4); }

std::unordered_map<uint32_t, float> g_swayLag;
std::unordered_map<uint32_t, uint32_t> g_bossSeen;
std::unordered_set<uint32_t> g_midStun;
uint32_t g_gaugeOnly = 0u;

struct MidHidden {
    uint32_t boss = 0u, layout = 0u;
    uint8_t flag = 0u, hide = 0u;
} g_midHidden;

void midBossRestore(uint8_t* rdram) {
    if (g_midHidden.boss) {
        rdram[g_midHidden.boss + 0x616u] = g_midHidden.flag;
        rdram[g_midHidden.layout + 0x19u] = g_midHidden.hide;
        g_midHidden = MidHidden{};
    }
    g_gaugeOnly = 0u;
}

template <int EnemyReg, int LagId>
void enemySwayBar(ps2::CpuContext& ctx) {
    if (!gh_sway_bar) return;
    uint8_t* rdram = ctx.rdram;
    const uint32_t enemy = ctx.gpr[EnemyReg].u32[0];
    if (!inGuest(enemy)) return;
    const bool gaugeOnly = (enemy == g_gaugeOnly);
    const uint32_t layout = rd32(rdram, enemy + 0x660u);
    if (!inGuest(layout) || (rdram[layout + 0x19u] != 0u && !gaugeOnly)) return;
    const uint32_t ent = rd32(rdram, layout + 0x4u);
    const uint32_t count = rd32(rdram, layout + 0xCu);
    if (!inGuest(ent) || count == 0u || count > 16u) return;

    float stun = rdF(rdram, enemy + 0x17CCu) / kStunTime;
    float& lag = g_swayLag[enemy];
    if (stun > 0.0f) {
        lag = 1.0f;
    } else {
        stun = static_cast<float>(static_cast<int32_t>(rd32(rdram, enemy + 0x5B4u))) / kStunFull;
        lag = std::max(0.0f, lag - kSwayLagStep);
    }
    stun = std::clamp(stun, 0.0f, 1.0f);

    struct Saved {
        uint32_t flags, colour;
        float y, sclX, sclY;
    };
    std::array<Saved, 16> saved{};
    bool fill = false;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        Saved& k = saved[i];
        k = {rd32(rdram, e + 0x2Cu), rd32(rdram, e + 0x64u), rdF(rdram, e + 0x54u), rdF(rdram, e + 0x58u), rdF(rdram, e + 0x5Cu)};
        if ((k.flags & kEntActive) == 0u || (k.flags & kEntNoDraw) != 0u) continue;
        const int8_t id = static_cast<int8_t>(rdram[e + 0x2Au]);
        if (id >= 2 && (id != LagId || lag <= 0.0f)) {
            wr32(rdram, e + 0x2Cu, k.flags | kEntNoDraw);
            continue;
        }
        wrF(rdram, e + 0x54u, 224.0f + (k.y - 224.0f) * 0.5f + 6.0f);
        wrF(rdram, e + 0x5Cu, k.sclY * 0.5f);
        if (id == LagId) {
            const float base = rdF(rdram, e + 0x40u);
            wrF(rdram, e + 0x58u, (base > 0.001f ? k.sclX / base : 1.0f) * lag);
        } else if (id == 1) {
            const float base = rdF(rdram, e + 0x40u);
            const float parents = base > 0.001f ? k.sclX / base : 1.0f;
            wrF(rdram, e + 0x58u, parents * stun);
            wr32(rdram, e + 0x64u, (k.colour & 0xFF000000u) | kSwayYellow);
            fill = true;
        }
    }
    if (fill) {
        const uint8_t hide = rdram[layout + 0x19u];
        rdram[layout + 0x19u] = 0u;
        callGuest(ctx, kIdBaseTrans, {layout});
        rdram[layout + 0x19u] = hide;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        const Saved& k = saved[i];
        wr32(rdram, e + 0x2Cu, k.flags);
        wr32(rdram, e + 0x64u, k.colour);
        wrF(rdram, e + 0x54u, k.y);
        wrF(rdram, e + 0x58u, k.sclX);
        wrF(rdram, e + 0x5Cu, k.sclY);
    }
    if (gaugeOnly) midBossRestore(rdram);
}

void bossGauge(ps2::CpuContext& ctx, uint32_t bar, uint32_t boss, uint32_t fillEnt, uint32_t lagEnt,
               uint32_t hideA = 0u, bool vertical = false) {
    uint8_t* rdram = ctx.rdram;
    const int32_t build = static_cast<int32_t>(rd32(rdram, boss + 0x5B4u));
    float stun = rdF(rdram, boss + 0x17CCu) / kStunTime;
    if ((build > 0 || stun > 0.0f) && g_bossSeen[bar] != boss) g_bossSeen[bar] = boss;
    const auto seen = g_bossSeen.find(bar);
    if (seen == g_bossSeen.end() || seen->second != boss) return;
    const uint32_t ent = rd32(rdram, bar + 0x4u);
    const uint32_t count = rd32(rdram, bar + 0xCu);
    if (!inGuest(fillEnt) || !inGuest(lagEnt) || !inGuest(ent) || count == 0u || count > 64u) return;

    float& lag = g_swayLag[boss];
    if (stun > 0.0f) {
        lag = 1.0f;
    } else {
        stun = static_cast<float>(build) / kStunFull;
        lag = std::max(0.0f, lag - kSwayLagStep);
    }
    stun = std::clamp(stun, 0.0f, 1.0f);

    struct Saved {
        uint32_t flags, colour;
        float x, y, sclX, sclY;
    };
    std::vector<Saved> saved(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        saved[i] = {rd32(rdram, e + 0x2Cu), rd32(rdram, e + 0x64u), rdF(rdram, e + 0x50u),
                    rdF(rdram, e + 0x54u),  rdF(rdram, e + 0x58u),  rdF(rdram, e + 0x5Cu)};
    }
    if (fillEnt < ent || lagEnt < ent || (fillEnt - ent) / 0xACu >= count || (lagEnt - ent) / 0xACu >= count) return;
    const Saved& fs = saved[(fillEnt - ent) / 0xACu];
    if ((fs.flags & kEntActive) == 0u) return;

    const uint32_t root = rd32(rdram, fillEnt + 0x20u);
    if (vertical) {
        const float fillW = rdF(rdram, fillEnt + 0x68u) * fs.sclX;
        const float fyBase = rdF(rdram, fillEnt + 0x44u);
        const float lyBase = rdF(rdram, lagEnt + 0x44u);
        const float fullH = rdF(rdram, fillEnt + 0x6Cu) * (fyBase > 0.001f ? fs.sclY / fyBase : fs.sclY);
        const float x0 = fs.x + 0.5f * fillW;
        const float bottom = fs.y + fullH;
        const float shift = 0.75f * fillW + 2.0f;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t e = ent + i * 0xACu;
            const Saved& k = saved[i];
            if (e == hideA && hideA != fillEnt) {
                wrF(rdram, e + 0x50u, x0 + shift + (k.x - x0) * 0.5f);
                wrF(rdram, e + 0x54u, fs.y);
                wrF(rdram, e + 0x58u, k.sclX * 0.5f);
                wrF(rdram, e + 0x5Cu, rdF(rdram, e + 0x6Cu) > 0.001f ? fullH / rdF(rdram, e + 0x6Cu) : 1.0f);
                wr32(rdram, e + 0x64u, kLastBossTrack);
                wr32(rdram, e + 0x2Cu, k.flags & ~kEntNoDraw);
                continue;
            }
            if ((e != fillEnt && e != lagEnt) || (k.flags & kEntNoDraw) != 0u) {
                wr32(rdram, e + 0x2Cu, k.flags | kEntNoDraw);
                continue;
            }
            const float base = (e == fillEnt) ? fyBase : lyBase;
            const float amount = (e == fillEnt) ? stun : lag;
            wrF(rdram, e + 0x50u, x0 + shift + (k.x - x0) * 0.5f);
            wrF(rdram, e + 0x54u, bottom - fullH * amount);
            wrF(rdram, e + 0x58u, k.sclX * 0.5f);
            wrF(rdram, e + 0x5Cu, (base > 0.001f ? k.sclY / base : 1.0f) * amount);
            if (e == fillEnt)
                wr32(rdram, e + 0x64u, (k.colour & 0xFF000000u) | kLastBossTint);
            else if (lag <= 0.0f)
                wr32(rdram, e + 0x2Cu, k.flags | kEntNoDraw);
        }
        callGuest(ctx, kIdBaseTrans, {bar});
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t e = ent + i * 0xACu;
            const Saved& k = saved[i];
            wr32(rdram, e + 0x2Cu, k.flags);
            wr32(rdram, e + 0x64u, k.colour);
            wrF(rdram, e + 0x50u, k.x);
            wrF(rdram, e + 0x54u, k.y);
            wrF(rdram, e + 0x58u, k.sclX);
            wrF(rdram, e + 0x5Cu, k.sclY);
        }
        return;
    }

    const float fillBase = rdF(rdram, fillEnt + 0x40u);
    const float lagBase = rdF(rdram, lagEnt + 0x40u);
    const float fillH = rdF(rdram, fillEnt + 0x6Cu) * fs.sclY;
    const float y0 = fs.y - 0.5f * fillH;
    float tallest = fillH;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        if (rd32(rdram, e + 0x20u) == root && (saved[i].flags & kEntNoDraw) == 0u)
            tallest = std::max(tallest, rdF(rdram, e + 0x6Cu) * saved[i].sclY);
    }
    const float drop = 0.75f * tallest + 2.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        const Saved& k = saved[i];
        if (rd32(rdram, e + 0x20u) != root || e == root || (k.flags & kEntNoDraw) != 0u) {
            wr32(rdram, e + 0x2Cu, k.flags | kEntNoDraw);
            continue;
        }
        wrF(rdram, e + 0x54u, y0 + drop + (k.y - y0) * 0.5f);
        wrF(rdram, e + 0x5Cu, k.sclY * 0.5f);
        if (e == fillEnt) {
            wrF(rdram, e + 0x58u, (fillBase > 0.001f ? k.sclX / fillBase : 1.0f) * stun);
        } else if (e == lagEnt) {
            wrF(rdram, e + 0x58u, (lagBase > 0.001f ? k.sclX / lagBase : 1.0f) * lag);
            if (lag <= 0.0f) wr32(rdram, e + 0x2Cu, k.flags | kEntNoDraw);
        }
    }
    float uv[4];
    for (int c = 0; c < 4; ++c) uv[c] = rdF(rdram, fillEnt + 0x70u + 4u * static_cast<uint32_t>(c));
    constexpr float kSwatch[4] = {0.28f, 0.758f, 0.3005f, 0.8125f};
    for (int c = 0; c < 4; ++c) wrF(rdram, fillEnt + 0x70u + 4u * static_cast<uint32_t>(c), kSwatch[c]);
    callGuest(ctx, kIdBaseTrans, {bar});
    for (int c = 0; c < 4; ++c) wrF(rdram, fillEnt + 0x70u + 4u * static_cast<uint32_t>(c), uv[c]);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = ent + i * 0xACu;
        const Saved& k = saved[i];
        wr32(rdram, e + 0x2Cu, k.flags);
        wr32(rdram, e + 0x64u, k.colour);
        wrF(rdram, e + 0x50u, k.x);
        wrF(rdram, e + 0x54u, k.y);
        wrF(rdram, e + 0x58u, k.sclX);
        wrF(rdram, e + 0x5Cu, k.sclY);
    }
}
}  // namespace

void gh_sway_bar_frame(uint8_t* rdram) {
    if (rdram) midBossRestore(rdram);
}

// 0x0028F580 (func_0028EDD0): ordinary enemy bar ($s3 = enemy, lag entry 2).
EE_MID_HOOK(gh_sway_bar_s3) { enemySwayBar<19, 2>(ctx); }

// 0x0028FADC (func_0028EDD0): flash enemy bar ($s2 = enemy, lag entry 3).
EE_MID_HOOK(gh_sway_bar_s2) { enemySwayBar<18, 3>(ctx); }

// 0x0013CFA0 (cCockBossBar): $s0 = bar.
EE_MID_HOOK(gh_sway_bar_boss) {
    if (!gh_sway_bar) return;
    uint8_t* rdram = ctx.rdram;
    const uint32_t bar = ctx.gpr[16].u32[0];
    const uint32_t boss = inGuest(bar) ? rd32(rdram, bar + 0x9Cu) : 0u;
    if (!inGuest(bar) || !inGuest(boss) || rd32(rdram, bar + 0x94u) == 0u) return;
    const uint32_t sys = 0x747A24u;
    const uint32_t save = rd32(rdram, 0x569B70u);
    if ((rd32(rdram, sys) & 8u) != 0u || static_cast<int32_t>(rd32(rdram, sys + 8u)) < 0 ||
        static_cast<int16_t>(rd32(rdram, boss + 0x548u) & 0xFFFFu) == 0 ||
        (rd32(rdram, bar + 0xA0u) & 0x20000000u) == 0u ||
        (inGuest(save) && ((rd32(rdram, save + 0xBB8u) >> 16) & 1u) != 0u) || rdram[bar + 0x19u] != 0u)
        return;
    bossGauge(ctx, bar, boss, rd32(rdram, bar + 0xBCu), rd32(rdram, bar + 0xC0u));
}

// 0x0013EC38 (cCockLastBossBar): $s0 = bar.
EE_MID_HOOK(gh_sway_bar_last_boss) {
    if (!gh_sway_bar) return;
    uint8_t* rdram = ctx.rdram;
    const uint32_t bar = ctx.gpr[16].u32[0];
    const uint32_t boss = inGuest(bar) ? rd32(rdram, bar + 0x9Cu) : 0u;
    if (!inGuest(bar) || !inGuest(boss) || rd32(rdram, bar + 0x94u) == 0u) return;
    const uint32_t sys = 0x747A24u;
    const uint32_t save = rd32(rdram, 0x569B70u);
    if ((rd32(rdram, sys) & 8u) != 0u || static_cast<int32_t>(rd32(rdram, sys + 8u)) < 0 ||
        static_cast<int16_t>(rd32(rdram, boss + 0x548u) & 0xFFFFu) == 0 ||
        (rd32(rdram, bar + 0xA0u) & 0x20000000u) == 0u ||
        (inGuest(save) && ((rd32(rdram, save + 0xBB8u) >> 16) & 1u) != 0u) || (rd32(rdram, sys + 0x60u) & 0x80000u) != 0u)
        return;
    bossGauge(ctx, bar, boss, rd32(rdram, bar + 0xC8u), rd32(rdram, bar + 0xCCu), rd32(rdram, bar + 0xC0u), true);
}

// 0x001406CC (cCockMiddleBoss): $s2 = self, $s0 = index.
EE_MID_HOOK(gh_sway_bar_mid_boss) {
    if (!gh_sway_bar) return;
    uint8_t* rdram = ctx.rdram;
    midBossRestore(rdram);
    const uint32_t self = ctx.gpr[18].u32[0];
    const uint32_t i = ctx.gpr[16].u32[0] & 0xFFFFu;
    if (!inGuest(self) || i >= 8u || i >= rdram[self + 0x358u]) return;
    const uint32_t bar = rd32(rdram, self + 0x35Cu + 4u * i);
    const uint32_t boss = rd32(rdram, self + 0x250u + 4u * i);
    if (!inGuest(bar) || !inGuest(boss) || rdram[bar + 0x19u] != 0u) return;
    if (static_cast<int16_t>(rd32(rdram, boss + 0x548u) & 0xFFFFu) <= 0) return;
    if (static_cast<int32_t>(rd32(rdram, boss + 0x5B4u)) > 0 || rdF(rdram, boss + 0x17CCu) > 0.0f) g_midStun.insert(boss);
    midBossRestore(rdram);
}

// 0x0028EE38 (func_0028EDD0): $s0 = enemy; lets a stunned-before mid-boss draw its Sway Bar overhead.
EE_MID_HOOK(gh_sway_bar_mid_draw) {
    if (!gh_sway_bar) return;
    uint8_t* rdram = ctx.rdram;
    const uint32_t enemy = ctx.gpr[16].u32[0];
    if (!inGuest(enemy) || !g_midStun.count(enemy) || rdram[enemy + 0x616u] == 0u) return;
    int16_t hp = 0;
    std::memcpy(&hp, rdram + enemy + 0x54Au, sizeof(hp));
    if (hp <= 0) {
        g_midStun.erase(enemy);
        g_swayLag.erase(enemy);
        return;
    }
    midBossRestore(rdram);
    const uint32_t layout = rd32(rdram, enemy + 0x660u);
    if (!inGuest(layout)) return;
    g_midHidden = {enemy, layout, rdram[enemy + 0x616u], rdram[layout + 0x19u]};
    rdram[enemy + 0x616u] = 0u;
    rdram[layout + 0x19u] = 1u;
    g_gaugeOnly = enemy;
}
