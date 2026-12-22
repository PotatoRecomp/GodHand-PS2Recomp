// Moveset Presets (Style S, E, X, Y) + Signal Style Switch (SLUS_215.03).
// Game-side addresses & behavior ported from God Hand: Rearmed (GPL-3) onto our own SDK.
#include "style_presets.h"

#include "audio_mixer.h"
#include "buck_breaker.h"
#include "mot_sample.h"
#include "wav_pcm.h"

#include "../cheats/cheats.h"
#include "../common/guest_call.h"
#include "../widescreen/hud_layout.h"
#include "app/app.h"
#include "audio/audio.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#include "kernel/runtime.h"

#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#include <jni.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "app/menu.h"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

bool gh_style_switching = false;
bool gh_style_signal = true;

namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

// cCoreSaveData layout (0x14A0 bytes, reached through cCoreSave* at 0x569B70).
constexpr uint32_t kCoreSave = 0x569B70u;
constexpr uint32_t kCheckpointPointer = 0x3C264Cu;
constexpr uint32_t kSaveSize = 0x14A0u;
constexpr uint32_t kSkills = 0x12Cu;
constexpr uint32_t kCombos = 0x1B0u;
constexpr uint32_t kSetBytes = 0x24u;
constexpr int kSets = 6;
constexpr int kSlots = 6;
constexpr int kStyles = 4;
constexpr uint32_t kComboBytes = kSetBytes * kSets;
constexpr int kMoveCount = 0x72;  // 114 techniques

// Techniques screen (cSubScr kind 1, cSubScrWaza at cSubScr +0x310).
constexpr uint32_t kSubScrPointer = 0x3BD930u;
constexpr uint32_t kSubScrKind = 0x48u;
constexpr uint32_t kSubScrOpen = 0x50u;
constexpr int32_t kTechniquesKind = 1;
constexpr uint32_t kWazaOffset = 0x310u;
constexpr uint32_t kWazaState = 0x5Au;
constexpr uint32_t kWazaCursor = 0x25Cu;
constexpr uint32_t kWazaColumn = 0x284u;

// cIDBase / cIDBaseEnt offsets.
constexpr uint32_t kIdEnt = 0x04u;
constexpr uint32_t kIdEntNum = 0x0Cu;
constexpr uint32_t kEntSize = 0xACu;
constexpr uint32_t kEntSrc = 0x1Cu;
constexpr uint32_t kEntFlags = 0x2Cu;
constexpr uint32_t kEntDrawX = 0x50u;
constexpr uint32_t kEntDrawY = 0x54u;
constexpr uint32_t kEntDrawSclX = 0x58u;
constexpr uint32_t kEntDrawSclY = 0x5Cu;
constexpr uint32_t kEntKind = 0x88u;
constexpr uint32_t kEntAlign = 0x8Au;
constexpr uint32_t kEntMsg = 0x90u;
constexpr uint32_t kNoDraw = 0x08000000u;
constexpr uint8_t kIdentKindText = 2u;

// GameWork offsets.
constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kPlayerObj = kGameWork + 0x5F4u;
constexpr uint32_t kFlags5D8 = kGameWork + 0x5D8u;
constexpr uint32_t kFlags5E4 = kGameWork + 0x5E4u;
constexpr uint32_t kFlags5D8PlayerOff = 0xC0000000u;

struct Combo {
    int32_t id[kSlots];
    int8_t lv[kSlots];
    uint8_t pad[2];
    int32_t max;
};
static_assert(sizeof(Combo) == kSetBytes, "cCoreSaveCombo must be 0x24 bytes");

// Style storage in unused tail of cCoreSaveData (+0xC00..+0x1044).
constexpr uint32_t kStoreOffset = 0xC00u;
constexpr uint32_t kStoreMagic = 0x54534D4Bu;  // "KMST"
constexpr uint8_t kStoreVersion = 2u;
constexpr uint8_t kNoStyle = 0xFFu;
constexpr uint8_t kNoneKept = 1u;
constexpr uint8_t kParkedShift = 4u;
constexpr uint8_t kParkedMask = 0x70u;

struct Store {
    uint32_t magic;
    uint8_t version;
    uint8_t used;
    uint8_t active;
    uint8_t flags;
    Combo styles[kStyles][kSets];
    Combo none[kSets];
    uint32_t checksum;
};
static_assert(sizeof(Store) == 8u + (kStyles + 1) * kComboBytes + 4u, "Store layout");

struct StoreV1 {
    uint32_t magic;
    uint8_t version;
    uint8_t used;
    uint8_t active;
    uint8_t reserved;
    Combo styles[kStyles][kSets];
    uint32_t checksum;
};

constexpr uint32_t kFreeText = 0x1050u;
constexpr uint32_t kRowText = 0x1150u;
constexpr uint32_t kRowShadowText = 0x1250u;
constexpr uint32_t kHintText = 0x1300u;
constexpr uint32_t kHudText = 0x1340u;
constexpr uint32_t kHudShadowText = 0x13C0u;
constexpr uint32_t kTextEnd = 0x1440u;
static_assert(kStoreOffset + sizeof(Store) <= kFreeText, "Strings clear of Store");
static_assert(kTextEnd <= kSaveSize, "Strings fit in cCoreSaveData");

template <typename T>
uint32_t checksumOf(const T& store) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&store);
    uint32_t sum = 0x9E3779B9u;
    for (size_t i = 0; i < offsetof(T, checksum); ++i) sum = (sum ^ bytes[i]) * 0x01000193u;
    return sum;
}

enum Moment : int {
    Elsewhere = 0,
    Play = 1,
    Techniques = 2,
};

constexpr char kLetters[kStyles + 1] = "SEXY";
constexpr int32_t kStartMoves[kSets] = {-1, 0x1D, 0x25, 0x54, 0x55, 0x34};

const char* const kMoveNames[] = {
    "Left Jab 1", "Left Jab 2", "Left Jab 3", "Mach Speed Jab 1",
    "Straight 1", "Straight 2", "Straight 3", "Long Straight 1",
    "Long Straight 2", "Long Straight 3", "Left Hook 1", "Left Hook 2",
    "Left Hook 3", "Uppercut 1", "Uppercut 2", "Uppercut 3",
    "Chop", "Elbow Spin 1", "Elbow Spin 2", "Elbow Spin 3",
    "Pay Up", "Really Pay Up", "Pay Up NOW!", "Pimp Hand",
    "Pimp Smack", "Godly Smack", "Low Kick", "Low Kick 2",
    "Godly Low Kick", "Right Roundhouse 1", "Right Roundhouse 2", "Right Roundhouse 3",
    "Left Roundhouse", "Spinning Backfist", "Backfist Strike 1", "Double Spin Kick",
    "Mule Kick", "High Side Kick 1", "Rolling Sobat", "Hayamaker 1",
    "High Kick", "Knee Strike", "High Snap Kick", "Triple Side Kick",
    "Flying Triple", "Step Back Kick", "Fist of Justice", "Reverse Sweep",
    "Back Roundhouse", "Spinning Sobat", "Somersault", "One-Two Punch",
    "Barrel Roll Kick", "Expert Sobat", "Dashing Sobat", "Hand Plant Kick",
    "High Cross Kick", "Flying Knee", "Elbow Vortex", "Forearm Smash 1",
    "Palm Smash", "Reverse Hell Kick", "Double Snap Kick", "Sugar Gene Combo",
    "Floating Butterfly", "Stinging Bee", "Punch Rush", "Chin Music",
    "Invincible Fist", "Right High Knee", "Drunken Twist", "Drunken Fist 1",
    "Drunken Sweep", "Toe Touch Kick", "Drunken Fall", "Heel Drop",
    "Side Swipe", "Chin Rocker", "Rocket Uppercut", "Overhead Blow",
    "Stomping Fist", "Right Twister", "Left Twister", "Half Moon Kick",
    "Guard Breaker 1", "Charged Punch 1", "Short Uppercut 1", "Short Uppercut 2",
    "Short Uppercut 3", "Right Hook 1", "Right Hook 2", "Right Hook 3",
    "Granny Smacker", "Yes Man Kablaam", "Jab of God", "Godly Straight",
    "God Hook", "God Uppercut", "Godly Chop", "Fist of God",
    "High Side Kick 2", "High Side Kick 3", "Mach Speed Jab 2", "Forearm Smash 2",
    "Hayamaker 2", "Hayamaker of God", "Guard Break 2", "God Breaker",
    "Backfist Strike 2", "Drunken Fist 2", "Charged Punch 2", "Charged Punch 3",
    "Charged Punch 4", "God Charged Punch",
};
static_assert(static_cast<int>(sizeof(kMoveNames) / sizeof(kMoveNames[0])) == kMoveCount, "Move table size");

std::string moveName(int32_t id) {
    if (id >= 0 && id < kMoveCount) return kMoveNames[id];
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%d", id);
    return buf;
}

