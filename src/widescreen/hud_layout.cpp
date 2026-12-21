// Widescreen HUD (config/widescreen.toml), after God Hand: Rearmed's hud_layout.cpp (GPL-3).
//
// The game draws its 2D for 4:3 and the picture is shown wider, so every 2D element comes out stretched. The 2D is
// narrowed again where it is drawn: Gp_draw_line/poly3/poly4/polyFT4/polyG4 and the three sprite drawers (n vertices
// at $s0+0x10, GS x = (screen x + 0x800 - width/2) * 16), the text glyphs (func_002A53A8, two corners at sp+0x20) and
// the strips (func_0015C410: health gauge, roulette dial; one vertex's x in $a3).
//
// Each group is narrowed about its anchor, from its x extent last frame: narrower than 12% of the screen its own
// centre (prompts over things in the 3D view), else the edge or centre of the third it is in, so the in-game HUD
// keeps to the screen's edges (at 16:9; wider screens: the edges of a 16:9 area). A group is one HUD widget's layout
// (cIDBase_trans called from a widget, isHudCaller) or a widget's whole trans (player bar, radar, roulette). Other 2D
// (text windows) is narrowed toward the centre; full-width quads (backgrounds, fades) stay stretched.
//
// Menus: a full-screen background in a non-HUD layout (or a pause sub screen left open) makes a menu frame. Then
// nothing is narrowed and the picture is shown 4:3 (GameInfo::picture_4_3), the camera at the PS2's width.
//
// ponytail: Rearmed's style letters, mouse items, Modern roulette bar, gold counter alignment, F6 dump and the
// HUD / menu layout switches are left out; add them with the features that need them.
#include "hud_layout.h"
#include "roulette_bar.h"

#include "../gameplay/style_presets.h"
#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_context.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace {
constexpr uint32_t kRamMask = 0x1FFFFFFu, kRamSize = 0x2000000u;
constexpr uint32_t kScreenWidth = 0x3C1180u, kScreenYOffset = 0x586B80u;
constexpr uint32_t kSubScr = 0x3BD930u, kSubScrKind = 0x48u; // cSubScr: the open screen's kind, -1 when closed
// The tutorial pop-up: cCockTutorial at the game object + 0x1A20, its state byte at +0xB8 (1..4 while drawn).
constexpr uint32_t kGameObject = 0x3BD6E8u, kTutorialState = 0x1A20u + 0xB8u;
// cIDBase_trans return addresses: the jukebox (invisible oversized backdrop), the Continue screen, the petit devil
// ring's fade, the casino dimmers, the gold counter and its pop-ups.
constexpr uint32_t kJukeBox = 0x1F5EE4u, kGameOver = 0x13DB40u, kPetitDevilFade = 0x7995D0u;
constexpr uint32_t kBlackJack = 0x1D5194u, kSlots = 0x1E7460u, kMoneyTrans = 0x1439E0u, kMoneyPopTrans = 0x143A4Cu;
constexpr uint32_t kMoneyText = 0x9Cu, kMoneyShadow = 0xA0u; // cCockMoney's two text entries (also the action prompt)
constexpr uint32_t kPlayerBar = 0xF0000001u, kRadar = 0xF0000002u, kRoulette = 0xF0000003u, kMoney = 0xF0000004u,
                   kRadarLetters = 0xF0000005u, kMiddleBoss = 0xF0000006u;
constexpr uint32_t kEnt = 0x04u, kEntNum = 0x0Cu, kEntSize = 0xACu, kDrawX = 0x50u; // cIDBase / cIDBaseEnt
constexpr float kRadarNudgeX = 0.0f, kRadarNudgeY = 8.0f;
constexpr float kMoneyExtraY = 8.0f, kMoneyMinY = 80.0f;
constexpr float kActiveShare = 0.776f, kLetterHalfH = 7.5f, kLetterHalfW = 5.5f;
constexpr float kLetterGap = 1.5f, kOutlineStep = 1.0f;

