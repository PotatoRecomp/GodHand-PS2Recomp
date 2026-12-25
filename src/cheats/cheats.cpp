// God Hand: Rearmed's cheats (src/kamite/debug_tools.cpp, GPL-3). The preview disc clamped HP inside the damage steps
// (DBG_PL_NO_DEATH / DBG_EM_NO_DEATH / DBG_EM_DIRECT_DEATH); retail dropped those checks, so the clamps are hooks in
// the retail damage steps plus per-frame refills. The rest are the developers' own switches, which retail still reads
// at GameWork +0x58C.. (0x747A2C, four words): ticked, their bit is set at every frame start.
#include "cheats.h"

#include "../gameplay/game_options.h"
#include "../gameplay/modern_controls.h"
#include "cpu/ee_abi.h"

#include <algorithm>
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
    {"CheatUnlimitedOrbs", "cheat_unlimited_orbs", false},
    {"CheatAllReels", "cheat_all_reels", false},
    {"CheatAllTechniques", "cheat_all_techniques", false},
    {"CheatMaxGold", "cheat_max_gold", false},
    {"CheatMaxHealthTension", "cheat_max_health_tension", false},
    {"CheatMaxCombo", "cheat_max_combo", false},
    {"CheatDoubleGodHand", "cheat_double_god_hand", false},
};
const int kCount = static_cast<int>(std::size(kList));
uint32_t g_costume = 0;
uint32_t g_roulette_timer = 0;

Cheat* find(const char* id) {
    for (Cheat& c : kList)
        if (std::string(id) == c.id) return &c;
    return nullptr;
}
}  // namespace cheats