std::string describeCombo(const Combo& combo) {
    const int n = std::clamp(combo.max, 0, kSlots);
    if (n == 0) return "(empty)";
    std::string out;
    for (int i = 0; i < n; ++i) {
        if (i > 0) out += ", ";
        out += moveName(combo.id[i]);
    }
    return out;
}

std::mutex g_snapMutex;
GhStyleSnapshot g_snap;
uint32_t g_frameTicks = 0u;

std::atomic<int> g_moment{Elsewhere};
std::atomic<int> g_request{0};
std::atomic<int> g_globalReq{0};  // 1 = save to global file, 2 = load from global file
std::atomic<bool> g_hasGlobalFile{false};
std::atomic<uint8_t> g_globalUsed{0u};
std::atomic<bool> g_numbered{false};
std::atomic<bool> g_cycleSound{false};
std::atomic<int> g_lastStyle{-1};
std::atomic<int> g_signal{0};
std::atomic<bool> g_switchedInPlay{false};
std::atomic<int64_t> g_lastActionMs{-100000};
std::atomic<bool> g_poseRequest{false};

uint16_t g_dpadWas = 0u;
uint16_t g_triggersWas = 0u;
uint8_t g_digitWas = 0u;

constexpr int64_t kFlashMs = 667;
constexpr int64_t kBlinkMs = 133;

// Techniques & HUD message placeholders (unused "<7d>" slots in core bank 3).
constexpr uint32_t kMessageBankPointer = 0x3C23A4u;
constexpr uint16_t kRowMessage = 0x30C4u;
constexpr uint16_t kRowShadowMessage = 0x30FEu;
constexpr uint16_t kHintMessage = 0x30FFu;
constexpr uint16_t kBlankMessage = 0x30D0u;
constexpr uint16_t kHudMessage = 0x3041u;
constexpr uint16_t kHudShadowMessage = 0x3042u;
constexpr uint16_t kGamePromptMessage = 0x3010u;

constexpr float kRowX = 100.0f;
constexpr float kRowY = 78.0f;
constexpr float kTextScale = 0.65f;
constexpr float kHudX = 44.0f;
constexpr float kHudY = 332.0f;
constexpr float kHudScale = 0.65f;
constexpr int kOutlineCopies = 8;

constexpr uint16_t kL2Icon = 6u;
constexpr uint16_t kR2Icon = 7u;
constexpr uint16_t kPlus = 0x0Eu;
constexpr uint16_t kSlash = 0x2Du;
constexpr uint16_t kSpace = 0x10u;
constexpr uint16_t kEnd = 0x8001u;
constexpr uint16_t kColour = 0xB203u;
constexpr uint16_t kColourRestore = 0xB301u;
constexpr uint32_t kGold = 0x80106880u;
constexpr uint32_t kBeige = 0x8050646Eu;
constexpr uint32_t kDim = 0x80343434u;

bool g_listShown = false;
uint32_t g_hidBox = 0u;
uint32_t g_hidName = 0u;

struct HudEntryWas {
    uint32_t entry = 0u;
    uint32_t noDraw = 0u;
    float sclX = 1.0f;
    float sclY = 1.0f;
    uint8_t align = 0u;
};
HudEntryWas g_hudWas[2];
uint32_t g_hudText = 0u;
uint32_t g_hudShadow = 0u;
bool g_hudShown = false;

// Signal Style Switch: SDE voice line + roulette arm flash + host WAV SFX.
constexpr uint32_t kSnd = 0x5FEE00u;
constexpr uint32_t kSePlay = 0x2CB8A0u;
constexpr uint32_t kSeCallObj = 0x2CBA48u;
constexpr uint32_t kSeStop = 0x2CBBA0u;
constexpr uint32_t kSetEffect = 0x306528u;
constexpr uint32_t kSdeBanks = 0x76DF10u;
constexpr uint32_t kGeneBank = 3u;
constexpr uint32_t kStreamRecord = 48u;
constexpr uint32_t kStreamCallId = 0xF8u;
constexpr uint16_t kStreamLine = 14u;
constexpr int64_t kRestoreMs = 2000;
constexpr uint16_t kStyleLines[kStyles] = {8u, 2u, 12u, 6u};  // Cool, Nice, Great, Awesome
constexpr uint16_t kChainAfterSwitch = 20u;
constexpr uint32_t kStyleSfxHandle = 0x47485354u;  // "GHST"

uint32_t g_signalHandle = 0u;
uint32_t g_patchedRecord = 0u;
int64_t g_restoreAt = 0;

gh_audio::WavPcm16 g_switchSfx;
bool g_switchSfxLoaded = false;

// Style Pose (arm swing from Gene's quick turn motion 30).
constexpr uint32_t kTurnMotion = 30u;
constexpr uint32_t kFirstBone = 1u;
constexpr uint32_t kFirstArm = 5u;
constexpr uint32_t kLastBone = 16u;
constexpr int64_t kCancelMs = 100;
constexpr float kPoseFrom = 0.0f;
constexpr float kPoseTo = 14.0f;
constexpr float kPoseSpeed = 1.0f;
constexpr float kPoseStrength = 1.0f;
constexpr float kPoseEaseInMs = 200.0f;
constexpr float kPoseEaseOutMs = 300.0f;
constexpr float kPoseTorsoShare = 0.45f;

bool g_poseActive = false;
int64_t g_poseStartMs = 0;
int64_t g_poseCancelMs = 0;

int64_t steadyMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool validPointer(uint32_t p, uint32_t room = 0x100u) {
    p &= 0x1FFFFFFFu;
    return p >= 0x100000u && room < kRamSize && p < kRamSize - room;
}

uint16_t rd16(const uint8_t* ram, uint32_t a) {
    uint16_t v = 0;
    std::memcpy(&v, ram + (a & kRamMask), 2);
    return v;
}
void wr16(uint8_t* ram, uint32_t a, uint16_t v) { std::memcpy(ram + (a & kRamMask), &v, 2); }
uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v = 0;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
float rdF(const uint8_t* ram, uint32_t a) {
    float v = 0.0f;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* ram, uint32_t a, float v) { std::memcpy(ram + (a & kRamMask), &v, 4); }

uint32_t dataPointer(const uint8_t* ram) {
    const uint32_t data = rd32(ram, kCoreSave);
    return validPointer(data, kSaveSize) ? (data & kRamMask) : 0u;
}

bool everyTechnique() {
    const cheats::Cheat* c = cheats::find("CheatAllTechniques");
    return c && c->on;
}

void readCombos(const uint8_t* ram, uint32_t data, Combo (&out)[kSets]) {
    std::memcpy(out, ram + data + kCombos, kComboBytes);
}

bool equippable(const int8_t* skill, int32_t id, bool everyMove) {
    return id >= 0 && id < kMoveCount && (everyMove || skill[id] >= 0);
}

bool inSets(const Combo (&sets)[kSets], int32_t id) {
    for (int s = 0; s < kSets; ++s)
        for (int i = 0; i < sets[s].max && i < kSlots; ++i)
            if (sets[s].id[i] == id) return true;
    return false;
}

int32_t singleFallback(const Combo (&sets)[kSets], int s, int32_t first, const int8_t* skill, bool everyMove) {
    const int32_t tries[] = {first, kStartMoves[s]};
    for (const int32_t id : tries)
        if (equippable(skill, id, everyMove) && !inSets(sets, id)) return id;
    for (int32_t id = 0; id < kMoveCount; ++id)
        if (equippable(skill, id, everyMove) && !inSets(sets, id)) return id;
    for (const int32_t id : tries)
        if (equippable(skill, id, everyMove)) return id;
    for (int32_t id = 0; id < kMoveCount; ++id)
        if (equippable(skill, id, everyMove)) return id;
    return -1;
}

int fillSingles(Combo (&sets)[kSets], const int8_t* skill, bool everyMove, bool fromFirst) {
    int filled = 0;
    for (int s = 1; s < kSets; ++s) {
        if (sets[s].max >= 1) continue;
        const int32_t id = singleFallback(sets, s, fromFirst ? sets[s].id[0] : -1, skill, everyMove);
        if (id < 0) continue;
        sets[s].id[0] = id;
        sets[s].lv[0] = 0;
        sets[s].max = 1;
        ++filled;
    }
    return filled;
}

int keepEquippable(const Combo (&from)[kSets], Combo (&to)[kSets], const int8_t* skill, bool everyMove) {
    int changed = 0;
    Combo kept[kSets] = {};
    bool empty[kSets] = {};
    for (int s = 0; s < kSets; ++s) {
        const Combo& f = from[s];
        Combo& t = kept[s];
        const int n = std::clamp(f.max, 0, kSlots);
        int out = 0;
        for (int i = 0; i < n; ++i) {
            const int32_t id = f.id[i];
            if (!equippable(skill, id, everyMove)) {
                ++changed;
                continue;
            }
            t.id[out] = id;
            t.lv[out] = f.lv[i];
            ++out;
        }
        t.max = out;
        empty[s] = (n == 0);
    }
    fillSingles(kept, skill, everyMove, false);
    for (int s = 1; s < kSets; ++s)
        if (empty[s] && kept[s].max == 1) ++changed;
    std::memcpy(to, kept, sizeof(kept));
    return changed;
}