uint32_t read32(const uint8_t* rdram, uint32_t a) {
    uint32_t v;
    std::memcpy(&v, rdram + (a & kRamMask), 4);
    return v;
}
void write32(uint8_t* rdram, uint32_t a, uint32_t v) { std::memcpy(rdram + (a & kRamMask), &v, 4); }

struct Box {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    bool valid() const { return x0 < x1 && y0 < y1; }
};
struct SquareSeen {
    uint32_t entry = 0u;
    Box box;
};
Box g_radarSeen, g_radarBox;
SquareSeen g_squaresSeen[16];
int g_squareCount = 0;
uint32_t g_ringEntry = 0u;
int g_radarListSeen = -1, g_radarPosSeen = 0x7FFFFFFF, g_radarList = -1, g_radarPos = 0;
bool g_radarShown = false;
int g_glyphIndex = 0;

struct Extent { float x0, x1; };
struct Context { bool active = false; uint32_t key = 0; float anchor = 0.0f; };
enum class Region { None, Forced };

bool g_wide = false;
float g_k = 1.0f, g_edgeShare = 0.0f;
std::unordered_map<uint32_t, Extent> g_seen, g_last, g_known; // group -> x extent this / last frame / outside menus
Context g_ctx, g_regionCtx, g_lastEntry, g_savedCtx;
Region g_region = Region::None;
bool g_inIdTrans = false, g_entryOverride = false;
uint32_t g_idCaller = 0, g_curLayout = 0, g_entry = 0, g_moneyLayout = 0;
bool g_menuSeen = false, g_playerBarSeen = false, g_subScreenOpen = false, g_ownClaimed = false, g_ownScreen = false;
int g_menuHold = 0, g_subScreenFrames = 0;
constexpr int kSubScreenAlone = 40; // frames a sub screen is open before it counts as a menu without a background
std::atomic<bool> g_menuAspect{false};
} // namespace
bool gh_menu_stretch = false;
bool gh_hud_4_3 = false;
namespace {

bool menuNow() { return g_menuSeen || g_menuHold > 0; }

void setMenuAspect(bool on, const char* why) {
    if (g_menuAspect.exchange(on) != on) LOGR("hud: picture %s (%s)", on ? "4:3" : "wide again", why);
}

float screenWidth(const uint8_t* rdram) {
    const int32_t w = static_cast<int32_t>(read32(rdram, kScreenWidth));
    return w > 0 && w < 4096 ? static_cast<float>(w) : 640.0f;
}
int32_t gsOffset(const uint8_t* rdram) { return (0x800 - static_cast<int32_t>(screenWidth(rdram)) / 2) * 16; }

bool tutorialUp(const uint8_t* rdram) {
    const uint32_t game = read32(rdram, kGameObject);
    if (game < 0x100000u || game >= kRamSize - 0x2000u) return false;
    const int8_t state = static_cast<int8_t>(rdram[(game + kTutorialState) & kRamMask]);
    return state > 0 && state < 5;
}

bool petitDevilFade(const uint8_t* rdram, uint32_t caller) { // r040's code (relocatable .rel): jal cIDBase_trans, a0 = this + 0x10
    if (caller < 0x400008u || caller >= kRamSize || (caller & 3u) != 0u) return false;
    return read32(rdram, caller - 8u) == 0x0C0AAB0Au && read32(rdram, caller - 4u) == 0x26040010u;
}

uint32_t entryAt(const uint8_t* rdram, uint32_t layout, uint32_t index) {
    const uint32_t entries = read32(rdram, layout + kEnt) & kRamMask;
    return entries ? entries + kEntSize * index : 0xFFFFFFFFu;
}

// The casino's dimmer (blackjack entry 30, slots entry 1): faded in over the live table, not a menu background.
bool casinoDimmer(const uint8_t* rdram) {
    const uint32_t index = g_idCaller == kBlackJack ? 30u : g_idCaller == kSlots ? 1u : 0u;
    return index && g_curLayout >= 0x100000u && g_entry == entryAt(rdram, g_curLayout, index);
}

// Entries drawn as is, on art in a stretched backdrop: the dog race's gold numbers, the jukebox's lit RETURN.
bool asIsEntry(const uint8_t* rdram) {
    static constexpr uint32_t kAsIs[][2] = {{0x1ECE0Cu, 37u}, {0x1EE19Cu, 20u}, {0x1F5EE4u, 2u}};
    if (g_curLayout < 0x100000u) return false;
    for (const auto& a : kAsIs)
        if (g_idCaller == a[0]) return g_entry == entryAt(rdram, g_curLayout, a[1]);
    return false;
}

// The boss bars' cIDBase_trans calls (cCockBossBar, cCockLastBossBar, cCockMiddleBoss).
bool isBossBarCaller(uint32_t ra) { return ra == 0x13CFA0u || ra == 0x13EC38u || ra == 0x1406CCu || ra == 0x1406FCu; }

// cIDBase_trans called from an in-game HUD widget: action prompts, boss bars, items, the middle boss.
bool isHudCaller(uint32_t ra) {
    switch (ra) {
        case 0x13C18Cu: case 0x13CFA0u: case 0x13E728u: case 0x13E73Cu: case 0x13EC38u: case 0x1406CCu: case 0x1406FCu:
            return true;
        default: return false;
    }
}

float anchorFromExtent(float x0, float x1, float width) {
    const float span = x1 - x0, centre = 0.5f * (x0 + x1);
    if (span < 0.12f * width) return centre;
    if (g_edgeShare <= 0.0f) return 0.5f * width;
    const float left = 0.5f * width * (1.0f - g_edgeShare);
    const bool hugsLeft = x0 < 0.15f * width, hugsRight = x1 > 0.85f * width; // the boss bar runs from the left edge
    if (hugsLeft != hugsRight) return hugsLeft ? left : width - left;
    if (centre < width / 3.0f) return left;
    if (centre > 2.0f * width / 3.0f) return width - left;
    return 0.5f * width;
}

float anchorFor(uint32_t key, float fallback, float width) {
    for (auto* map : {&g_last, &g_seen, &g_known})
        if (auto it = map->find(key); it != map->end()) return anchorFromExtent(it->second.x0, it->second.x1, width);
    return fallback;
}

void extend(uint32_t key, float x0, float x1) {
    auto [it, fresh] = g_seen.try_emplace(key, Extent{x0, x1});
    if (!fresh) it->second = {std::min(it->second.x0, x0), std::max(it->second.x1, x1)};
}

// n vertices, x at +16*i (y at +4), GS units: screen*16 + offset (0 for the glyph drawer).
void narrowVertices(const uint8_t* rdram, uint8_t* v, int n, bool withOffset) {
    const auto at = [v](int i, int k) { int32_t x; std::memcpy(&x, v + 16 * i + 4 * k, 4); return x; };
    const auto put = [v](int i, int k, int32_t val) { std::memcpy(v + 16 * i + 4 * k, &val, 4); };
    const float width = screenWidth(rdram);
    const int32_t offset = withOffset ? gsOffset(rdram) : 0;
    const int32_t yOffset = withOffset ? static_cast<int32_t>(read32(rdram, kScreenYOffset)) * 16 : 0;
    float xs[4], x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n; ++i) {
        xs[i] = static_cast<float>(at(i, 0) - offset) / 16.0f;
        const float y = static_cast<float>(at(i, 1) - yOffset) / 16.0f;
        x0 = std::min(x0, xs[i]), x1 = std::max(x1, xs[i]), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    if (g_inIdTrans) gh_roulette_bar::onDraw(g_curLayout, g_entry, x0, x1, y0, y1, !withOffset);
    if (g_inIdTrans && g_idCaller == kGameOver && !g_ownClaimed) g_menuSeen = true; // the Continue screen
    if (g_ctx.active && g_ctx.key == kPlayerBar) g_playerBarSeen = true;
    // Nudge the minimap and gold counter down when Style S/E/X/Y letters sit round the minimap.
    if (g_ctx.active && !menuNow() && x1 - x0 < 0.9f * width && gh_style_letters_on_radar() &&
        (g_ctx.key == kRadar || (g_ctx.key == kMoney && y0 >= kMoneyMinY))) {
        const float dx = kRadarNudgeX;
        const float dy = kRadarNudgeY + (g_ctx.key == kMoney ? kMoneyExtraY : 0.0f);
        for (int i = 0; i < n; ++i) {
            xs[i] += dx;
            put(i, 0, static_cast<int32_t>(std::lround(xs[i] * 16.0f)) + offset);
            put(i, 1, at(i, 1) + static_cast<int32_t>(std::lround(dy * 16.0f)));
        }
        x0 += dx;
        x1 += dx;
        y0 += dy;
        y1 += dy;
    }
    if (g_ctx.active && g_ctx.key == kRadar && x1 - x0 < 0.9f * width && !menuNow()) {
        if (g_inIdTrans && g_entry >= 0x100000u && g_curLayout >= 0x100000u) {
            const uint8_t mode = rdram[(g_curLayout + 0x46u) & kRamMask];
            const int list = (mode == 6u) ? rdram[(g_entry + 0x8Du) & kRamMask] : mode;
            int16_t pos = 0;
            std::memcpy(&pos, rdram + ((g_entry + 0x8Eu) & kRamMask), sizeof(pos));
            if (g_radarListSeen < 0) g_radarListSeen = list;
            if (list == g_radarListSeen) g_radarPosSeen = std::min<int>(g_radarPosSeen, pos);
        }
        g_radarSeen.x0 = std::min(g_radarSeen.x0, x0);
        g_radarSeen.x1 = std::max(g_radarSeen.x1, x1);
        g_radarSeen.y0 = std::min(g_radarSeen.y0, y0);
        g_radarSeen.y1 = std::max(g_radarSeen.y1, y1);
        if (g_inIdTrans && g_entry >= 0x100000u && std::fabs((x1 - x0) - (y1 - y0)) <= 1.0f && x1 - x0 >= 20.0f) {
            int i = 0;
            while (i < g_squareCount && g_squaresSeen[i].entry != g_entry) ++i;
            if (i == g_squareCount && g_squareCount < 16) g_squaresSeen[g_squareCount++] = SquareSeen{g_entry, Box{}};
            if (i < g_squareCount) {
                Box& b = g_squaresSeen[i].box;
                b.x0 = std::min(b.x0, x0);
                b.x1 = std::max(b.x1, x1);
                b.y0 = std::min(b.y0, y0);
                b.y1 = std::max(b.y1, y1);
            }
        }
    }
    if (n >= 2 && x1 - x0 >= 0.9f * width) {
        // Full width and height in a non-HUD layout: a menu's background (fades are drawn outside any layout;
        // letterbox bars are thin).
        if (g_inIdTrans && !g_ctx.active && !g_ownClaimed && !g_ownScreen && y1 - y0 >= 0.8f * 448.0f &&
            g_idCaller != kJukeBox && !petitDevilFade(rdram, g_idCaller) && !casinoDimmer(rdram) &&
            (g_subScreenOpen || !tutorialUp(rdram))) {
            g_menuSeen = true;
            if (g_wide) setMenuAspect(true, "a menu background");
        }
        return;
    }
    // Modern roulette hint bar (roulette_bar.h): drawn as-is, trimmed symmetrically on the left.
    if (float cut = 0.0f; g_inIdTrans && n >= 2 && gh_roulette_bar::cutBar(g_curLayout, g_entry, x0, x1, y0, y1, cut)) {
        for (int i = 0; i < n; ++i) {
            const float x = cut + (xs[i] - x0) * (x1 - cut) / (x1 - x0);
            put(i, 0, static_cast<int32_t>(std::lround(x * 16.0f)) + offset);
        }
        return;
    }
    if (g_inIdTrans && g_wide && asIsEntry(rdram)) return;
    if (!g_wide || menuNow() || g_ownClaimed) {
        if (g_inIdTrans) gh_roulette_bar::onPlaced(g_curLayout, g_entry, x0, x1);
        return;
    }
    // Off-screen quads (e.g. dead boss portraits slid left of x=0) must stay off-screen instead of being
    // pulled back onto the visible area when narrowing toward the centre (4:3 HUD Layout).
    if (x1 <= 0.0f || x0 >= width) return;
    // Drawn from the screen's edge (the low-health red corners): stays stretched with it; not the boss portraits.
    if ((x0 <= 1.0f || x1 >= width - 1.0f) && !(g_inIdTrans && isBossBarCaller(g_idCaller))) return;
    float anchor = 0.5f * width; // everything outside a group: the PS2's 4:3 layout, in the middle
    if (g_ctx.active) {
        extend(g_ctx.key, x0, x1);
        anchor = g_ctx.anchor;
    }
    if (g_inIdTrans) gh_roulette_bar::onPlaced(g_curLayout, g_entry, anchor + (x0 - anchor) * g_k, anchor + (x1 - anchor) * g_k);
    for (int i = 0; i < n; ++i) {
        const int32_t x = static_cast<int32_t>(std::lround((anchor + (xs[i] - anchor) * g_k) * 16.0f)) + offset;
        std::memcpy(v + 16 * i, &x, 4);
    }
}

// After a Gp_draw_* vertex loop: the vertices at $s0+0x10 when $s0 is in the stack frame (else the 3D path).
void gpVertices(ps2::CpuContext& ctx, int n) {
    const uint32_t sp = ctx.gpr[29].u32[0], s0 = ctx.gpr[16].u32[0];
    const int32_t delta = static_cast<int32_t>(s0 - sp);
    if (delta < -0x20 || delta > 0x100) return;
    narrowVertices(ctx.rdram, ctx.rdram + ((s0 + 0x10u) & kRamMask), n, true);
}

void setRegion(const uint8_t* rdram, uint32_t key) {
    g_region = Region::Forced;
    g_lastEntry = Context{};
    const float width = screenWidth(rdram);
    float anchor = anchorFor(key, 0.5f * width, width);
    if (key == kPlayerBar) {
        // Always pin the bottom-left player bar to the left edge so level-up flash quads never snap it to center.
        anchor = (g_edgeShare > 0.0f) ? (0.5f * width * (1.0f - g_edgeShare)) : (0.5f * width);
    }
    g_ctx = g_regionCtx = Context{true, key, anchor};
}
void placeStyleGlyph(uint8_t* rdram, uint32_t at) {
    if (!g_inIdTrans) return;
    float ox = 0.0f, oy = 0.0f;
    const int slot = gh_style_hud_glyph(g_entry, g_glyphIndex++, ox, oy);
    if (slot < 0) return;
    auto get = [&](uint32_t a) { return static_cast<float>(static_cast<int32_t>(read32(rdram, a))) / 16.0f; };
    auto put = [&](uint32_t a, float val) { write32(rdram, a, static_cast<uint32_t>(static_cast<int32_t>(std::lround(val * 16.0f)))); };
    const float gx0 = get(at), gy0 = get(at + 4u), gx1 = get(at + 0x10u), gy1 = get(at + 0x14u);
    if (!g_radarShown || !g_radarBox.valid() || menuNow()) {
        put(at + 0x10u, gx0);
        put(at + 0x14u, gy0);
        return;
    }
    const float cx = 0.5f * (g_radarBox.x0 + g_radarBox.x1);
    const float cy = 0.5f * (g_radarBox.y0 + g_radarBox.y1);
    const float rx = 0.5f * (g_radarBox.x1 - g_radarBox.x0);
    const float ry = 0.5f * (g_radarBox.y1 - g_radarBox.y0);
    const float sx = rx / ry;
    float tx = cx, ty = cy;
    switch (slot) {
        case 0: ty = cy - ry * kActiveShare - kLetterGap - kLetterHalfH; break;
        case 1: tx = cx + rx * kActiveShare + (kLetterGap + kLetterHalfW) * sx; break;
        case 2: ty = cy + ry * kActiveShare + kLetterGap + kLetterHalfH; break;
        default: tx = cx - rx * kActiveShare - (kLetterGap + kLetterHalfW) * sx; break;
    }
    tx += ox * kOutlineStep * sx;
    ty += oy * kOutlineStep;
    const float dx = tx - 0.5f * (gx0 + gx1);
    const float dy = ty - 0.5f * (gy0 + gy1);
    put(at, gx0 + dx);
    put(at + 4u, gy0 + dy);
    put(at + 0x10u, gx1 + dx);
    put(at + 0x14u, gy1 + dy);
}
} // namespace

