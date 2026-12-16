// God Hand: Rearmed's cheats (src/kamite/debug_tools.cpp, GPL-3). The preview disc clamped HP inside the damage steps
// (DBG_PL_NO_DEATH / DBG_EM_NO_DEATH / DBG_EM_DIRECT_DEATH); retail dropped those checks, so the clamps are hooks in
// the retail damage steps plus per-frame refills. The rest are the developers' own switches, which retail still reads
// at GameWork +0x58C.. (0x747A2C, four words): ticked, their bit is set at every frame start.
#include "cheats.h"

#include "cpu/ee_abi.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace cheats {
// The order is the OPTIONS rows'.
Cheat kList[] = {
    {"CheatGodMode", "cheat_god_mode", false},
    {"CheatInvincible", "cheat_invincible", false},
    {"CheatOneHitKills", "cheat_one_hit_kills", false},
    {"CheatEnemiesNoDeath", "cheat_enemies_no_death", false},
    {"CheatInstantDizzy", "cheat_instant_dizzy", false},
    {"CheatFreeGodHand", "cheat_free_god_hand", false},
    {"CheatAllReels", "cheat_all_reels", false},
    {"CheatAllTechniques", "cheat_all_techniques", false},
    {"CheatMaxGold", "cheat_max_gold", false},
    {"CheatMaxHealthTension", "cheat_max_health_tension", false},
    {"CheatMaxCombo", "cheat_max_combo", false},
};
const int kCount = static_cast<int>(std::size(kList));

Cheat* find(const char* id) {
    for (Cheat& c : kList)
        if (std::string(id) == c.id) return &c;
    return nullptr;
}
}  // namespace cheats

namespace {
using cheats::kList;
enum { kGod, kInvincible, kOneHit, kNoDeath, kDizzy, kFreeGh, kReels, kTechniques, kGold, kHpTp, kCombo };
bool on(int i) { return kList[i].on; }

constexpr uint32_t kPlayerObj = 0x747A94;            // GameWork +0x5F4
constexpr uint32_t kDbgWords = 0x747A2C;             // GameWork +0x58C: the preview's DBG group, words 0..3
constexpr uint32_t kEnemyList = 0x5864F0 + 0x500;    // cEmManage: the first used slot {+4 next, +8 object}
constexpr uint32_t kHpMax = 0x548, kHp = 0x54A;      // cGameObj: shorts

// The developers' switches: {word, bit, cheat}.
struct DbgBit { uint32_t word, bit; int cheat; };
constexpr DbgBit kDbgBits[] = {
    {0, 0x00000008, kInvincible},  // PL MUTEKI: grabs and hazards skip Gene (the hit loop is the hook below)
    {0, 0x00080000, kFreeGh},      // DBG_PL_GH_COST_ZERO: tension and orbs stay full
    {2, 0x00000002, kReels},       // DBG_ALL_GOD_REEL
    {2, 0x00800000, kTechniques},  // DBG_WAZA_FULL_OPEN
    {2, 0x02000000, kGold},        // MAX_GOLD: the gold getters write 999,999 (into the save)
    {3, 0x08000000, kHpTp},        // DBG_HP_TP_MAX: the save's upgrades maxed
    {2, 0x01000000, kCombo},       // WAZA_COMBO_MAX: combo length 6 (into the save)
};
uint32_t g_forced[4] = {};  // the bits we set, so unticking clears only ours

bool inRam(uint32_t a, uint32_t size) { a &= 0x1FFFFFFF; return a >= 0x100000 && a + size <= 0x2000000; }
template <class T> T rd(const uint8_t* ram, uint32_t a) { T v; std::memcpy(&v, ram + (a & 0x1FFFFFF), sizeof v); return v; }
template <class T> void wr(uint8_t* ram, uint32_t a, T v) { std::memcpy(ram + (a & 0x1FFFFFF), &v, sizeof v); }
}  // namespace