const int8_t* skillsOf(const uint8_t* ram, uint32_t data) {
    return reinterpret_cast<const int8_t*>(ram + data + kSkills);
}

bool equipped(const uint8_t* ram, uint32_t data, const Combo (&style)[kSets]) {
    Combo now[kSets];
    readCombos(ram, data, now);
    Combo want[kSets];
    keepEquippable(style, want, skillsOf(ram, data), everyTechnique());
    for (int s = 0; s < kSets; ++s) {
        if (now[s].max != want[s].max) return false;
        for (int i = 0; i < want[s].max; ++i)
            if (now[s].id[i] != want[s].id[i]) return false;
    }
    return true;
}

bool readStore(const uint8_t* ram, uint32_t data, Store& store, bool* converted = nullptr) {
    std::memcpy(&store, ram + data + kStoreOffset, sizeof(Store));
    if (store.magic == kStoreMagic && store.version == kStoreVersion && store.checksum == checksumOf(store))
        return true;
    StoreV1 old{};
    std::memcpy(&old, ram + data + kStoreOffset, sizeof(StoreV1));
    const bool wasV1 = old.magic == kStoreMagic && old.version == 1u && old.checksum == checksumOf(old);
    store = Store{};
    store.magic = kStoreMagic;
    store.version = kStoreVersion;
    store.active = kNoStyle;
    if (!wasV1) return false;
    store.used = static_cast<uint8_t>(old.used & 0x0Fu);
    std::memcpy(store.styles, old.styles, sizeof(store.styles));
    readCombos(ram, data, store.none);
    store.flags = kNoneKept;
    if (old.active < kStyles && (store.used & (1u << old.active)) && equipped(ram, data, store.styles[old.active]))
        store.active = old.active;
    if (converted) *converted = true;
    return true;
}

uint32_t checkpointOf(const uint8_t* ram, uint32_t data) {
    const uint32_t cp = rd32(ram, kCheckpointPointer) & kRamMask;
    if (!validPointer(cp, kSaveSize) || cp == data) return 0u;
    const int8_t* was = reinterpret_cast<const int8_t*>(ram + cp + kSkills);
    const int8_t* now = reinterpret_cast<const int8_t*>(ram + data + kSkills);
    for (int id = 0; id < 0x80; ++id)
        if (was[id] >= 0 && now[id] < 0) return 0u;
    return cp;
}

void writeStore(uint8_t* ram, uint32_t data, Store& store) {
    store.checksum = checksumOf(store);
    std::memcpy(ram + data + kStoreOffset, &store, sizeof(Store));
    if (const uint32_t cp = checkpointOf(ram, data)) std::memcpy(ram + cp + kStoreOffset, &store, sizeof(Store));
}

int loadStyle(uint8_t* ram, uint32_t data, const Combo (&style)[kSets]) {
    Combo combos[kSets] = {};
    const int skipped = keepEquippable(style, combos, skillsOf(ram, data), everyTechnique());
    std::memcpy(ram + data + kCombos, combos, kComboBytes);
    return skipped;
}

int stripStyles(const uint8_t* ram, uint32_t data, Store& store) {
    int removed = 0;
    for (int slot = 0; slot < kStyles; ++slot)
        if (store.used & (1u << slot))
            removed += keepEquippable(store.styles[slot], store.styles[slot], skillsOf(ram, data), false);
    if (store.flags & kNoneKept) removed += keepEquippable(store.none, store.none, skillsOf(ram, data), false);
    return removed;
}

void fillSingleSlots(uint8_t* ram, uint32_t data) {
    Combo now[kSets];
    readCombos(ram, data, now);
    if (fillSingles(now, skillsOf(ram, data), everyTechnique(), true) == 0) return;
    std::memcpy(ram + data + kCombos, now, kComboBytes);
}

uint32_t wazaScreen(uint32_t subScr) { return subScr + kWazaOffset; }

bool techniquesBrowsing(const uint8_t* ram, uint32_t subScr, bool subScreenOpen) {
    return subScreenOpen && static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) == kTechniquesKind &&
           ram[(wazaScreen(subScr) + kWazaState) & kRamMask] == 0u;
}

bool inPlay(const uint8_t* ram, uint32_t subScr, bool subScreenOpen) {
    if (subScreenOpen || !validPointer(subScr) || static_cast<int16_t>(rd32(ram, subScr + kSubScrOpen)) != 0)
        return false;
    const uint32_t player = rd32(ram, kPlayerObj);
    if (!validPointer(player, 0x700u)) return false;
    if ((rd32(ram, kFlags5D8) & kFlags5D8PlayerOff) != 0u || (rd32(ram, kFlags5E4) & 0x40u) != 0u) return false;
    if ((rd32(ram, player + 0x250u) & 0x8000u) != 0u || ram[(player + 0x2F4u) & kRamMask] != 0u) return false;
    if (ram[(player + 0x2F5u) & kRamMask] == 0x2Bu) return false;  // roulette active
    const uint32_t game = rd32(ram, 0x3BD6E8u);
    if (validPointer(game, 0x2000u) && ram[(game + 0x1AD8u) & kRamMask] != 0u) return false;  // tutorial popup
    return true;
}

void parkStyle(uint8_t* ram, uint32_t data, Store& store) {
    const int slot = store.active;
    if (store.flags & kNoneKept) loadStyle(ram, data, store.none);
    if (const uint32_t cp = checkpointOf(ram, data))
        std::memcpy(ram + cp + kCombos, ram + data + kCombos, kComboBytes);
    store.flags = static_cast<uint8_t>((store.flags & ~kParkedMask) | ((slot + 1) << kParkedShift));
    store.active = kNoStyle;
    writeStore(ram, data, store);
    LOGR("styles: Moveset Presets off: None (style %c parked)", kLetters[slot]);
}

void unparkStyle(uint8_t* ram, uint32_t data, Store& store) {
    const int slot = ((store.flags & kParkedMask) >> kParkedShift) - 1;
    store.flags = static_cast<uint8_t>(store.flags & ~kParkedMask);
    if (slot >= 0 && slot < kStyles && (store.used & (1u << slot))) {
        readCombos(ram, data, store.none);
        store.flags = static_cast<uint8_t>(store.flags | kNoneKept);
        loadStyle(ram, data, store.styles[slot]);
        store.active = static_cast<uint8_t>(slot);
        g_lastStyle = slot;
        g_lastActionMs = steadyMs();
        LOGR("styles: Moveset Presets on: style %c restored", kLetters[slot]);
    }
    writeStore(ram, data, store);
}

void playSwitchSfx(ps2::CpuContext& ctx) {
    if (!g_switchSfxLoaded || !ctx.rt || !ctx.rt->audio) return;
    const float gain = 0.7f * gh_effects_gain();
    if (gain <= 0.0001f) return;
    ctx.rt->audio->stop_voice(kStyleSfxHandle);
    ctx.rt->audio->push_stream_pcm16(kStyleSfxHandle, g_switchSfx.stereo.data(), g_switchSfx.stereo.size() / 2u,
                                     g_switchSfx.sampleRate, gain);
}

uint16_t glyph(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<uint16_t>(0x40 + (c - 'A'));
    if (c >= 'a' && c <= 'z') return static_cast<uint16_t>(0x5A + (c - 'a'));
    if (c >= '0' && c <= '9') return static_cast<uint16_t>(0x36 + (c - '0'));
    if (c == ':') return 0x31u;
    if (c == '-') return 0x1Fu;
    if (c == '+') return kPlus;
    if (c == '/') return kSlash;
    return kSpace;
}

void appendText(std::vector<uint16_t>& out, const char* text) {
    for (const char* c = text; *c; ++c) out.push_back(glyph(*c));
}

void colourOn(std::vector<uint16_t>& out, uint32_t colour) {
    out.insert(out.end(), {kColour, static_cast<uint16_t>(colour >> 16), static_cast<uint16_t>(colour & 0xFFFFu)});
}

void writeText(uint8_t* ram, uint32_t address, std::vector<uint16_t> text, uint32_t room) {
    const size_t most = room / sizeof(uint16_t);
    if (text.size() > most) {
        text.resize(most);
        text.back() = kEnd;
    }
    std::memcpy(ram + (address & kRamMask), text.data(), text.size() * sizeof(uint16_t));
}

bool pointMessage(uint8_t* ram, uint16_t id, uint32_t text) {
    const uint32_t holder = rd32(ram, kMessageBankPointer);
    if (!validPointer(holder)) return false;
    const uint32_t bank = rd32(ram, holder + 0xCu);
    if (!validPointer(bank, 0x1000u)) return false;
    const uint32_t word = bank + (static_cast<uint32_t>(id) - 0x3000u) * 8u + 4u;
    if (rd32(ram, word) != text - bank) wr32(ram, word, text - bank);
    return true;
}