namespace hud {
bool menuActive() { return g_menuAspect.load(std::memory_order_relaxed); }
bool picture4_3() { return !gh_menu_stretch && menuActive(); }
void claimOwnScreen() { g_ownClaimed = true; }
bool radarSlot(int& list, int& pos) {
    if (g_radarList < 0) return false;
    list = g_radarList;
    pos = g_radarPos;
    return true;
}
} // namespace hud

EE_MID_HOOK(gh_hud_line) { gpVertices(ctx, 2); }
EE_MID_HOOK(gh_hud_poly3) { gpVertices(ctx, 3); }
EE_MID_HOOK(gh_hud_poly4) { gpVertices(ctx, 4); }
EE_MID_HOOK(gh_hud_sprite) { gpVertices(ctx, 2); }

// func_002A53A8 at 0x2A5704: a glyph's two corners (screen*16, no offset yet) at sp+0x20.
EE_MID_HOOK(gh_hud_glyph) {
    const uint32_t at = ctx.gpr[29].u32[0] + 0x20u;
    placeStyleGlyph(ctx.rdram, at);
    narrowVertices(ctx.rdram, ctx.rdram + (at & kRamMask), 2, false);
}

// func_0015C410 before "sw $a3,0x40($sp)": one strip vertex's GS x in $a3.
EE_MID_HOOK(gh_hud_strip) {
    if (!g_wide || menuNow() || g_ownClaimed) return;
    const float width = screenWidth(ctx.rdram);
    const int32_t offset = gsOffset(ctx.rdram);
    const float x = static_cast<float>(ctx.gpr[7].s32[0] - offset) / 16.0f;
    float anchor = 0.5f * width;
    if (g_ctx.active) {
        extend(g_ctx.key, x, x);
        anchor = g_ctx.anchor;
    }
    ctx.gpr[7].s64[0] = static_cast<int32_t>(std::lround((anchor + (x - anchor) * g_k) * 16.0f)) + offset;
}