// Frame start (0x30ADF8, right after the HUD's frame hook): refills and the developers' switches.
EE_MID_HOOK(gh_cheat_frame) {
    uint8_t* ram = ctx.rdram;
    const uint32_t player = rd<uint32_t>(ram, kPlayerObj);
    if (on(kGod) && inRam(player, 0x700)) {
        const int16_t max = rd<int16_t>(ram, player + kHpMax), hp = rd<int16_t>(ram, player + kHp);
        if (max > 0 && hp > 0 && hp < max) wr(ram, player + kHp, max);
    }
    if (on(kOneHit) || on(kNoDeath)) {
        uint32_t slot = rd<uint32_t>(ram, kEnemyList);
        for (int guard = 0; guard < 64 && inRam(slot, 16); ++guard) {
            const uint32_t em = rd<uint32_t>(ram, slot + 8);
            slot = rd<uint32_t>(ram, slot + 4);
            if (!inRam(em, 0x600)) continue;
            const uint16_t kind = rd<uint16_t>(ram, em + 0x2FE);
            const int16_t hp = rd<int16_t>(ram, em + kHp), max = rd<int16_t>(ram, em + kHpMax);
            if (kind < 0x200 || kind >= 0x280 || hp <= 0 || rd<int32_t>(ram, em + 0x250) < 0) continue;
            if (on(kOneHit)) {
                if (hp > 1) wr<int16_t>(ram, em + kHp, 1);  // dies of the next hit
            } else if (max > 0 && hp <= max / 4) {
                wr(ram, em + kHp, max);  // bars move, nobody dies
            }
        }
    }
    uint32_t want[4] = {};
    for (const DbgBit& b : kDbgBits)
        if (on(b.cheat)) want[b.word] |= b.bit;
    for (int i = 0; i < 4; ++i) {
        if (!want[i] && !g_forced[i]) continue;
        const uint32_t a = kDbgWords + 4u * i;
        wr(ram, a, (rd<uint32_t>(ram, a) | want[i]) & ~(g_forced[i] & ~want[i]));
        g_forced[i] = want[i];
    }
}

// The hit loop func_001FCF20 at 0x1FD038 (`addiu s3,zero,1`, then `beql v0,s3` skips the hit record): PL MUTEKI lost
// its check in retail, so a hit whose target ($s1) is Gene is skipped as in his own invulnerable frames.
EE_MID_HOOK(gh_cheat_invincible) {
    if (on(kInvincible) && ctx.gpr[17].u32[0] == rd<uint32_t>(ctx.rdram, kPlayerObj)) ctx.gpr[2].u64[0] = 1;
}

// Gene's damage step func_0012C0F8, right after HP -= damage ($s1 = Gene): God mode keeps HP >= 1.
EE_MID_HOOK(gh_cheat_player_damage) {
    const uint32_t obj = ctx.gpr[17].u32[0];
    if (on(kGod) && inRam(obj, 0x600) && rd<int16_t>(ctx.rdram, obj + kHp) < 1) wr<int16_t>(ctx.rdram, obj + kHp, 1);
}

// The enemies' damage step func_0028FB88, right after HP -= damage ($s1 = the enemy).
EE_MID_HOOK(gh_cheat_enemy_damage) {
    const uint32_t obj = ctx.gpr[17].u32[0];
    if (!inRam(obj, 0x600)) return;
    if (on(kOneHit))
        wr<int16_t>(ctx.rdram, obj + kHp, 0);
    else if (on(kNoDeath) && rd<int16_t>(ctx.rdram, obj + kHp) < 1)
        wr<int16_t>(ctx.rdram, obj + kHp, 1);
}

// The enemies' add-stun func_0028ED28, before the clamp reads +0x5B4 ($a0 = the enemy, $a1 = stun): the gauge full.
EE_MID_HOOK(gh_cheat_dizzy) {
    const uint32_t obj = ctx.gpr[4].u32[0];
    if (on(kDizzy) && ctx.gpr[5].s32[0] > 0 && inRam(obj, 0x600)) wr<uint32_t>(ctx.rdram, obj + 0x5B4, 100000);
}