uint32_t partOf(const uint8_t* ram, uint32_t waza, int id) {
    return rd32(ram, waza + 0x80u + 4u * static_cast<uint32_t>(id));
}

void setNoDraw(uint8_t* ram, uint32_t entry, bool hidden) {
    if (!validPointer(entry, kEntSize)) return;
    const uint32_t flags = rd32(ram, entry + kEntFlags);
    wr32(ram, entry + kEntFlags, hidden ? (flags | kNoDraw) : (flags & ~kNoDraw));
}

void restoreFromSource(uint8_t* ram, uint32_t entry) {
    const uint32_t src = rd32(ram, entry + kEntSrc);
    if (!validPointer(src, 0x60u)) return;
    wrF(ram, entry + kEntDrawSclX, rdF(ram, src + 0x28u));
    wrF(ram, entry + kEntDrawSclY, rdF(ram, src + 0x2Cu));
    ram[(entry + kEntAlign) & kRamMask] = ram[(src + 0x54u) & kRamMask];
}

int hudLayoutState(const uint8_t* ram, uint32_t layout, uint32_t& text, uint32_t& shadow) {
    if (!validPointer(layout, 0x10u) || rd32(ram, layout + kIdEntNum) != 6u) return 0;
    const uint32_t entries = rd32(ram, layout + kIdEnt);
    if (!validPointer(entries, 6u * kEntSize)) return 0;
    text = (entries + 4u * kEntSize) & kRamMask;
    shadow = (entries + 5u * kEntSize) & kRamMask;
    for (const uint32_t e : {text, shadow}) {
        const uint16_t msg = rd16(ram, e + kEntMsg);
        if (ram[(e + kEntKind) & kRamMask] != kIdentKindText ||
            (msg != 0u && msg != kHudMessage && msg != kHudShadowMessage && msg != kGamePromptMessage))
            return 0;
    }
    if (rd16(ram, text + kEntMsg) == kGamePromptMessage && (rd32(ram, text + kEntFlags) & kNoDraw) == 0u) return 2;
    return 1;
}

void claimHudEntry(const uint8_t* ram, int i, uint32_t entry) {
    HudEntryWas& was = g_hudWas[i];
    if (was.entry == entry) return;
    was.entry = entry;
    was.noDraw = rd32(ram, entry + kEntFlags) & kNoDraw;
    was.sclX = rdF(ram, entry + kEntDrawSclX);
    was.sclY = rdF(ram, entry + kEntDrawSclY);
    was.align = ram[(entry + kEntAlign) & kRamMask];
}

void releaseHudEntries(uint8_t* ram) {
    for (int i = 0; i < 2; ++i) {
        HudEntryWas& was = g_hudWas[i];
        if (was.entry == 0u || !validPointer(was.entry, kEntSize)) {
            was.entry = 0u;
            continue;
        }
        if (i == 1) wr32(ram, was.entry + kEntFlags, (rd32(ram, was.entry + kEntFlags) & ~kNoDraw) | was.noDraw);
        wrF(ram, was.entry + kEntDrawSclX, was.sclX);
        wrF(ram, was.entry + kEntDrawSclY, was.sclY);
        ram[(was.entry + kEntAlign) & kRamMask] = was.align;
        restoreFromSource(ram, was.entry);
        was.entry = 0u;
    }
    g_hudShown = false;
}

std::vector<uint16_t> buildHudText(const Store& store, bool colours) {
    const bool line = g_numbered.load(std::memory_order_relaxed);
    const int64_t now = steadyMs();
    const bool blinkOn = (now / kBlinkMs) % 2 == 0;
    const bool flash = now - g_lastActionMs.load(std::memory_order_relaxed) < kFlashMs;
    std::vector<uint16_t> out;
    if (!colours && !line) {
        for (int slot = 0; slot < kStyles; ++slot) out.insert(out.end(), kOutlineCopies, glyph(kLetters[slot]));
        out.push_back(kEnd);
        return out;
    }
    for (int slot = 0; slot < kStyles; ++slot) {
        if (line && slot > 0) out.push_back(kSpace);
        const bool used = (store.used & (1u << slot)) != 0u;
        uint32_t colour = kBeige;
        if (used && store.active == slot)
            colour = (flash && !blinkOn && g_lastStyle.load(std::memory_order_relaxed) == slot) ? kBeige : kGold;
        else if (!used)
            colour = kDim;
        if (colours) colourOn(out, colour);
        out.push_back(glyph(kLetters[slot]));
    }
    out.push_back(kEnd);
    return out;
}

std::vector<uint16_t> buildRowText(const Store& store, bool colours) {
    std::vector<uint16_t> out;
    appendText(out, "Style: ");
    for (int at = 0; at <= kStyles; ++at) {
        if (at > 0) appendText(out, " / ");
        const int slot = at - 1;
        const bool on = slot < 0 ? store.active >= kStyles : store.active == slot;
        const bool used = slot < 0 || (store.used & (1u << slot)) != 0u;
        const uint32_t colour = on ? kGold : used ? 0u : kDim;
        if (colours && colour) colourOn(out, colour);
        if (slot < 0)
            appendText(out, "None");
        else
            out.push_back(glyph(kLetters[slot]));
        if (colours && colour) out.push_back(kColourRestore);
    }
    out.push_back(kEnd);
    return out;
}

std::vector<uint16_t> buildHintText() {
    if (g_numbered.load(std::memory_order_relaxed)) {
        std::vector<uint16_t> out;
        appendText(out, "0-4 Style");
        out.push_back(kEnd);
        return out;
    }
    std::vector<uint16_t> out{kL2Icon, kSpace, kR2Icon};
    appendText(out, "Cycle Style");
    out.push_back(kEnd);
    return out;
}

void updateHudIndicator(uint8_t* ram, uint32_t layout) {
    uint32_t text = 0u, shadow = 0u;
    const int state = hudLayoutState(ram, layout, text, shadow);
    if (state == 0) return;
    if (!gh_style_switching) {
        if (g_hudWas[0].entry == 0u && g_hudWas[1].entry == 0u) return;
        if (state == 2) {
            releaseHudEntries(ram);
        } else {
            setNoDraw(ram, text, true);
            setNoDraw(ram, shadow, true);
            g_hudWas[0].entry = g_hudWas[1].entry = 0u;
            g_hudShown = false;
        }
        restoreFromSource(ram, text);
        restoreFromSource(ram, shadow);
        return;
    }
    if (state == 2) {
        releaseHudEntries(ram);
        restoreFromSource(ram, text);
        restoreFromSource(ram, shadow);
        return;
    }
    claimHudEntry(ram, 0, text);
    claimHudEntry(ram, 1, shadow);
    const uint32_t data = dataPointer(ram);
    Store store{};
    const bool show = data != 0u && readStore(ram, data, store) && store.active < kStyles;
    g_hudText = text;
    g_hudShadow = shadow;
    if (!show) {
        g_hudShown = false;
        setNoDraw(ram, text, true);
        setNoDraw(ram, shadow, true);
        return;
    }
    writeText(ram, data + kHudText, buildHudText(store, true), kHudShadowText - kHudText);
    writeText(ram, data + kHudShadowText, buildHudText(store, false), kTextEnd - kHudShadowText);
    if (!pointMessage(ram, kHudMessage, data + kHudText) || !pointMessage(ram, kHudShadowMessage, data + kHudShadowText))
        return;
    for (const uint32_t e : {text, shadow}) {
        wr16(ram, e + kEntMsg, e == text ? kHudMessage : kHudShadowMessage);
        ram[(e + kEntAlign) & kRamMask] = 0u;
        wrF(ram, e + kEntDrawSclX, kHudScale);
        wrF(ram, e + kEntDrawSclY, kHudScale);
        setNoDraw(ram, e, false);
    }
    g_hudShown = true;
}