// cIDBase_trans, start of its entry loop: $s2 = the layout, the caller's $ra at sp+0x40. One layout is one group.
EE_MID_HOOK(gh_hud_id_begin) {
    const uint8_t* rdram = ctx.rdram;
    g_inIdTrans = true;
    g_curLayout = ctx.gpr[18].u32[0] & kRamMask;
    g_idCaller = read32(rdram, ctx.gpr[29].u32[0] + 0x40u);
    if (g_region == Region::Forced) return; // the region's group
    const float width = screenWidth(rdram);
    if (g_idCaller == kMoneyTrans || g_idCaller == kMoneyPopTrans) { // the gold counter goes with the minimap
        if (g_idCaller == kMoneyTrans) g_moneyLayout = g_curLayout;
        g_ctx = g_lastEntry = Context{true, kMoney, anchorFor(kRadar, width - 0.5f * width * (1.0f - g_edgeShare), width)};
        return;
    }
    if (!isHudCaller(g_idCaller)) { // menus, pause and status screens: as on the PS2, in the middle
        g_ctx = Context{};
        return;
    }
    const uint32_t key = g_idCaller == 0x1406CCu || g_idCaller == 0x1406FCu ? kMiddleBoss : g_curLayout;
    float fallback = 0.5f * width;
    if (!g_last.count(key) && !g_seen.count(key) && !g_known.count(key)) { // first sight: its entries' positions
        const int32_t count = static_cast<int32_t>(read32(rdram, g_curLayout + kEntNum));
        const uint32_t entries = read32(rdram, g_curLayout + kEnt);
        float x0 = 1e9f, x1 = -1e9f;
        for (int32_t i = 0; entries && i < count && i < 512; ++i) {
            float x;
            const uint32_t bits = read32(rdram, entries + kEntSize * static_cast<uint32_t>(i) + kDrawX);
            std::memcpy(&x, &bits, 4);
            if (!std::isfinite(x) || x < -width || x > 2.0f * width) continue;
            x0 = std::min(x0, x), x1 = std::max(x1, x);
        }
        if (x0 <= x1) fallback = anchorFromExtent(x0, x1, width);
    }
    g_ctx = g_lastEntry = Context{true, key, anchorFor(key, fallback, width)};
}

