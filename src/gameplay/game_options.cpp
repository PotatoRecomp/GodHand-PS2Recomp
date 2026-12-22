// God Hand: Rearmed Batch 1 game options (SLUS_215.03, GPL-3 game knowledge rewritten on our SDK):
// - Skip Poker: Intro Skipper (r020 overlay patches + Clover movie skip), Hard-On (r020 overlay patches)
// - Cunt Punter (Ball Buster on women + CUNT PUNTER roulette plate swap)
// - Dead Pan (JP free roulette move unlocked by Kick Me Sign clear or All Reels + steam/red-face look)
// - Wild Curry Funk (carry & throw chairs, bar stools, pub/fruit signs with hand-following hold math)
// - Click-Stick Dash (L3 hold dashes cleanly at 30 & 60 FPS)
// - Character Detail / LOD toggle (cModel::Tag_set_scr / Tag_set_rate)
// - Radial Left/Right Stick Deadzone
#include "game_options.h"
#include "audio_mixer.h"
#include "bone_tweaks.h"
#include "buck_breaker.h"
#include "button_prompts.h"
#include "deadzone.h"
#include "modern_controls.h"
#include "npc_poses.h"
#include "punish_fit.h"
#include "punter_plate.inc"
#include "radar_glow.h"
#include "strafing_tiger.h"
#include "style_presets.h"

#include "../common/guest_call.h"
#include "../fps60/fps60.h"
#include "core/input.h"
#include "core/log.h"
#ifdef PS2RECOMP_ANDROID
#include "android/touch.h"
#endif
#include "cpu/ee_abi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

bool gh_skip_intro = false;
bool gh_unlock_hard = false;
bool gh_ball_buster_women = false;
bool gh_lift_chairs = false;
bool gh_l3_dash = false;
float gh_left_deadzone = 0.0f;
float gh_right_deadzone = 0.0f;
bool gh_character_detail = true;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kPlayerObj = kGameWork + 0x5F4u;
constexpr uint32_t kLanguage = 0x747A0Cu;
constexpr uint32_t kSaveFlags = 0x747A28u;
constexpr uint32_t kKickMeSignClear = 0x20000000u;
constexpr uint32_t kDbgWord2 = 0x747A34u;
constexpr uint32_t kSetEffect = 0x306528u;
constexpr uint32_t kKillEffect = 0x306200u;
constexpr uint32_t kPadButtons = 0x5E8242u;
constexpr uint32_t kStickBytes[4] = {0x5E8146u, 0x5E8147u, 0x5E81C6u, 0x5E81C7u};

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

// ---- r020 overlay predicates ------------------------------------------------------------------------------------
bool skipIntroEnabled() { return gh_skip_intro; }

// ---- Cunt Punter ------------------------------------------------------------------------------------------------
bool ballBusterWoman(uint32_t emNo) {
    switch (emNo) {
        case 0x215: case 0x21A: case 0x21B: case 0x21C: case 0x21D: case 0x21E: case 0x225: case 0x22C: case 0x22D:
        case 0x22E: case 0x22F: case 0x248: case 0x249: case 0x24C: case 0x24D: case 0x24E: case 0x252: case 0x25A:
            return true;
        default:
            return false;
    }
}

constexpr uint16_t kBallBusterReel = 7u;
uint32_t g_plate = 0u;

void setPlate(uint8_t* rdram, uint32_t tim, bool punter) {
    if (!inGuest(tim) || std::memcmp(rdram + tim, "TIM2", 4) != 0 || rd32(rdram, tim + 0x18u) != 0x2000u) return;
    uint16_t header = 0, w = 0, h = 0;
    std::memcpy(&header, rdram + tim + 0x1Cu, 2);
    std::memcpy(&w, rdram + tim + 0x24u, 2);
    std::memcpy(&h, rdram + tim + 0x26u, 2);
    if (w != 128u || h != 64u || header < 0x30u || header > 0x100u) return;
    uint8_t* data = rdram + tim + 0x10u + header;
    const unsigned char* want = punter ? kamite::plates::kCuntPunter : kamite::plates::kBallBuster;
    const unsigned char* other = punter ? kamite::plates::kBallBuster : kamite::plates::kCuntPunter;
    if (std::memcmp(data, want, 0x2000) == 0 || std::memcmp(data, other, 0x2000) != 0) return;
    std::memcpy(data, want, 0x2000);
}