void onLayoutMove(ps2::CpuContext& ctx) {
    uint8_t* ram = ctx.rdram;
    const uint32_t layout = ctx.gpr[4].u32[0] & kRamMask;
    updateHudIndicator(ram, layout);
    const uint32_t subScr = rd32(ram, kSubScrPointer) & kRamMask;
    if (!validPointer(subScr, 0x1000u) || layout != (wazaScreen(subScr) & kRamMask)) return;
    const uint32_t waza = wazaScreen(subScr);
    const uint32_t data = dataPointer(ram);
    const bool enabled = gh_style_switching;
    const bool show = enabled && data != 0u && static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) == kTechniquesKind &&
                      ram[(waza + kWazaState) & kRamMask] == 0u;
    const uint32_t text = partOf(ram, waza, 0x23);
    const uint32_t shadow = partOf(ram, waza, 0x24);
    const uint32_t hintEntry = partOf(ram, waza, 57);
    const uint32_t hintShadow = partOf(ram, waza, 58);
    g_listShown = false;
    if (!show) {
        if (g_hidBox) setNoDraw(ram, g_hidBox, false);
        if (g_hidName) setNoDraw(ram, g_hidName, false);
        g_hidBox = g_hidName = 0u;
        for (const uint32_t entry : {hintEntry, hintShadow})
            if (validPointer(entry, kEntSize) && rd16(ram, entry + kEntMsg) == kHintMessage)
                wr16(ram, entry + kEntMsg, kBlankMessage);
        if (!enabled) {
            for (const uint32_t e : {text, shadow}) {
                if (validPointer(e, kEntSize) &&
                    (rd16(ram, e + kEntMsg) == kRowMessage || rd16(ram, e + kEntMsg) == kRowShadowMessage)) {
                    setNoDraw(ram, e, true);
                    restoreFromSource(ram, e);
                }
            }
        }
        return;
    }
    if (!validPointer(text, kEntSize) || !validPointer(shadow, kEntSize)) return;
    Store store{};
    readStore(ram, data, store);
    writeText(ram, data + kRowText, buildRowText(store, true), kRowShadowText - kRowText);
    writeText(ram, data + kRowShadowText, buildRowText(store, false), kHintText - kRowShadowText);
    writeText(ram, data + kHintText, buildHintText(), kHudText - kHintText);
    if (!pointMessage(ram, kRowMessage, data + kRowText) ||
        !pointMessage(ram, kRowShadowMessage, data + kRowShadowText) ||
        !pointMessage(ram, kHintMessage, data + kHintText))
        return;
    setNoDraw(ram, text, false);
    wr16(ram, text + kEntMsg, kRowMessage);
    wr16(ram, shadow + kEntMsg, kRowShadowMessage);
    for (const uint32_t e : {text, shadow}) {
        if (validPointer(e, kEntSize)) {
            wrF(ram, e + kEntDrawSclX, kTextScale);
            wrF(ram, e + kEntDrawSclY, kTextScale);
        }
    }
    const uint32_t entries = rd32(ram, waza + 0x4u);
    const uint32_t box = validPointer(entries, 0x4000u) ? entries + 57u * kEntSize : 0u;
    setNoDraw(ram, box, true);
    g_hidBox = validPointer(box, kEntSize) ? box : 0u;
    setNoDraw(ram, partOf(ram, waza, 0x26), true);
    setNoDraw(ram, partOf(ram, waza, 0x27), true);
    const uint32_t name = partOf(ram, waza, 0x25);
    setNoDraw(ram, name, true);
    g_hidName = validPointer(name, kEntSize) ? name : 0u;
    for (const uint32_t entry : {hintEntry, hintShadow})
        if (validPointer(entry, kEntSize) && rd16(ram, entry + kEntMsg) == kBlankMessage)
            wr16(ram, entry + kEntMsg, kHintMessage);
    g_listShown = true;
}

uint32_t sdeRecords(const uint8_t* ram, uint32_t bank, int16_t& count) {
    const uint32_t at = kSdeBanks + bank * 0x20u;
    count = static_cast<int16_t>(rd32(ram, at) & 0xFFFFu);
    const uint32_t list = rd32(ram, at + 4u);
    return count > 0 && validPointer(list, static_cast<uint32_t>(count) * 0x30u) ? (list & kRamMask) : 0u;
}

uint32_t sdeStreamRecord(const uint8_t* ram, uint32_t bank) {
    int16_t count = 0;
    const uint32_t list = sdeRecords(ram, bank, count);
    if (!list || count <= static_cast<int16_t>(kStreamRecord)) return 0u;
    const uint32_t r = list + kStreamRecord * 0x30u;
    return (ram[r + 6u] == 0x31u || r == g_patchedRecord) && (ram[r + 0xFu] & 0x80u) == 0u ? r : 0u;
}

void writeSdeLine(uint8_t* ram, uint32_t record, uint8_t type, uint16_t line) {
    ram[record + 6u] = type;
    ram[record + 0x28u] = static_cast<uint8_t>(line);
    ram[record + 0x29u] = static_cast<uint8_t>(line >> 8);
}

void restoreSdeRecord(uint8_t* ram) {
    if (g_patchedRecord && validPointer(g_patchedRecord, 0x30u) && ram[g_patchedRecord + 6u] == 0x30u)
        writeSdeLine(ram, g_patchedRecord, 0x31u, kStreamLine);
    g_patchedRecord = 0u;
}

void playStyleVoice(ps2::CpuContext& ctx, uint32_t gene, int slot) {
    uint8_t* ram = ctx.rdram;
    const uint32_t record = sdeStreamRecord(ram, kGeneBank);
    if (!record || ((rd32(ram, record + 0x28u) & 0xFFFFu) != kStreamLine && record != g_patchedRecord)) return;
    if (g_signalHandle) callGuest(ctx, kSeStop, {kSnd, g_signalHandle});
    writeSdeLine(ram, record, 0x30u, kStyleLines[slot]);
    g_patchedRecord = record;
    g_restoreAt = steadyMs() + kRestoreMs;
    g_signalHandle = callGuestValue(ctx, kSeCallObj, {kSnd, 0u, kStreamCallId, gene, 0u, 0u, 0u, 0u});
}

void flashGeneArm(ps2::CpuContext& ctx, uint32_t gene) {
    const uint8_t* ram = ctx.rdram;
    const uint32_t data = dataPointer(ram);
    uint8_t costume = 0u;
    if (data) {
        const uint8_t loaded = ram[data + 0xAFu];
        costume = (loaded < 8u) ? loaded : ram[data + 0xAEu];
    }
    if (costume < 8u && (costume & 1u) == 0u && (rd32(ram, gene + 0x15F4u) & 0x10u) == 0u)
        callGuest(ctx, kSetEffect, {0u, 0xEu, gene, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu});
}

void widenChainWindow(uint8_t* ram, uint32_t gene) {
    const uint16_t index = rd16(ram, gene + 0x5E0u);
    const uint16_t set = rd16(ram, gene + 0x5E2u);
    const uint16_t count = rd16(ram, gene + 0x5F0u);
    if (index == 0u || set != 0u || count == 0u || count >= kChainAfterSwitch) return;
    wr16(ram, gene + 0x5F0u, kChainAfterSwitch);
}

bool geneIsFree(const uint8_t* ram, uint32_t gene) {
    return ram[(gene + 0x2F4u) & kRamMask] == 0u && ram[(gene + 0x2F5u) & kRamMask] <= 3u;
}

uint32_t turnMotionAddr(const uint8_t* ram, uint32_t gene) {
    const uint32_t pack = rd32(ram, gene + 0x304u) & kRamMask;
    if (!validPointer(pack, 8u) || rd32(ram, pack) <= kTurnMotion) return 0u;
    const uint32_t motion = (pack + rd32(ram, pack + 4u + 4u * kTurnMotion)) & kRamMask;
    return validPointer(motion, 8u) && std::memcmp(ram + motion, "mtb3", 4) == 0 ? motion : 0u;
}

std::filesystem::path globalPresetPath() {
    return app::StorageDir() / "style_presets.bin";
}

bool readGlobalStore(Store& out) {
    const std::filesystem::path path = globalPresetPath();
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto sz = in.tellg();
    if (sz != static_cast<std::streamoff>(sizeof(Store))) return false;
    in.seekg(0, std::ios::beg);
    Store st{};
    if (!in.read(reinterpret_cast<char*>(&st), sizeof(Store))) return false;
    if (st.magic != kStoreMagic || st.version != kStoreVersion || st.checksum != checksumOf(st)) return false;
    out = st;
    return true;
}

bool writeGlobalStore(Store store) {
    const std::filesystem::path dir = app::StorageDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path path = globalPresetPath();
    const std::filesystem::path tmp = dir / "style_presets.bin.tmp";
    store.magic = kStoreMagic;
    store.version = kStoreVersion;
    store.checksum = checksumOf(store);
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(&store), sizeof(Store));
        out.flush();
        if (!out.good()) return false;
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

void refreshGlobalFileMeta() {
    Store st{};
    if (readGlobalStore(st)) {
        g_hasGlobalFile.store(true, std::memory_order_relaxed);
        g_globalUsed.store(static_cast<uint8_t>(st.used & 0x0Fu), std::memory_order_relaxed);
    } else {
        g_hasGlobalFile.store(false, std::memory_order_relaxed);
        g_globalUsed.store(0u, std::memory_order_relaxed);
    }
}

std::string formatSlotList(uint8_t used) {
    std::string out;
    for (int i = 0; i < kStyles; ++i) {
        if (used & (1u << i)) {
            if (!out.empty()) out += "/";
            out.push_back(kLetters[i]);
        }
    }
    return out;
}

}  // namespace