// cIDBase_trans before an entry is drawn ($a1). The action prompt ("A :Throw") rides in the gold counter's text
// entries at the top left: it goes with the left edge, not the minimap.
EE_MID_HOOK(gh_hud_id_entry) {
    uint8_t* rdram = ctx.rdram;
    g_entry = ctx.gpr[5].u32[0] & kRamMask;
    g_glyphIndex = 0;
    gh_roulette_bar::onEntry(rdram, g_curLayout, g_entry);
    if (g_entryOverride) {
        g_ctx = g_savedCtx;
        g_entryOverride = false;
    }
    if (gh_style_on_hud_entry(rdram, g_entry)) {
        if (!gh_style_letters_on_radar()) {
            if (g_wide && !menuNow()) {
                const float width = screenWidth(rdram);
                g_savedCtx = g_ctx;
                g_ctx = Context{true, g_entry, anchorFromExtent(0.0f, 0.2f * width, width)};
                g_entryOverride = true;
            }
            return;
        }
        if (!menuNow()) {
            const float width = screenWidth(rdram);
            g_savedCtx = g_ctx;
            g_ctx = Context{true, kRadarLetters, anchorFor(kRadar, width - 0.5f * width * (1.0f - g_edgeShare), width)};
            g_entryOverride = true;
        }
        return;
    }
    if (!g_wide || menuNow() || g_moneyLayout == 0u || g_curLayout != g_moneyLayout) return;
    if (g_entry != (read32(rdram, g_moneyLayout + kMoneyText) & kRamMask) &&
        g_entry != (read32(rdram, g_moneyLayout + kMoneyShadow) & kRamMask))
        return;
    const float width = screenWidth(rdram);
    g_savedCtx = g_ctx;
    g_ctx = Context{true, g_entry, anchorFromExtent(0.0f, 0.2f * width, width)};
    g_entryOverride = true;
}