namespace {
using cheats::kList;
enum { kGod, kInvincible, kOneHit, kNoDeath, kDizzy, kFreeGh, kUnlimitedOrbs, kReels, kTechniques, kGold, kHpTp, kCombo, kDoubleGh };
bool on(int i) { return kList[i].on; }

constexpr uint32_t kPlayerObj = 0x747A94;            // GameWork +0x5F4
constexpr uint32_t kRoom = 0x747A50;                 // GameWork +0x5B0 (u16; 0x0801 = Angra, 0x0806 = Azel tower top)
constexpr uint32_t kDbgWords = 0x747A2C;             // GameWork +0x58C: the preview's DBG group, words 0..3
constexpr uint32_t kCoreSave = 0x569B70;             // pointer to static 0x14A0-byte cCoreSaveData (0x5686D0)
constexpr uint32_t kCostumeNo = 0xAE;                // cCoreSaveData +0xAE (u8): even 0/2/4/6 normal, odd 1/3/5/7 double
constexpr uint32_t kPrevCostumeNo = 0xAF;            // cCoreSaveData +0xAF (u8): last loaded costume archive
constexpr uint32_t kRoomSyncRa = 0x002A6174u;        // return address of sub_001FC100 inside sub_002A5EC0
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
bool g_doubleGhActive = false;  // latched only at plXX.dat load sites so toggling mid-room never mismatches meshes/VFX
uint32_t g_costumeLatched = 0;  // 0 = Default, 1..4 = Original/Devil Hand/Karate/Carnival (base even 0/2/4/6)
uint8_t g_savedCostume = 0xFFu; // +0xAE captured at room-transition latch so sub_001FC100 never overwrites the save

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
    if (on(kUnlimitedOrbs)) {
        const uint32_t saveData = rd<uint32_t>(ram, kCoreSave);
        if (inRam(saveData, 0x160u)) {
            const uint8_t maxOrbs = std::min<uint8_t>(rd<uint8_t>(ram, saveData + 0x156u), 6u);
            for (uint32_t i = 0; i < maxOrbs; ++i) {
                wr<uint8_t>(ram, saveData + 0xA8u + i, 1u);
            }
        }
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
            } else if (max > 0 && hp < max) {
                wr(ram, em + kHp, max);  // keep enemy HP full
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
    gh_game_options_frame(ctx);
}

// The hit loop func_001FCF20 at 0x1FD038 (`addiu s3,zero,1`, then `beql v0,s3` skips the hit record): PL MUTEKI lost
// its check in retail, so a hit whose target ($s1) is Gene is skipped as in his own invulnerable frames.
EE_MID_HOOK(gh_cheat_invincible) {
    if (on(kInvincible) && ctx.gpr[17].u32[0] == rd<uint32_t>(ctx.rdram, kPlayerObj)) ctx.gpr[2].u64[0] = 1;
}

// Gene's damage step func_0012C0F8, right after HP -= damage ($s1 = Gene): God mode keeps HP >= 1.
EE_MID_HOOK(gh_cheat_player_damage) {
    gh_modern_note_contact();
    const uint32_t obj = ctx.gpr[17].u32[0];
    if (on(kGod) && inRam(obj, 0x600) && rd<int16_t>(ctx.rdram, obj + kHp) < 1) wr<int16_t>(ctx.rdram, obj + kHp, 1);
}

// The enemies' damage step func_0028FB88, right after HP -= damage ($s1 = the enemy).
EE_MID_HOOK(gh_cheat_enemy_damage) {
    const uint32_t obj = ctx.gpr[17].u32[0];
    if (!inRam(obj, 0x600)) return;
    gh_modern_note_contact();
    if (on(kOneHit))
        wr<int16_t>(ctx.rdram, obj + kHp, 0);
    else if (on(kNoDeath)) {
        const int16_t max = rd<int16_t>(ctx.rdram, obj + kHpMax);
        wr<int16_t>(ctx.rdram, obj + kHp, max > 0 ? max : 1);
    }
}

// The enemies' add-stun func_0028ED28, before the clamp reads +0x5B4 ($a0 = the enemy, $a1 = stun): the gauge full.
EE_MID_HOOK(gh_cheat_dizzy) {
    const uint32_t obj = ctx.gpr[4].u32[0];
    if (on(kDizzy) && ctx.gpr[5].s32[0] > 0 && inRam(obj, 0x600)) wr<uint32_t>(ctx.rdram, obj + 0x5B4, 100000);
}

// Costume & Double God Hand (SLUS_215.03): latch when sub_0030D5C8 (0x30D7D8) initially picks a plXX.dat archive.
EE_MID_HOOK(gh_cheat_costume_init) {
    g_doubleGhActive = on(kDoubleGh);
    g_costumeLatched = std::min(cheats::g_costume, 4u);
    g_savedCostume = 0xFFu;
}

// Room transition sub_002A5EC0 (0x2A6088, before getCostumeNo/getPrevCostumeNo): capture real +0xAE, latch both
// cheats, and invalidate +0xAF when either flipped so a player archive is reloaded cleanly.
EE_MID_HOOK(gh_cheat_costume_latch) {
    const uint32_t data = rd<uint32_t>(ctx.rdram, kCoreSave);
    const bool validData = inRam(data, 0xB0);
    g_savedCostume = validData ? rd<uint8_t>(ctx.rdram, data + kCostumeNo) : 0xFFu;
    const bool wantDouble = on(kDoubleGh);
    const uint32_t wantCostume = std::min(cheats::g_costume, 4u);
    const bool changed = (wantDouble != g_doubleGhActive) || (wantCostume != g_costumeLatched);
    g_doubleGhActive = wantDouble;
    g_costumeLatched = wantCostume;
    if (changed && validData) wr<uint8_t>(ctx.rdram, data + kPrevCostumeNo, 0xFFu);
}

// getCostumeNo__9cCoreSave (0x1FC0B8, before `jr ra`): apply costume override (preserving bit 0 in Angra) and the
// odd Double God Hand twin while active. $a0 is dereferenced cCoreSaveData (0 if uninitialized); $v0 holds +0xAE.
EE_MID_HOOK(gh_cheat_costume_get) {
    if (ctx.gpr[4].u32[0] == 0 || ctx.gpr[2].u64[0] >= 8u) return;
    if (g_costumeLatched >= 1u && g_costumeLatched <= 4u) {
        const uint64_t odd = ctx.gpr[2].u64[0] & 1ull;
        ctx.gpr[2].u64[0] = static_cast<uint64_t>((g_costumeLatched - 1u) * 2u) | odd;
    }
    if (g_doubleGhActive) ctx.gpr[2].u64[0] |= 1ull;
}

// setCostumeNo__9cCoreSaveUc (0x1FC0E4, before copying +0xAE): r806.rel maps even 0/2/4/6 -> 1/3/5/7 before
// jumping to Angra and falls through to 1 for odd values; keep the player's real saved base costume intact.
EE_MID_HOOK(gh_cheat_costume_set) {
    if ((!g_doubleGhActive && g_costumeLatched == 0u) || rd<uint16_t>(ctx.rdram, kRoom) != 0x0806u) return;
    const uint32_t data = ctx.gpr[6].u32[0];
    const uint32_t val = ctx.gpr[5].u32[0] & 0xFFu;
    if (val < 8u && (val & 1u) && inRam(data, 0xB0)) {
        const uint8_t cur = rd<uint8_t>(ctx.rdram, data + kCostumeNo);
        if (cur < 8u) ctx.gpr[5].u64[0] = static_cast<uint64_t>((cur & ~1u) | 1u);
    }
}

// sub_001FC100 (0x1FC110, between storing +0xAE and +0xAF): keep +0xAE unpolluted so saving never writes either
// cheat, while letting +0xAF keep the loaded ID so sub_002A5EC0 skips redundant reloads.
EE_MID_HOOK(gh_cheat_costume_sync) {
    if (!g_doubleGhActive && g_costumeLatched == 0u) return;
    const uint32_t data = ctx.gpr[3].u32[0];
    const uint32_t val = ctx.gpr[5].u32[0] & 0xFFu;
    if (val >= 8u || !inRam(data, 0xB0)) return;
    const bool inAngra = rd<uint16_t>(ctx.rdram, kRoom) == 0x0801u;
    if (g_costumeLatched != 0u && ctx.gpr[31].u32[0] == kRoomSyncRa && g_savedCostume < 8u) {
        const uint8_t keep = (g_doubleGhActive && !inAngra) ? static_cast<uint8_t>(g_savedCostume & ~1u) : g_savedCostume;
        wr<uint8_t>(ctx.rdram, data + kCostumeNo, keep);
    } else if (g_doubleGhActive && (val & 1u) && !inAngra) {
        wr<uint8_t>(ctx.rdram, data + kCostumeNo, static_cast<uint8_t>(val & ~1u));
    }
}

// AddHeatGage__8cHeatSysfUi (0x2A9A38, before `bnel v1, a0`): reuse r801's +25% (1.25f) tension gain branch so it
// never stacks in r801. $v1 (gpr[3]) is GameWork.room (dead after the branch); $a0 (gpr[4]) is 0x0801.
EE_MID_HOOK(gh_cheat_double_gh_tension) {
    if (on(kDoubleGh)) ctx.gpr[3].u64[0] = ctx.gpr[4].u64[0];
}