void gh_style_presets_init() {
    refreshGlobalFileMeta();
    if (g_switchSfxLoaded) return;
    std::vector<uint8_t> raw;
#ifdef PS2RECOMP_ANDROID
    if (!ps2::android_host::ReadAssetBytes("sfx/style_switch.wav", raw)) {
        LOGR("styles: sfx/style_switch.wav not found in APK assets");
        return;
    }
#else
    const std::filesystem::path p = app::ExeDir() / "resources" / "sfx" / "style_switch.wav";
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        LOGR("styles: %s not found", p.string().c_str());
        return;
    }
    raw.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
#endif
    if (gh_audio::parseWavPcm16(raw.data(), raw.size(), g_switchSfx)) {
        g_switchSfxLoaded = true;
        LOGR("styles: loaded style_switch.wav (%u Hz, %zu stereo frames)", g_switchSfx.sampleRate,
             g_switchSfx.stereo.size() / 2u);
    } else {
        LOGR("styles: failed to parse style_switch.wav (%zu bytes)", raw.size());
    }
}

void gh_style_presets_pad(input::Pad& p) {
    const uint16_t active = static_cast<uint16_t>(~p.buttons);
    constexpr uint16_t kDpad[kStyles] = {input::ds2::kUp, input::ds2::kRight, input::ds2::kDown, input::ds2::kLeft};
    constexpr uint16_t kAllDpad = input::ds2::kUp | input::ds2::kRight | input::ds2::kDown | input::ds2::kLeft;
    const uint16_t dpad = static_cast<uint16_t>(active & kAllDpad);
    const uint16_t pressed = static_cast<uint16_t>(dpad & ~g_dpadWas);
    g_dpadWas = dpad;

    const uint16_t triggers = static_cast<uint16_t>(active & (input::ds2::kL2 | input::ds2::kR2));
    const uint16_t pulled = static_cast<uint16_t>(triggers & ~g_triggersWas);
    g_triggersWas = triggers;

    int digit = -1;
#if !defined(PS2RECOMP_ANDROID)
    if (!app::menu::Open()) {
        HWND fg = GetForegroundWindow();
        HWND own = static_cast<HWND>(app::Window());
        if (fg && own && (fg == own || IsChild(own, fg))) {
            uint8_t curDigits = 0u;
            for (int d = 0; d <= kStyles; ++d) {
                const bool down = ((GetAsyncKeyState('0' + d) & 0x8000) != 0) ||
                                  ((GetAsyncKeyState(VK_NUMPAD0 + d) & 0x8000) != 0);
                if (down) curDigits |= static_cast<uint8_t>(1u << d);
            }
            const uint8_t newly = static_cast<uint8_t>(curDigits & ~g_digitWas);
            g_digitWas = curDigits;
            for (int d = 0; d <= kStyles; ++d) {
                if (newly & (1u << d)) {
                    digit = d;
                    g_numbered.store(true, std::memory_order_relaxed);
                    break;
                }
            }
            if (digit < 0 && input::AnyGamepadConnected() && active != 0u) {
                const input::Pad raw = input::PollRaw(0);
                if (raw.connected && (raw.buttons != 0xFFFFu ||
                    std::abs(int(raw.lx) - 0x80) > 28 || std::abs(int(raw.ly) - 0x80) > 28)) {
                    g_numbered.store(false, std::memory_order_relaxed);
                }
            }
        } else {
            g_digitWas = 0u;
        }
    } else {
        g_digitWas = 0u;
    }
#endif

    if (!gh_style_switching) return;
    const int moment = g_moment.load(std::memory_order_relaxed);
    if (moment == Techniques) {
        if (pulled & input::ds2::kR2)
            g_request.store(21, std::memory_order_relaxed);
        else if (pulled & input::ds2::kL2)
            g_request.store(22, std::memory_order_relaxed);
        else if (digit >= 0)
            g_request.store(digit + 1, std::memory_order_relaxed);
        p.buttons = static_cast<uint16_t>(p.buttons | input::ds2::kL2 | input::ds2::kR2);
    } else if (moment == Play) {
        if (digit >= 1 && digit <= kStyles) {
            g_request.store(10 + digit, std::memory_order_relaxed);
            return;
        }
        for (int i = 0; i < kStyles; ++i) {
            if (pressed & kDpad[i]) {
                g_request.store(11 + i, std::memory_order_relaxed);
                break;
            }
        }
    }
}

namespace {
void refreshSnapshot(const uint8_t* ram, uint32_t data, bool now, const char* statusMsg = nullptr) {
    if (!now && !statusMsg && (g_frameTicks % 15u) != 0u) return;
    GhStyleSnapshot next;
    next.valid = (data != 0u);
    next.enabled = gh_style_switching;
    next.signal = gh_style_signal;
    next.hasGlobalFile = g_hasGlobalFile.load(std::memory_order_relaxed);
    next.globalUsed = g_globalUsed.load(std::memory_order_relaxed);
    if (data != 0u) {
        Combo combos[kSets]{};
        readCombos(ram, data, combos);
        for (int s = 0; s < kSets; ++s) next.equipped[s] = describeCombo(combos[s]);
        Store st{};
        if (readStore(ram, data, st)) {
            next.used = static_cast<uint8_t>(st.used & 0x0Fu);
            next.active = (st.active < kStyles && (next.used & (1u << st.active))) ? static_cast<int>(st.active) : -1;
            for (int i = 0; i < kStyles; ++i) {
                if (next.used & (1u << i)) next.styleChain[i] = describeCombo(st.styles[i][0]);
            }
        }
    }
    std::lock_guard lk(g_snapMutex);
    if (statusMsg && statusMsg[0])
        next.status = statusMsg;
    else
        next.status = g_snap.status;
    g_snap = std::move(next);
}
}  // namespace

GhStyleSnapshot gh_style_presets_snapshot() {
    std::lock_guard lk(g_snapMutex);
    GhStyleSnapshot out = g_snap;
    out.enabled = gh_style_switching;
    out.signal = gh_style_signal;
    out.hasGlobalFile = g_hasGlobalFile.load(std::memory_order_relaxed);
    out.globalUsed = g_globalUsed.load(std::memory_order_relaxed);
    return out;
}

void gh_style_presets_select(int position) {
    if (position < 0 || position > kStyles) return;
    if (position > 0 && !gh_style_switching) {
        gh_style_switching = true;
        app::Save();
    }
    g_request.store(position + 1, std::memory_order_relaxed);
}

void gh_style_presets_save_global() {
    g_globalReq.store(1, std::memory_order_relaxed);
}

void gh_style_presets_load_global() {
    g_globalReq.store(2, std::memory_order_relaxed);
}