bool punterWanted(const uint8_t* rdram, uint32_t gene) {
    if (!gh_ball_buster_women || !inGuest(gene)) return false;
    const uint32_t target = rd32(rdram, gene + 0x640u);
    return inGuest(target) && ballBusterWoman(rd32(rdram, target + 0x564u));
}

// ---- Dead Pan (always on: JP free roulette move + steam & red-face look) ----------------------------------------
constexpr uint8_t kDeadPanPhase = 41u;
struct DeadPanLook {
    uint32_t gene = 0u;
    bool active = false, steam = false;
    float fade = 1.0f;
} g_deadPan;

uint32_t meshByName(const uint8_t* rdram, uint32_t obj, const char* name) {
    uint64_t key = 0;
    for (int i = 0; i < 8 && name[i]; ++i) key |= static_cast<uint64_t>(static_cast<uint8_t>(name[i])) << (8 * i);
    uint32_t mesh = rd32(rdram, obj + 0x25Cu);
    for (int guard = 0; guard < 256 && mesh >= 0x100000u && mesh < kRamSize; ++guard) {
        const uint32_t info = rd32(rdram, mesh + 0x414u);
        uint64_t have = 0;
        if (info >= 0x100000u && info < kRamSize) std::memcpy(&have, rdram + info + 8u, sizeof(have));
        if (have == key) return mesh;
        mesh = rd32(rdram, mesh + 0x404u);
    }
    return 0u;
}

void startSteam(ps2::CpuContext& ctx, uint32_t gene) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t block = (ctx.gpr[29].u32[0] - 0x400u) & ~0xFu;
    std::memset(rdram + (block & kRamMask), 0, 0x80);
    for (uint32_t o : {0x00u, 0x04u, 0x08u, 0x0Cu, 0x30u, 0x34u, 0x38u, 0x3Cu}) wrF(rdram, block + o, 1.0f);
    for (uint32_t o : {0x1Cu, 0x2Cu, 0x6Cu}) wrF(rdram, block + o, 1.0f);
    wrF(rdram, block + 0x40u, rdF(rdram, gene + 0x114u));
    rdram[(block + 0x4Cu) & kRamMask] = 0xFFu;
    rdram[(block + 0x4Fu) & kRamMask] = 0xFFu;
    callGuestAtStack(ctx, kSetEffect, {0x58u, 7u, gene, block, 5u, 0xFFFFFFFFu}, block);
    callGuestAtStack(ctx, kSetEffect, {0x58u, 0xFu, gene, block, 0xFFFFFFFFu, 0xFFFFFFFFu}, block);
}

void paintFace(uint8_t* rdram, uint32_t gene, float fade) {
    const uint32_t head = meshByName(rdram, gene, "HD_00");
    if (!head) return;
    constexpr float base[3] = {0.9f, 0.5f, 0.5f};
    for (int i = 0; i < 3; ++i) wrF(rdram, head + 0x3A0u + 4u * static_cast<uint32_t>(i), base[i] + fade * (1.0f - base[i]));
}

void deadPanFrame(ps2::CpuContext& ctx) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t gene = rd32(rdram, kPlayerObj);
    if (gene != g_deadPan.gene || !inGuest(gene)) {
        g_deadPan = DeadPanLook{};
        g_deadPan.gene = inGuest(gene) ? gene : 0u;
        return;
    }
    const bool inMove = rdram[(gene + 0x2F5u) & kRamMask] == kDeadPanPhase;
    if (inMove && rdram[(gene + 0x2F6u) & kRamMask] >= 2u)
        g_deadPan.active = true;
    else if (g_deadPan.active && rdF(rdram, gene + 0x54Cu) <= 0.0f)
        g_deadPan.active = false;

    if (g_deadPan.active && !g_deadPan.steam) {
        startSteam(ctx, gene);
        g_deadPan.steam = true;
    } else if (!g_deadPan.active && g_deadPan.steam) {
        callGuest(ctx, kKillEffect, {gene, 5u, 2u});
        g_deadPan.steam = false;
    }
    const float step = gh_fps60_on() ? 0.05f : 0.1f;
    const float before = g_deadPan.fade;
    g_deadPan.fade = g_deadPan.active ? std::max(0.0f, g_deadPan.fade - step) : std::min(1.0f, g_deadPan.fade + step);
    if (g_deadPan.fade < 1.0f || before < 1.0f) paintFace(rdram, gene, g_deadPan.fade);
}