EE_MID_HOOK(gh_hud_id_end) {
    g_entryOverride = false;
    g_idCaller = 0u;
    g_inIdTrans = false;
    g_ctx = g_region == Region::Forced ? g_regionCtx : Context{};
}

// cCockPlBar, cCockRader and cCockRoulette trans: the whole widget is one group.
EE_MID_HOOK(gh_hud_plbar_begin) { setRegion(ctx.rdram, kPlayerBar); }
EE_MID_HOOK(gh_hud_radar_begin) { setRegion(ctx.rdram, kRadar); }
EE_MID_HOOK(gh_hud_roulette_begin) { setRegion(ctx.rdram, kRoulette); }
EE_MID_HOOK(gh_hud_region_end) {
    g_region = Region::None;
    g_ctx = g_lastEntry = Context{};
}

// Top of every game frame (0x30ADF4).
EE_MID_HOOK(gh_hud_frame) {
    gh_roulette_bar::onFrame();
    const uint8_t* rdram = ctx.rdram;
    g_radarShown = g_radarSeen.valid();
    if (g_radarShown) {
        int ring = -1;
        for (int i = 0; i < g_squareCount; ++i)
            if (g_squaresSeen[i].entry == g_ringEntry) ring = i;
        if (ring < 0)
            for (int i = 0; i < g_squareCount; ++i)
                if (ring < 0 || g_squaresSeen[i].box.x1 - g_squaresSeen[i].box.x0 >
                                    g_squaresSeen[ring].box.x1 - g_squaresSeen[ring].box.x0)
                    ring = i;
        if (ring >= 0 && g_squaresSeen[ring].box.valid()) {
            g_ringEntry = g_squaresSeen[ring].entry;
            g_radarBox = g_squaresSeen[ring].box;
        } else {
            g_radarBox = g_radarSeen;
        }
    }
    g_radarSeen = Box{};
    g_squareCount = 0;
    if (g_radarListSeen >= 0) {
        g_radarList = g_radarListSeen;
        g_radarPos = g_radarPosSeen;
    }
    g_radarListSeen = -1;
    g_radarPosSeen = 0x7FFFFFFF;
    const float aspect = app::OutputAspect();
    g_wide = aspect > 4.0f / 3.0f + 0.01f;
    g_k = g_wide ? (4.0f / 3.0f) / aspect : 1.0f;
    g_edgeShare = (!gh_hud_4_3 && aspect >= 16.0f / 9.0f - 0.01f) ? std::min(1.0f, (16.0f / 9.0f) / aspect) : 0.0f;
    // A pause sub screen (Techniques, the move list...) drawn over the 3D view with no background is a menu too; it
    // keeps the menu state but starts it only after kSubScreenAlone frames (it opens while the view still fades out).
    const uint32_t subScr = read32(rdram, kSubScr);
    const bool subScreen = subScr >= 0x100000u && subScr < kRamSize - 0x100u &&
                           static_cast<int32_t>(read32(rdram, subScr + kSubScrKind)) >= 0;
    g_subScreenOpen = subScreen;
    if (tutorialUp(rdram) && !subScreen) g_menuSeen = false; // its full-screen backing is part of the game view
    g_subScreenFrames = subScreen ? g_subScreenFrames + 1 : 0;
    const bool keep = subScreen && (g_menuHold > 0 || g_subScreenFrames >= kSubScreenAlone);
    const bool background = g_menuSeen;
    g_menuHold = (g_menuSeen || keep) ? 8 : std::max(0, g_menuHold - 1);
    if (g_playerBarSeen && !background && !keep) g_menuHold = 0; // the game view is back: don't wait the hold out
    g_playerBarSeen = g_menuSeen = false;
    g_ownScreen = g_ownClaimed;
    g_ownClaimed = false;
    if (g_ownScreen) g_menuHold = 0; // our OPTIONS screen lays itself out for the aspect ratio
    setMenuAspect(g_wide && g_menuHold > 0, g_ownScreen ? "our OPTIONS screen" : g_menuHold == 0 ? "no menu left"
                                           : keep && !background ? "an open sub screen" : "a menu");
    if (!g_wide) {
        g_seen.clear();
    } else {
        if (g_menuHold == 0)
            for (const auto& [key, extent] : g_seen) g_known[key] = extent;
        g_last.swap(g_seen);
        g_seen.clear();
    }
    g_ctx = Context{};
    g_region = Region::None;
    g_inIdTrans = false;
}