void gh_style_presets_frame(ps2::CpuContext& ctx) {
    ++g_frameTicks;
    uint8_t* ram = ctx.rdram;
    const uint32_t data = dataPointer(ram);
    const uint32_t subScr = rd32(ram, kSubScrPointer) & kRamMask;
    const bool subScreenOpen = validPointer(subScr, 0x1000u) && static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) >= 0;
    int moment = Elsewhere;
    if (data) {
        if (techniquesBrowsing(ram, subScr, subScreenOpen))
            moment = Techniques;
        else if (inPlay(ram, subScr, subScreenOpen))
            moment = Play;
    }
    const bool enabled = gh_style_switching;
    g_moment.store(enabled ? moment : Elsewhere, std::memory_order_relaxed);

    if (data && (moment == Play || (subScreenOpen && static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) == kTechniquesKind)))
        fillSingleSlots(ram, data);

    static bool s_everyBefore = false;
    const bool everyNow = everyTechnique();
    if (enabled && data && s_everyBefore && !everyNow) {
        Combo now[kSets];
        readCombos(ram, data, now);
        loadStyle(ram, data, now);
    }
    s_everyBefore = everyNow;

    const int request = g_request.exchange(0, std::memory_order_relaxed);
    const int globalReq = g_globalReq.exchange(0, std::memory_order_relaxed);
    Store store{};
    bool converted = false;
    if (data) readStore(ram, data, store, &converted);
    if (converted) writeStore(ram, data, store);

    char statusBuf[128] = "";
    if (globalReq == 1) {
        if (!data) {
            std::snprintf(statusBuf, sizeof(statusBuf), "No save data in memory yet.");
        } else {
            Store toSave = store;
            if (toSave.active < kStyles && (toSave.used & (1u << toSave.active))) {
                readCombos(ram, data, toSave.styles[toSave.active]);
            } else {
                readCombos(ram, data, toSave.none);
                toSave.flags = static_cast<uint8_t>(toSave.flags | kNoneKept);
            }
            if (writeGlobalStore(toSave)) {
                refreshGlobalFileMeta();
                const std::string slots = formatSlotList(toSave.used);
                if (!slots.empty())
                    std::snprintf(statusBuf, sizeof(statusBuf), "Saved global presets (%s).", slots.c_str());
                else
                    std::snprintf(statusBuf, sizeof(statusBuf), "Saved global moveset (no S/E/X/Y slots yet).");
                LOGR("styles: saved global presets to %s (used=0x%X)", globalPresetPath().string().c_str(),
                     static_cast<unsigned>(toSave.used));
            } else {
                std::snprintf(statusBuf, sizeof(statusBuf), "Failed to save global presets.");
                LOGR("styles: failed to write %s", globalPresetPath().string().c_str());
            }
        }
    } else if (globalReq == 2) {
        if (!data) {
            std::snprintf(statusBuf, sizeof(statusBuf), "No save data in memory yet.");
        } else {
            Store loaded{};
            if (!readGlobalStore(loaded)) {
                refreshGlobalFileMeta();
                std::snprintf(statusBuf, sizeof(statusBuf), "No global preset file found.");
            } else {
                if ((store.flags & kNoneKept) == 0u) {
                    readCombos(ram, data, store.none);
                    store.flags = static_cast<uint8_t>(store.flags | kNoneKept);
                }
                store.used = static_cast<uint8_t>(loaded.used & 0x0Fu);
                std::memcpy(store.styles, loaded.styles, sizeof(store.styles));
                int skipped = 0;
                if (!everyNow && store.used) skipped = stripStyles(ram, data, store);
                int targetSlot = -1;
                if (loaded.active < kStyles && (store.used & (1u << loaded.active))) {
                    targetSlot = loaded.active;
                } else {
                    for (int i = 0; i < kStyles; ++i) {
                        if (store.used & (1u << i)) {
                            targetSlot = i;
                            break;
                        }
                    }
                }
                if (targetSlot >= 0) {
                    if (!gh_style_switching) {
                        gh_style_switching = true;
                        app::Save();
                    }
                    loadStyle(ram, data, store.styles[targetSlot]);
                    store.active = static_cast<uint8_t>(targetSlot);
                    g_lastStyle.store(targetSlot, std::memory_order_relaxed);
                    g_lastActionMs.store(steadyMs(), std::memory_order_relaxed);
                } else if (loaded.flags & kNoneKept) {
                    skipped += loadStyle(ram, data, loaded.none);
                    store.active = kNoStyle;
                }
                writeStore(ram, data, store);
                const std::string slots = formatSlotList(store.used);
                if (!slots.empty() && skipped > 0)
                    std::snprintf(statusBuf, sizeof(statusBuf), "Loaded global (%s), %d locked move(s) skipped.",
                                  slots.c_str(), skipped);
                else if (!slots.empty())
                    std::snprintf(statusBuf, sizeof(statusBuf), "Loaded global presets (%s).", slots.c_str());
                else
                    std::snprintf(statusBuf, sizeof(statusBuf), "Loaded global moveset.");
                LOGR("styles: loaded global presets from %s (used=0x%X, active=%d, skipped=%d)",
                     globalPresetPath().string().c_str(), static_cast<unsigned>(store.used), targetSlot, skipped);
            }
        }
    }

    if (!enabled && globalReq != 2) {
        if (data && store.active < kStyles) parkStyle(ram, data, store);
        refreshSnapshot(ram, data, request != 0 || globalReq != 0, statusBuf[0] ? statusBuf : nullptr);
        return;
    }
    if (data && store.active >= kStyles && (store.flags & kParkedMask)) unparkStyle(ram, data, store);
    if (data && store.used && !everyNow) {
        if (stripStyles(ram, data, store) > 0) writeStore(ram, data, store);
    }

    const bool wazaOpen = data && subScreenOpen && static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) == kTechniquesKind;
    static bool s_subScreenWas = false;
    const int on = store.active < kStyles && (store.used & (1u << store.active)) ? store.active : -1;
    if (on >= 0 && !equipped(ram, data, store.styles[on])) {
        if (subScreenOpen && s_subScreenWas) {
            // Player edited/equipped moves in Pause->Techniques or Shop/Map sub-screen: persist into active style.
            readCombos(ram, data, store.styles[on]);
            writeStore(ram, data, store);
        } else if (wazaOpen || moment == Play) {
            loadStyle(ram, data, store.styles[on]);
        }
    }
    s_subScreenWas = subScreenOpen;

    if (request != 0 && data) {
        const int at = on + 1;
        int to = -1;
        if (request >= 1 && request <= 5)
            to = request - 1;
        else if (request >= 11 && request <= 14)
            to = (on >= 0 && (store.used & (1u << (request - 11)))) ? (request - 10) : -1;
        else if (request == 21 || request == 22)
            to = (moment == Techniques) ? ((at + (request == 21 ? 1 : kStyles)) % (kStyles + 1)) : -1;

        if (to >= 0 && to != at) {
            bool copied = false;
            if (on < 0) {
                readCombos(ram, data, store.none);
                store.flags = static_cast<uint8_t>(store.flags | kNoneKept);
            }
            if (to == 0) {
                if (store.flags & kNoneKept) loadStyle(ram, data, store.none);
                store.active = kNoStyle;
                std::snprintf(statusBuf, sizeof(statusBuf), "Style None (styles off).");
            } else {
                const int slot = to - 1;
                if (store.used & (1u << slot)) {
                    loadStyle(ram, data, store.styles[slot]);
                } else {
                    readCombos(ram, data, store.styles[slot]);
                    store.used = static_cast<uint8_t>(store.used | (1u << slot));
                    copied = true;
                    gh_buck_breaker_style_created(ram, at, to);
                }
                store.active = static_cast<uint8_t>(slot);
                std::snprintf(statusBuf, sizeof(statusBuf), "Style %c%s.", kLetters[slot],
                              copied ? " (new: copied equipped moves)" : "");
            }
            writeStore(ram, data, store);

            if (moment == Techniques) {
                Combo now[kSets];
                readCombos(ram, data, now);
                const uint32_t waza = wazaScreen(subScr);
                const int32_t chain = std::max(0, now[0].max);
                int8_t& cursor = reinterpret_cast<int8_t&>(ram[(waza + kWazaCursor) & kRamMask]);
                if (ram[(waza + kWazaColumn) & kRamMask] == 0u && cursor > chain) cursor = static_cast<int8_t>(chain);
                g_cycleSound.store(true, std::memory_order_relaxed);
            } else {
                g_lastStyle.store(to - 1, std::memory_order_relaxed);
                g_lastActionMs.store(steadyMs(), std::memory_order_relaxed);
                if (request >= 11 && request <= 14) {
                    g_switchedInPlay.store(true, std::memory_order_relaxed);
                    if (gh_style_signal) {
                        g_signal.store(to, std::memory_order_relaxed);
                        g_poseRequest.store(true, std::memory_order_relaxed);
                        const uint32_t gene = rd32(ram, kPlayerObj);
                        if (validPointer(gene, 0x1700u) && (rd32(ram, gene + 0x15F4u) & 0x10u) == 0u)
                            playSwitchSfx(ctx);
                    }
                }
            }
        }
    } else if (request != 0 && !data) {
        std::snprintf(statusBuf, sizeof(statusBuf), "No save data in memory yet.");
    }
    refreshSnapshot(ram, data, request != 0 || globalReq != 0, statusBuf[0] ? statusBuf : nullptr);
}

void gh_style_pose_apply(ps2::CpuContext& ctx) {
    uint8_t* ram = ctx.rdram;
    const uint32_t obj = ctx.gpr[4].u32[0] & kRamMask;
    if (g_poseRequest.exchange(false, std::memory_order_relaxed)) {
        const uint32_t player = rd32(ram, kPlayerObj) & kRamMask;
        if (validPointer(player, 0x1700u) && geneIsFree(ram, player)) {
            g_poseActive = true;
            g_poseStartMs = steadyMs();
            g_poseCancelMs = 0;
        }
    }
    if (!g_poseActive || obj != (rd32(ram, kPlayerObj) & kRamMask) || !validPointer(obj, 0x1700u)) return;

    const int64_t now = steadyMs();
    const float lengthMs = (kPoseTo - kPoseFrom) / 30.0f / kPoseSpeed * 1000.0f;
    const float t = static_cast<float>(now - g_poseStartMs);
    if (!geneIsFree(ram, obj) && g_poseCancelMs == 0) g_poseCancelMs = now;
    float weight = kPoseStrength;
    {
        const float k = std::clamp(std::min(t / kPoseEaseInMs, (lengthMs - t) / kPoseEaseOutMs), 0.0f, 1.0f);
        weight *= k * k * (3.0f - 2.0f * k);
    }
    if (g_poseCancelMs)
        weight *= std::clamp(1.0f - static_cast<float>(now - g_poseCancelMs) / static_cast<float>(kCancelMs), 0.0f, 1.0f);
    if (t >= lengthMs || (g_poseCancelMs && now - g_poseCancelMs >= kCancelMs)) g_poseActive = false;

    const uint32_t turn = turnMotionAddr(ram, obj);
    const uint32_t parts = rd32(ram, obj + 0x278u) & kRamMask;
    const uint32_t count = ram[obj + 0x2B4u];
    if (!(weight > 0.001f) || !turn || count <= kLastBone || !validPointer(parts, 4u * count)) return;

    uint32_t part[kLastBone + 1];
    for (uint32_t i = kFirstBone; i <= kLastBone; ++i) {
        part[i] = rd32(ram, parts + 4u * i) & kRamMask;
        if (!validPointer(part[i], 0x10Cu)) return;
    }

    const float swingClock = std::min(kPoseFrom + t / 1000.0f * 30.0f * kPoseSpeed, kPoseTo);
    for (uint32_t i = kFirstBone; i <= kLastBone; ++i) {
        float e[3], target[3];
        bool found[3];
        std::memcpy(e, ram + part[i] + 0x100u, 12);
        if (!std::isfinite(e[0]) || !std::isfinite(e[1]) || !std::isfinite(e[2])) continue;
        for (uint32_t c = 0; c < 3u; ++c)
            found[c] = gh_mot_sample::sample(ram + turn, kRamSize - turn, i, 3u + c, swingClock, target[c]);
        if (!found[0] && !found[1] && !found[2]) continue;
        for (int c = 0; c < 3; ++c)
            if (!found[c]) target[c] = e[c];
        float rc[3][3], ec[3];
        const float share = (i < kFirstArm) ? kPoseTorsoShare : 1.0f;
        gh_mot_sample::quatMatrix(
            gh_mot_sample::slerp(gh_mot_sample::eulerQuat(e), gh_mot_sample::eulerQuat(target), weight * share), rc);
        if (gh_mot_sample::eulerNear(rc, e, ec)) std::memcpy(ram + part[i] + 0x100u, ec, 12);
    }
}