// ---- Wild Curry Funk (liftable chairs, bar stools, pub/fruit signs) ---------------------------------------------
constexpr uint32_t kChairId = 0x304u, kCrateId = 0x30Au;
constexpr uint32_t kPubSignId = 0x336u, kBarStoolId = 0x338u;
constexpr uint32_t kFancyChairId = 0x308u, kParkChairId = 0x414u, kFruitSignId = 0x319u;
constexpr uint32_t kGeneLeftHand = 10u, kGeneRightHand = 16u;

uint32_t g_liftSp = 0u, g_liftId = 0u;

using Mat3 = std::array<std::array<float, 3>, 3>;
Mat3 mul3(const Mat3& a, const Mat3& b) {
    Mat3 m{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
    return m;
}
Mat3 turnMatrix(float x, float y, float z) {
    const float cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y), cz = std::cos(z), sz = std::sin(z);
    const Mat3 rx{{{1, 0, 0}, {0, cx, sx}, {0, -sx, cx}}};
    const Mat3 ry{{{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}}};
    const Mat3 rz{{{cz, sz, 0}, {-sz, cz, 0}, {0, 0, 1}}};
    return mul3(mul3(rx, ry), rz);
}
Mat3 transpose3(const Mat3& a) {
    Mat3 m{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[r][c] = a[c][r];
    return m;
}
std::array<float, 4> toQuat(const Mat3& m) {
    const float tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        return {0.25f * s, (m[1][2] - m[2][1]) / s, (m[2][0] - m[0][2]) / s, (m[0][1] - m[1][0]) / s};
    }
    if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        return {(m[1][2] - m[2][1]) / s, 0.25f * s, (m[1][0] + m[0][1]) / s, (m[2][0] + m[0][2]) / s};
    }
    if (m[1][1] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        return {(m[2][0] - m[0][2]) / s, (m[1][0] + m[0][1]) / s, 0.25f * s, (m[2][1] + m[1][2]) / s};
    }
    const float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
    return {(m[0][1] - m[1][0]) / s, (m[2][0] + m[0][2]) / s, (m[2][1] + m[1][2]) / s, 0.25f * s};
}
Mat3 fromQuat(std::array<float, 4> q) {
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (float& v : q) v /= n;
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    return Mat3{{{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                 {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                 {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}}};
}
Mat3 meanRotation(const Mat3& a, const Mat3& b) {
    std::array<float, 4> qa = toQuat(a), qb = toQuat(b);
    const float dot = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    for (int i = 0; i < 4; ++i) qa[i] += (dot < 0.0f) ? -qb[i] : qb[i];
    return fromQuat(qa);
}

struct HandRef {
    Mat3 rotation;
    float origin[3];
};
const HandRef kRefBoth{{{{0.78761f, 0.21788f, 0.57636f}, {0.43872f, -0.85510f, -0.27627f}, {0.43265f, 0.47045f, -0.76908f}}},
                       {-0.2971f, 1.5561f, 0.1598f}};

struct PropKind {
    uint32_t id;
    float hold[3];
    float turn[3];
    float size;
    float middle[3];
    float refAngles[3];
    float refMiddle[3];
};
constexpr PropKind kProps[] = {
    {kChairId, {0.07f, -0.07f, -0.16f}, {-2.0f, -2.0f, 11.0f}, 1.0f, {0.0f, -0.5f, 0.27f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
    {kBarStoolId, {0.01f, -0.16f, -0.23f}, {7.0f, 0.0f, 29.0f}, 1.04f, {0.174f, -0.246f, 0.014f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
    {kFancyChairId, {0.0f, 0.01f, -0.16f}, {-13.0f, -13.0f, 3.0f}, 0.93f, {0.169f, 0.07f, -0.13f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
    {kParkChairId, {0.07f, 0.04f, -0.41f}, {-22.0f, -3.0f, 9.0f}, 1.0f, {0.0f, -0.5f, 0.27f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
    {kFruitSignId, {-0.19f, 0.06f, 0.0f}, {-37.0f, -3.0f, 12.0f}, 0.88f, {0.381f, -0.72f, -0.083f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
    {kPubSignId, {-0.19f, 0.06f, 0.0f}, {-37.0f, -3.0f, 12.0f}, 0.88f, {0.381f, -0.72f, -0.083f},
     {-75.7558f, -6.0369f, -10.1902f}, {-0.40877f, 2.15203f - 0.3f, 0.41078f}},
};
int propIndex(uint32_t id) {
    for (int i = 0; i < static_cast<int>(std::size(kProps)); ++i)
        if (kProps[i].id == id) return i;
    return -1;
}

// ---- Click-Stick Dash (L3 hold dashes at 30 & 60 FPS) -----------------------------------------------------------
uint32_t g_dashFrames = 0u;
bool g_dashArmed = false;
int g_l3Injected[2] = {-1, -1};
uint8_t g_l3Raw[2] = {0x80u, 0x80u};

void l3DashFrame(uint8_t* rdram) {
    // Restore any stick Y we injected on the previous frame if the game didn't overwrite it.
    constexpr uint32_t kYBytes[2] = {kStickBytes[1], kStickBytes[3]};
    for (int i = 0; i < 2; ++i) {
        if (g_l3Injected[i] >= 0 && rdram[kYBytes[i] & kRamMask] == static_cast<uint8_t>(g_l3Injected[i]))
            rdram[kYBytes[i] & kRamMask] = g_l3Raw[i];
        g_l3Injected[i] = -1;
    }
    if (!gh_l3_dash) {
        g_dashFrames = 0u;
        g_dashArmed = false;
        return;
    }
    uint16_t buttons = 0u;
    std::memcpy(&buttons, rdram + (kPadButtons & kRamMask), 2);
    if ((buttons & 2u) == 0u) {
        g_dashFrames = 0u;
        g_dashArmed = false;
        return;
    }
    const uint32_t perFrame = gh_fps60_on() ? 2u : 1u;
    if (g_dashFrames++ == 0u) g_dashArmed = true;
    const uint32_t gene = rd32(rdram, kPlayerObj);
    if (inGuest(gene) && g_dashArmed) {
        if (rdram[gene + 0x2F5u] == 6u || g_dashFrames > 10u * perFrame)
            g_dashArmed = false;
        else if (static_cast<int8_t>(rdram[gene + 0x627u]) < static_cast<int8_t>(2u * perFrame))
            rdram[gene + 0x627u] = static_cast<uint8_t>(2u * perFrame);
    }
    const uint8_t sx = rdram[kStickBytes[0] & kRamMask];
    const uint8_t sy = rdram[kStickBytes[1] & kRamMask];
    if (sx >= 0x60u && sx <= 0xA0u && sy >= 0x60u && sy <= 0xA0u) {
        for (int i = 0; i < 2; ++i) {
            g_l3Raw[i] = rdram[kYBytes[i] & kRamMask];
            rdram[kYBytes[i] & kRamMask] = 0x00u;
            g_l3Injected[i] = 0x00;
        }
    }
}
}  // namespace

void gh_game_options_init() {
    gh_sprint_traversal_init();
    gh_style_presets_init();
    gh_punish_fit::init();
    gh_npc_poses_mod::init();
    gh_modern_init();
}

void gh_game_options_pad(input::Pad& p) {
    gh_menu_buttons_note_rx(p.rx);
    gh_style_presets_pad(p);
    gh_modern_pad_filter(p);
}

void gh_apply_stick_deadzone(input::Pad& p) {
    gh_input::applyRadialDeadzone(p.lx, p.ly, gh_left_deadzone);
    gh_input::applyRadialDeadzone(p.rx, p.ry, gh_right_deadzone);
}

void gh_game_options_frame(ps2::CpuContext& ctx) {
    l3DashFrame(ctx.rdram);
    gh_menu_buttons_frame(ctx.rdram);
    gh_roulette_frame(ctx);
    deadPanFrame(ctx);
    gh_sway_bar_frame(ctx.rdram);
    gh_sprint_traversal_frame(ctx);
    gh_audio_mixer_frame(ctx);
    gh_camera_frame();
    gh_style_presets_frame(ctx);
    gh_buck_breaker_frame(ctx);
    gh_punish_fit::frame(ctx);
    gh_npc_poses_mod::frame(ctx);
    gh_bone_tweaks::frame(ctx.rdram);
    gh_strafing_tiger_frame(ctx);
    gh_radar_glow_frame(ctx.rdram);
    gh_button_prompts_frame(ctx);
#ifdef PS2RECOMP_ANDROID
    // Bit 0x20000000 at 0x00747A84 (GameWork +0x5E4) is set during in-game event/cutscene playback.
    touch::SetCutsceneActive((rd32(ctx.rdram, 0x00747A84u) & 0x20000000u) != 0u);
#endif
}

void gh_punter_plate_apply(uint8_t* rdram, uint32_t listAddr, uint32_t count) {
    const uint32_t gene = rd32(rdram, kPlayerObj);
    const bool want = punterWanted(rdram, gene);
    const uint32_t n = std::min(count, 36u);
    for (uint32_t j = 0; j < n; ++j) {
        uint16_t id = 0u;
        std::memcpy(&id, rdram + ((listAddr + 12u * j + 4u) & kRamMask), 2);
        if (id == kBallBusterReel) {
            g_plate = rd32(rdram, listAddr + 12u * j);
            setPlate(rdram, g_plate, want);
            break;
        }
    }
}

void gh_punter_plate_frame(uint8_t* rdram) {
    static bool s_punter = false;
    static int s_hold = 0;
    const uint32_t gene = rd32(rdram, kPlayerObj);
    const bool roulette = inGuest(gene) && rdram[gene + 0x2F4u] == 0u && rdram[gene + 0x2F5u] == 0x2Bu;
    if (roulette) {
        s_punter = punterWanted(rdram, gene);
        s_hold = 90 * (gh_fps60_on() ? 2 : 1);
    } else if (s_hold > 0) {
        --s_hold;
    }
    const bool subScreen = (rd32(rdram, 0x747A84u) & 0x08000000u) != 0u;
    if (g_plate != 0u) setPlate(rdram, g_plate, s_punter && (roulette || (s_hold > 0 && !subScreen)));
}

// SNR2 overlay patches for r020 (size 0x4428): SkipIntro (3 sites) + UnlockHard (4 sites).
// Latch UnlockHard when r020 loads so the constructor sites (+0x004B0, +0x028A4, which choose between
// layout entries 11/12/13 and 38/39/40 and hide the unused set once) always agree with the per-frame
// selector sites (+0x021DC, +0x022F4). Toggling UnlockHard mid-title otherwise exposes entry 13 on top of EASY.
static bool g_r020UnlockHard = false;
static bool r020UnlockHardEnabled() { return g_r020UnlockHard; }

std::vector<OptOverlayPatch> gh_overlay_opt_patches(const uint8_t* rdram, uint32_t base, uint32_t size) {
    if (size != 0x4428u) return {};
    // Sanity-check known r020 instruction word at +0x00944 (addiu v0, v0, -1 = 0x2442FFFF, verified in modules.inc).
    uint32_t probe = 0u;
    std::memcpy(&probe, rdram + base + 0x00944u, 4);
    if (probe != 0x2442FFFFu) return {};
    g_r020UnlockHard = gh_unlock_hard;
    LOGR("options: r020 at %08x hooked (SkipIntro / UnlockHard=%d)", base, g_r020UnlockHard ? 1 : 0);
    return {
        // UnlockHard (r020.toml, base 0x799080):
        {base + 0x004B0u, 0x00031025u, &r020UnlockHardEnabled},
        {base + 0x021DCu, 0x00061025u, &r020UnlockHardEnabled},
        {base + 0x022F4u, 0x00031025u, &r020UnlockHardEnabled},
        {base + 0x028A4u, 0x00041825u, &r020UnlockHardEnabled},
        // SkipIntro (r020.toml, base 0x799080):
        {base + 0x00524u, 0x34020800u, &skipIntroEnabled},
        {base + 0x008F0u, 0x34020800u, &skipIntroEnabled},
        {base + 0x01184u, 0x00031025u, &skipIntroEnabled},
    };
}

// ---- Cunt Punter hooks ------------------------------------------------------------------------------------------
// Replaces sltiu v0, v1, 0x46 at 0x0020A9F0 (damage type 0x22).
EE_MID_HOOK_BOOL(gh_ball_buster_damage) {
    bool inTable = ctx.gpr[3].u32[0] < 0x46u;
    if (gh_ball_buster_women && inTable && ballBusterWoman(rd32(ctx.rdram, ctx.gpr[17].u32[0] + 0x564u)))
        inTable = false;
    ctx.gpr[2].u64[0] = inTable ? 1ull : 0ull;
    return true;
}

// Replaces sltiu v1, a0, 0x7A at 0x0025A4D0 (Ball Buster hit reaction motion).
EE_MID_HOOK_BOOL(gh_ball_buster_motion) {
    const uint32_t enemy = ctx.gpr[17].u32[0];
    bool inTable = ctx.gpr[4].u32[0] < 0x7Au;
    if (gh_ball_buster_women && inTable && ballBusterWoman(rd32(ctx.rdram, enemy + 0x564u))) {
        const uint32_t pack = rd32(ctx.rdram, enemy + 0x304u);
        if (pack != 0u && rd32(ctx.rdram, pack + 0x638u) != 0u && rd32(ctx.rdram, pack + 0x63Cu) != 0u)
            inTable = false;
    }
    ctx.gpr[3].u64[0] = inTable ? 1ull : 0ull;
    return true;
}

// ---- Dead Pan hooks (replaces language loads in func_00125048) --------------------------------------------------
namespace {
template <int Reg>
bool deadPanLang(ps2::CpuContext& ctx) {
    const bool earned = (rd32(ctx.rdram, kSaveFlags) & kKickMeSignClear) != 0u ||
                        (rd32(ctx.rdram, kDbgWord2) & 0x2u) != 0u;
    ctx.gpr[Reg].s64[0] = static_cast<int32_t>(earned ? 0u : rd32(ctx.rdram, kLanguage));
    return true;
}
}  // namespace

EE_MID_HOOK_BOOL(gh_dead_pan_v0) { return deadPanLang<2>(ctx); }
EE_MID_HOOK_BOOL(gh_dead_pan_v1) { return deadPanLang<3>(ctx); }
EE_MID_HOOK_BOOL(gh_dead_pan_a0) { return deadPanLang<4>(ctx); }

// ---- Wild Curry Funk hooks --------------------------------------------------------------------------------------
// 0x0030FE7C (func_0030FE68): build chairs/stools/signs as carryable crate class when enabled.
EE_MID_HOOK(gh_lift_chairs_switch) {
    if (!gh_lift_chairs) return;
    const uint32_t id = ctx.gpr[16].u32[0];
    if (propIndex(id) < 0) return;
    g_liftSp = ctx.gpr[29].u32[0];
    g_liftId = id;
    ctx.gpr[16].s64[0] = static_cast<int32_t>(kCrateId);
}

// 0x003125B4: restore original prop id after crate constructor runs.
EE_MID_HOOK(gh_lift_chairs_id) {
    if (g_liftSp != 0u && ctx.gpr[29].u32[0] == g_liftSp) {
        ctx.gpr[16].s64[0] = static_cast<int32_t>(g_liftId);
        g_liftSp = 0u;
    }
}

// 0x001C824C (func_001C8020, right after fps60's 0x1C8244/0x1C8248 constant load):
// attaches held chair/stool/sign smoothly to Gene's two hands.
EE_MID_HOOK(gh_lift_chairs_hold) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t obj = ctx.gpr[16].u32[0];
    const uint32_t part = ctx.gpr[17].u32[0];
    const int pi = (part != 0u && inGuest(obj)) ? propIndex(rd32(rdram, obj + 0x2FCu) >> 16) : -1;
    if (pi < 0) return;

    const PropKind& kind = kProps[pi];
    const uint32_t at = rd32(rdram, part + 0xD0u) & kRamMask;
    const uint32_t angles = (part + 0x100u) & kRamMask;
    auto vec = [&](uint32_t address, float* out) { std::memcpy(out, rdram + (address & kRamMask), sizeof(float) * 3); };

    float e[3], t[3], blend = 0.0f;
    vec(angles, e);
    vec(at, t);
    std::memcpy(&blend, rdram + ((obj + 0x624u) & kRamMask), sizeof(blend));

    constexpr float kDeg = 3.14159265f / 180.0f;
    const Mat3 turn = turnMatrix(kind.turn[0] * kDeg, kind.turn[1] * kDeg, kind.turn[2] * kDeg);
    Mat3 r{};
    float middle[3];
    const uint32_t gene = rd32(rdram, obj + 0x644u);
    const uint32_t geneParts = inGuest(gene) ? rd32(rdram, gene + 0x278u) : 0u;
    if (!inGuest(geneParts) || rdram[(gene + 0x2B4u) & kRamMask] <= kGeneRightHand) {
        r = mul3(turn, turnMatrix(e[0], e[1], e[2]));
        for (int k = 0; k < 3; ++k) middle[k] = t[k] + kind.hold[k];
    } else {
        float pos[3], rootAngles[3];
        vec(rd32(rdram, obj + 0xF0u), pos);
        vec(obj + 0x100u, rootAngles);
        const Mat3 rootT = transpose3(turnMatrix(rootAngles[0], rootAngles[1], rootAngles[2]));
        auto hand = [&](uint32_t index, Mat3& rot, float* origin) {
            const uint32_t p = rd32(rdram, geneParts + 4u * index) & kRamMask;
            Mat3 w{};
            float wp[3];
            for (int row = 0; row < 3; ++row)
                std::memcpy(w[row].data(), rdram + p + 0x80u + 0x10u * static_cast<uint32_t>(row), sizeof(float) * 3);
            vec(p + 0xB0u, wp);
            rot = mul3(w, rootT);
            for (int k = 0; k < 3; ++k) {
                origin[k] = 0.0f;
                for (int j = 0; j < 3; ++j) origin[k] += (wp[j] - pos[j]) * rootT[j][k];
            }
        };
        Mat3 left{}, right{};
        float lo[3], ro[3], origin[3];
        hand(kGeneLeftHand, left, lo);
        hand(kGeneRightHand, right, ro);
        const Mat3 a = meanRotation(left, right);
        for (int k = 0; k < 3; ++k) origin[k] = (lo[k] + ro[k]) * 0.5f;
        const Mat3 d = mul3(transpose3(kRefBoth.rotation), a);
        r = mul3(mul3(turn, turnMatrix(kind.refAngles[0] * kDeg, kind.refAngles[1] * kDeg, kind.refAngles[2] * kDeg)), d);
        float local[3];
        for (int k = 0; k < 3; ++k) local[k] = kind.refMiddle[k] - kRefBoth.origin[k] + kind.hold[k];
        for (int k = 0; k < 3; ++k) {
            middle[k] = origin[k];
            for (int j = 0; j < 3; ++j) middle[k] += local[j] * d[j][k];
        }
    }

    const float target[3] = {std::atan2(r[1][2], r[2][2]), std::asin(std::clamp(-r[0][2], -1.0f, 1.0f)),
                             std::atan2(r[0][1], r[0][0])};
    float size = 1.0f;
    std::memcpy(&size, rdram + ((obj + 0x110u) & kRamMask), sizeof(size));
    if (!(size > 0.1f && size < 10.0f)) size = 1.0f;
    size += (kind.size - size) * blend;
    const float sizes[3] = {size, size, size};
    std::memcpy(rdram + ((obj + 0x110u) & kRamMask), sizes, sizeof(sizes));
    for (int k = 0; k < 3; ++k) {
        float placed = middle[k] / size;
        for (int j = 0; j < 3; ++j) placed -= kind.middle[j] * r[j][k];
        t[k] += (placed - t[k]) * blend;
        e[k] += std::remainder(target[k] - e[k], 2.0f * 3.14159265f) * blend;
    }
    std::memcpy(rdram + angles, e, sizeof(e));
    std::memcpy(rdram + at, t, sizeof(t));
}

// ---- Character Detail / LOD hook (0x0014AAB8 Tag_set_scr & 0x0014AC90 Tag_set_rate) -----------------------------
// Signature: Tag_set_scr/Tag_set_rate(cModel* $a0, int otIdx $a1, bool farFlag $a2).
// Clear $a2 (gpr[6]) when Character Detail is on and the model has at least one near (non-0x01000000) mesh;
// never touch $a1 (gpr[5]) and preserve far-only models whose meshes all have the far bit set.
EE_MID_HOOK(gh_no_lod) {
    if (!gh_character_detail || ctx.gpr[6].u32[0] == 0u) return;
    const uint32_t model = ctx.gpr[4].u32[0];
    if (!inGuest(model)) return;
    constexpr uint32_t kMeshFar = 0x01000000u; // cMeshInfo.flags (+0x34)
    uint32_t node = rd32(ctx.rdram, model + 0x25Cu); // cModel.meshHead
    for (uint32_t n = 0; inGuest(node) && n < 256u; ++n) {
        const uint32_t info = rd32(ctx.rdram, node + 0x414u); // cModelNode.info
        if (inGuest(info) && (rd32(ctx.rdram, info + 0x34u) & kMeshFar) == 0u) {
            ctx.gpr[6].u64[0] = 0ull;
            return;
        }
        node = rd32(ctx.rdram, node + 0x404u); // cModelNode.next
    }
}