bool gh_style_letters_on_radar() {
    return gh_style_switching && !g_numbered.load(std::memory_order_relaxed);
}

bool gh_style_on_hud_entry(uint8_t* rdram, uint32_t entry) {
    entry &= kRamMask;
    if (!rdram || !g_hudShown || (entry != g_hudText && entry != g_hudShadow)) return false;
    const float d = (!gh_style_letters_on_radar() && entry == g_hudShadow) ? 1.0f : 0.0f;
    wrF(rdram, entry + kEntDrawX, kHudX + d);
    wrF(rdram, entry + kEntDrawY, kHudY + d);
    return true;
}

int gh_style_hud_glyph(uint32_t entry, int index, float& dx, float& dy) {
    entry &= kRamMask;
    dx = dy = 0.0f;
    if (!gh_style_letters_on_radar() || !g_hudShown || (entry != g_hudText && entry != g_hudShadow) || index < 0)
        return -1;
    if (entry == g_hudText) return index < kStyles ? index : -1;
    if (index >= kStyles * kOutlineCopies) return -1;
    static constexpr float kDir[kOutlineCopies][2] = {
        {1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f},
        {1.0f, 1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {-1.0f, -1.0f},
    };
    dx = kDir[index % kOutlineCopies][0];
    dy = kDir[index % kOutlineCopies][1];
    return index / kOutlineCopies;
}

int gh_style_active_position(const uint8_t* rdram) {
    if (!rdram || !gh_style_switching) return 0;
    const uint32_t data = dataPointer(rdram);
    Store store{};
    if (!data || !readStore(rdram, data, store)) return 0;
    return (store.active < kStyles && (store.used & (1u << store.active))) ? (store.active + 1) : 0;
}

// ---- Hooks & EE_FUNC overrides ----------------------------------------------------------------------------------

// cIDBase::transText at 0x002AB1E0 ($s1 = entry, $s0 = font draw state D_005E7510):
// Put the radar style letters on the minimap's ordering list, one slot nearer than the minimap.
EE_MID_HOOK(gh_styles_text) {
    int list = -1, pos = 0;
    const uint32_t entry = ctx.gpr[17].u32[0] & kRamMask;
    if (!g_hudShown || (entry != g_hudText && entry != g_hudShadow) || !gh_style_letters_on_radar() ||
        !hud::radarSlot(list, pos))
        return;
    const uint32_t state = ctx.gpr[16].u32[0] & kRamMask;
    wr32(ctx.rdram, state + 0x58u, static_cast<uint32_t>(list));
    wr32(ctx.rdram, state + 0x5Cu, static_cast<uint32_t>(std::max(0, pos - 1)));
}

// cObjBase::SetSeqEffect (0x0014FB48): widen Square chain window & play Signal Style Switch voice/flash on Gene.
EE_FUNC(sub_0014FB48) {
    uint8_t* ram = ctx.rdram;
    const uint32_t gene = ctx.gpr[4].u32[0] & kRamMask;
    if (gene == (rd32(ram, kPlayerObj) & kRamMask)) {
        if (g_switchedInPlay.exchange(false, std::memory_order_relaxed) && validPointer(gene, 0x1700u))
            widenChainWindow(ram, gene);
        const int64_t now = steadyMs();
        if (g_patchedRecord && now >= g_restoreAt) restoreSdeRecord(ram);
        const int to = g_signal.exchange(0, std::memory_order_relaxed);
        if (to >= 1 && to <= kStyles && validPointer(gene, 0x1700u)) {
            playStyleVoice(ctx, gene, to - 1);
            flashGeneArm(ctx, gene);
        }
    }
    __imp__sub_0014FB48(ctx);
}

// cIDBase::move (0x002AAA40): shared observer for style_presets + buck_breaker.
EE_FUNC(sub_002AAA40) {
    onLayoutMove(ctx);
    gh_buck_breaker_on_layout_move(ctx);
    __imp__sub_002AAA40(ctx);
}

// cSubScrWaza::draw (0x0016DC18): plays cycle cursor sound & places "Style: None / S / E / X / Y" row.
EE_FUNC(sub_0016DC18) {
    if (g_cycleSound.exchange(false, std::memory_order_relaxed))
        callGuest(ctx, kSePlay, {kSnd, 0u, 0x15Fu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u});
    if (g_listShown) {
        uint8_t* ram = ctx.rdram;
        const uint32_t waza = ctx.gpr[4].u32[0] & kRamMask;
        const uint32_t text = partOf(ram, waza, 0x23);
        const uint32_t shadow = partOf(ram, waza, 0x24);
        if (validPointer(text, kEntSize) && validPointer(shadow, kEntSize)) {
            wrF(ram, text + kEntDrawX, kRowX);
            wrF(ram, text + kEntDrawY, kRowY);
            wrF(ram, shadow + kEntDrawX, kRowX + 1.0f);
            wrF(ram, shadow + kEntDrawY, kRowY + 1.0f);
        }
    }
    __imp__sub_0016DC18(ctx);
}

#ifdef PS2RECOMP_ANDROID
extern "C" {

JNIEXPORT jobjectArray JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeGetStyleState(
    JNIEnv* env, jclass) {
    const GhStyleSnapshot snap = gh_style_presets_snapshot();
    jclass strCls = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(18, strCls, nullptr);
    const std::string activeStr = std::to_string(snap.active);
    const std::string usedStr = std::to_string(static_cast<unsigned>(snap.used));
    const std::string globalUsedStr = std::to_string(static_cast<unsigned>(snap.globalUsed));
    const char* fields[18] = {
        snap.valid ? "1" : "0",
        snap.enabled ? "1" : "0",
        snap.signal ? "1" : "0",
        activeStr.c_str(),
        usedStr.c_str(),
        snap.status.c_str(),
        snap.equipped[0].c_str(),
        snap.equipped[1].c_str(),
        snap.equipped[2].c_str(),
        snap.equipped[3].c_str(),
        snap.equipped[4].c_str(),
        snap.equipped[5].c_str(),
        snap.styleChain[0].c_str(),
        snap.styleChain[1].c_str(),
        snap.styleChain[2].c_str(),
        snap.styleChain[3].c_str(),
        snap.hasGlobalFile ? "1" : "0",
        globalUsedStr.c_str(),
    };
    for (jsize i = 0; i < 18; ++i) {
        jstring s = env->NewStringUTF(fields[i] ? fields[i] : "");
        env->SetObjectArrayElement(arr, i, s);
        env->DeleteLocalRef(s);
    }
    env->DeleteLocalRef(strCls);
    return arr;
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeSelectStyle(
    JNIEnv*, jclass, jint position) {
    gh_style_presets_select(static_cast<int>(position));
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeSaveGlobalStyles(
    JNIEnv*, jclass) {
    gh_style_presets_save_global();
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeLoadGlobalStyles(
    JNIEnv*, jclass) {
    gh_style_presets_load_global();
}

JNIEXPORT void JNICALL Java_com_ps2recomp_android_GameMenuExtensions_nativeSetStyleFlags(
    JNIEnv*, jclass, jboolean enabled, jboolean signal) {
    {
        std::lock_guard lk(app::UiLock());
        gh_style_switching = (enabled == JNI_TRUE);
        gh_style_signal = (signal == JNI_TRUE);
    }
    app::Save();
}

}  // extern "C"
#endif
