// Dynamic HD Button Prompts (Auto / PlayStation / Xbox / Keyboard) for God Hand (SLUS_215.03).
// Built on our own SDK's TextureStore::set_extra_lookup + input::ActivePromptDevice + CC0 Xelu prompt PNGs.
//
// Game-side facts (SLUS_215.03):
//   - core_usa.bin base pointer lives at 0x007479F8 (GameWork.langData).
//   - Texture 0x18 (text icons, 128x128 PSMT8 + CSM1 CLUT): data at core+0xBEBD0, CLUT at core+0xC2CD0.
//   - Texture 0x0F (action prompt, 128x128 PSMT8 + CSM1 CLUT): data at core+0xAA410, CLUT at core+0xAE510.
//   - Both are stored pre-swizzled as 64x64 CT32 (DBW=1) -> PSMT8 (TBW=2).
#include "button_prompts.h"

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "cpu/ee_context.h"
#include "gpu/texture_dumper.h"

#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

uint32_t gh_button_prompts = 0u;  // 0 = Auto, 1 = PlayStation, 2 = Xbox, 3 = Keyboard

namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kCorePointer = 0x007479F8u;
constexpr uint32_t kIconSheetData = 0xBEBD0u;
constexpr uint32_t kIconSheetClut = 0xC2CD0u;
constexpr uint32_t kActionSheetData = 0xAA410u;
constexpr uint32_t kActionSheetClut = 0xAE510u;
constexpr uint32_t kSheetBytes = 16384u;
constexpr uint32_t kClutBytes = 1024u;
constexpr uint32_t kCoreMinSpan = kIconSheetClut + kClutBytes;
constexpr int kSheetSize = 128;
constexpr int kHdScale = 4;
constexpr int kHdSize = kSheetSize * kHdScale;  // 512x512

// GS PSMCT32 & PSMT8 block/column addressing (standard PS2 GS memory layout) to unswizzle 128x128 PSMT8 stored as 64x64 CT32.
uint32_t addrPSMCT32(int dbw, int x, int y) {
    static constexpr uint8_t kBlock32[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };
    static constexpr uint8_t kCol32[2][8] = {
        {0, 1, 4, 5, 8, 9, 12, 13},
        {2, 3, 6, 7, 10, 11, 14, 15},
    };
    const uint32_t page = static_cast<uint32_t>((y / 32) * dbw + (x / 64));
    const uint32_t blk = kBlock32[(y >> 3) & 3][(x >> 3) & 7];
    const uint32_t col = static_cast<uint32_t>((y >> 1) & 3);
    const uint32_t pix = kCol32[y & 1][x & 7];
    return ((page * 32u + blk) * 4u + col) * 16u + pix;
}

uint32_t addrPSMT8(int tbw, int x, int y) {
    static constexpr uint8_t kBlock8[4][8] = {
        {0, 1, 4, 5, 16, 17, 20, 21},
        {2, 3, 6, 7, 18, 19, 22, 23},
        {8, 9, 12, 13, 24, 25, 28, 29},
        {10, 11, 14, 15, 26, 27, 30, 31},
    };
    static constexpr uint8_t kCol8[4][16] = {
        {0, 1, 4, 5, 8, 9, 12, 13, 16, 17, 20, 21, 24, 25, 28, 29},
        {2, 3, 6, 7, 10, 11, 14, 15, 18, 19, 22, 23, 26, 27, 30, 31},
        {32, 33, 36, 37, 40, 41, 44, 45, 48, 49, 52, 53, 56, 57, 60, 61},
        {34, 35, 38, 39, 42, 43, 46, 47, 50, 51, 54, 55, 58, 59, 62, 63},
    };
    const uint32_t page = static_cast<uint32_t>((y / 64) * tbw + (x / 128));
    const uint32_t blk = kBlock8[(y >> 4) & 3][(x >> 4) & 7];
    const uint32_t col = static_cast<uint32_t>((y >> 2) & 3);
    const int row = y & 3;
    int colX = x & 15;
    if (col & 1u) colX ^= 8;
    const uint32_t pix = kCol8[row][colX];
    return ((page * 32u + blk) * 4u + col) * 64u + pix;
}

uint32_t csm1ClutIndex(uint8_t idx) {
    // PS2 GS CSM1 swaps rows 1 and 2 in every 32-entry block.
    const uint32_t b = idx & 0x1Fu;
    if (b >= 8u && b < 16u) return static_cast<uint32_t>(idx + 8u);
    if (b >= 16u && b < 24u) return static_cast<uint32_t>(idx - 8u);
    return idx;
}

// Decode a 128x128 pre-swizzled PSMT8 + CSM1 CLUT sheet from guest RDRAM into TextureStore RGBA8 (GS alpha 0..128).
void decodeSheetRgba(const uint8_t* payload, const uint8_t* clut, std::vector<uint32_t>& outRgba) {
    static std::array<uint16_t, 4096> inv32{};
    static bool invReady = false;
    if (!invReady) {
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                const uint32_t a = addrPSMCT32(1, x, y);
                if (a < 4096u) inv32[a] = static_cast<uint16_t>(y * 64 + x);
            }
        }
        invReady = true;
    }

    uint32_t pal[256]{};
    std::memcpy(pal, clut, sizeof(pal));

    outRgba.resize(static_cast<size_t>(kSheetSize) * kSheetSize);
    for (int y = 0; y < kSheetSize; ++y) {
        for (int x = 0; x < kSheetSize; ++x) {
            const uint32_t byteAddr = addrPSMT8(2, x, y);
            const uint32_t wordIdx = byteAddr >> 2;
            const uint32_t lane = byteAddr & 3u;
            const uint32_t srcOff = static_cast<uint32_t>(inv32[wordIdx & 4095u]) * 4u + lane;
            const uint8_t idx = payload[srcOff & (kSheetBytes - 1u)];
            const uint32_t c = pal[csm1ClutIndex(idx)];
            outRgba[static_cast<size_t>(y) * kSheetSize + x] = c;
        }
    }
}

bool readPromptFile(const std::string& relPath, std::vector<uint8_t>& out) {
#ifdef PS2RECOMP_ANDROID
    const std::string assetPath = std::string("prompts/xelu/") + relPath;
    if (ps2::android_host::ReadAssetBytes(assetPath.c_str(), out)) {
        return !out.empty();
    }
#endif
    const std::filesystem::path p = app::ExeDir() / "resources" / "prompts" / "xelu" / relPath;
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz <= 0 || sz > 4 * 1024 * 1024) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

struct DecodedIcon {
    uint32_t w = 0;
    uint32_t h = 0;
    std::vector<uint32_t> rgba;
};

bool loadIcon(const std::string& relPath, DecodedIcon& out) {
    std::vector<uint8_t> raw;
    if (!readPromptFile(relPath, raw)) return false;
    return ps2::gpu::TextureStore::decode_image_memory(raw.data(), raw.size(), out.w, out.h, out.rgba);
}

// Upscale 128x128 GS RGBA (alpha 0..128) to 512x512 RGBA via bilinear sampling.
void upscaleBase(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst) {
    dst.resize(static_cast<size_t>(kHdSize) * kHdSize, 0u);
    for (int y = 0; y < kHdSize; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(kHdScale) - 0.5f;
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, kSheetSize - 1);
        const int y1 = std::min(y0 + 1, kSheetSize - 1);
        const float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
        for (int x = 0; x < kHdSize; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kHdScale) - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, kSheetSize - 1);
            const int x1 = std::min(x0 + 1, kSheetSize - 1);
            const float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

            const uint32_t c00 = src[static_cast<size_t>(y0) * kSheetSize + x0];
            const uint32_t c10 = src[static_cast<size_t>(y0) * kSheetSize + x1];
            const uint32_t c01 = src[static_cast<size_t>(y1) * kSheetSize + x0];
            const uint32_t c11 = src[static_cast<size_t>(y1) * kSheetSize + x1];
            uint32_t out = 0u;
            for (int ch = 0; ch < 4; ++ch) {
                const int s = ch * 8;
                const float top = static_cast<float>((c00 >> s) & 0xFFu) * (1.0f - wx) +
                                  static_cast<float>((c10 >> s) & 0xFFu) * wx;
                const float bot = static_cast<float>((c01 >> s) & 0xFFu) * (1.0f - wx) +
                                  static_cast<float>((c11 >> s) & 0xFFu) * wx;
                const uint32_t v = static_cast<uint32_t>(std::clamp(static_cast<int>(top * (1.0f - wy) + bot * wy + 0.5f), 0, 255));
                out |= (v << s);
            }
            dst[static_cast<size_t>(y) * kHdSize + x] = out;
        }
    }
}

void clearRect(std::vector<uint32_t>& dst, int x0, int y0, int x1, int y1) {
    x0 = std::clamp(x0, 0, kHdSize);
    y0 = std::clamp(y0, 0, kHdSize);
    x1 = std::clamp(x1, 0, kHdSize);
    y1 = std::clamp(y1, 0, kHdSize);
    for (int y = y0; y < y1; ++y) {
        std::fill_n(dst.data() + static_cast<size_t>(y) * kHdSize + x0, x1 - x0, 0u);
    }
}

// Blit a decoded Xelu icon (already scaled to GS alpha 0..128 by TextureStore::decode_image_memory) into [x0..x1, y0..y1].
void blitIcon(std::vector<uint32_t>& dst, const DecodedIcon& icon, int x0, int y0, int x1, int y1, int pad = 8) {
    if (icon.w == 0 || icon.h == 0 || icon.rgba.empty()) return;
    const int dx0 = std::clamp(x0 + pad, 0, kHdSize);
    const int dy0 = std::clamp(y0 + pad, 0, kHdSize);
    const int dx1 = std::clamp(x1 - pad, 0, kHdSize);
    const int dy1 = std::clamp(y1 - pad, 0, kHdSize);
    const int dw = dx1 - dx0;
    const int dh = dy1 - dy0;
    if (dw <= 0 || dh <= 0) return;

    for (int y = 0; y < dh; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(icon.h) / static_cast<float>(dh) - 0.5f;
        const int sy0 = std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(icon.h) - 1);
        const int sy1 = std::min(sy0 + 1, static_cast<int>(icon.h) - 1);
        const float wy = std::clamp(fy - static_cast<float>(sy0), 0.0f, 1.0f);
        for (int x = 0; x < dw; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(icon.w) / static_cast<float>(dw) - 0.5f;
            const int sx0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(icon.w) - 1);
            const int sx1 = std::min(sx0 + 1, static_cast<int>(icon.w) - 1);
            const float wx = std::clamp(fx - static_cast<float>(sx0), 0.0f, 1.0f);

            const uint32_t c00 = icon.rgba[static_cast<size_t>(sy0) * icon.w + sx0];
            const uint32_t c10 = icon.rgba[static_cast<size_t>(sy0) * icon.w + sx1];
            const uint32_t c01 = icon.rgba[static_cast<size_t>(sy1) * icon.w + sx0];
            const uint32_t c11 = icon.rgba[static_cast<size_t>(sy1) * icon.w + sx1];
            uint32_t out = 0u;
            for (int ch = 0; ch < 4; ++ch) {
                const int s = ch * 8;
                const float top = static_cast<float>((c00 >> s) & 0xFFu) * (1.0f - wx) +
                                  static_cast<float>((c10 >> s) & 0xFFu) * wx;
                const float bot = static_cast<float>((c01 >> s) & 0xFFu) * (1.0f - wx) +
                                  static_cast<float>((c11 >> s) & 0xFFu) * wx;
                const uint32_t v = static_cast<uint32_t>(std::clamp(static_cast<int>(top * (1.0f - wy) + bot * wy + 0.5f), 0, 255));
                out |= (v << s);
            }
            dst[static_cast<size_t>(dy0 + y) * kHdSize + (dx0 + x)] = out;
        }
    }
}

// 14 cells of texture 0x18 (order: Circle, Triangle, Square, Cross, L1, R1, L2, R2, L3, R3, LeftStick, RightStick, Start, Select).
constexpr int kCellPos[14][2] = {
    {0, 0},   {32, 0},  {64, 0},  {96, 0},
    {64, 32}, {0, 32},  {96, 32}, {32, 32},
    {32, 64}, {0, 64},  {96, 64}, {64, 64},
    {32, 96}, {0, 96},
};

constexpr const char* kXboxFiles[14] = {
    "xbox360/360_B.png", "xbox360/360_Y.png", "xbox360/360_X.png", "xbox360/360_A.png",
    "xbox360/360_LB.png", "xbox360/360_RB.png", "xbox360/360_LT.png", "xbox360/360_RT.png",
    "xbox360/360_Left_Stick_Click.png", "xbox360/360_Right_Stick_Click.png",
    "xbox360/360_Left_Stick.png", "xbox360/360_Right_Stick.png",
    "xbox360/360_Start_Alt.png", "xbox360/360_Back_Alt.png",
};

constexpr const char* kKeyboardFiles[14] = {
    "keyboard/L_Key_Light.png", "keyboard/I_Key_Light.png", "keyboard/J_Key_Light.png", "keyboard/K_Key_Light.png",
    "keyboard/Q_Key_Light.png", "keyboard/E_Key_Light.png", "keyboard/U_Key_Light.png", "keyboard/O_Key_Light.png",
    "keyboard/F_Key_Light.png", "keyboard/R_Key_Light.png",
    "keyboard/W_Key_Light.png", "keyboard/Arrow_Up_Key_Light.png",
    "keyboard/Enter_Key_Light.png", "keyboard/Tab_Key_Light.png",
};

// Action prompt sheet (texture 0x0F) bottom row 4 shapes: {iconIdx, clearRect(x0,y0,x1,y1), drawRect(x0,y0,x1,y1)}
struct ActionSlot {
    int icon;
    int cx0, cy0, cx1, cy1;
    int dx0, dy0, dx1, dy1;
};
constexpr ActionSlot kActionSlots[4] = {
    {1, 0, 100, 30, 128, 0, 101, 29, 128},    // Triangle
    {0, 32, 97, 66, 128, 33, 98, 64, 128},    // Circle
    {2, 68, 100, 98, 128, 70, 102, 96, 128},  // Square
    {3, 99, 100, 128, 128, 100, 102, 128, 128}, // Cross
};

std::mutex g_mu;
bool g_initialized = false;
uint64_t g_iconHash = 0u;
uint64_t g_actionHash = 0u;
std::vector<uint32_t> g_origIcon;
std::vector<uint32_t> g_origAction;
std::vector<uint32_t> g_curIconHd;
std::vector<uint32_t> g_curActionHd;
input::PromptDevice g_activeSet = input::PromptDevice::PlayStation;
bool g_hasReplacement = false;

input::PromptDevice desiredSet() {
    switch (gh_button_prompts) {
        case 1u: return input::PromptDevice::PlayStation;
        case 2u: return input::PromptDevice::Xbox;
        case 3u: return input::PromptDevice::Keyboard;
        default: return input::ActivePromptDevice();
    }
}

void rebuildSheetsLocked(input::PromptDevice set) {
    g_activeSet = set;
    if (set == input::PromptDevice::PlayStation) {
        g_hasReplacement = false;
        g_curIconHd.clear();
        g_curActionHd.clear();
        return;
    }

    const char* const* files = (set == input::PromptDevice::Keyboard) ? kKeyboardFiles : kXboxFiles;
    DecodedIcon icons[14];
    int loaded = 0;
    for (int i = 0; i < 14; ++i) {
        if (loadIcon(files[i], icons[i])) ++loaded;
    }
    if (loaded == 0) {
        g_hasReplacement = false;
        return;
    }

    upscaleBase(g_origIcon, g_curIconHd);
    for (int i = 0; i < 14; ++i) {
        if (icons[i].rgba.empty()) continue;
        const int x0 = kCellPos[i][0] * kHdScale;
        const int y0 = kCellPos[i][1] * kHdScale;
        clearRect(g_curIconHd, x0, y0, x0 + 32 * kHdScale, y0 + 32 * kHdScale);
        blitIcon(g_curIconHd, icons[i], x0, y0, x0 + 32 * kHdScale, y0 + 32 * kHdScale, 10);
    }

    upscaleBase(g_origAction, g_curActionHd);
    for (const ActionSlot& s : kActionSlots) {
        if (icons[s.icon].rgba.empty()) continue;
        clearRect(g_curActionHd, s.cx0 * kHdScale, s.cy0 * kHdScale, s.cx1 * kHdScale, s.cy1 * kHdScale);
        blitIcon(g_curActionHd, icons[s.icon], s.dx0 * kHdScale, s.dy0 * kHdScale, s.dx1 * kHdScale, s.dy1 * kHdScale, 4);
    }

    g_hasReplacement = true;
    LOGR("prompts: built %s HD button prompt sheets (%d/14 icons)",
         set == input::PromptDevice::Keyboard ? "Keyboard" : "Xbox", loaded);
}

bool extraLookup(uint64_t hash, uint32_t& outW, uint32_t& outH, std::vector<uint32_t>& outRgba) {
    std::lock_guard lk(g_mu);
    if (!g_hasReplacement) return false;
    if (hash == g_iconHash && !g_curIconHd.empty()) {
        outW = kHdSize;
        outH = kHdSize;
        outRgba = g_curIconHd;
        return true;
    }
    if (hash == g_actionHash && !g_curActionHd.empty()) {
        outW = kHdSize;
        outH = kHdSize;
        outRgba = g_curActionHd;
        return true;
    }
    return false;
}

}  // namespace

void gh_button_prompts_frame(const ps2::CpuContext& ctx) {
    if (!ctx.rdram) return;
    if (!g_initialized) {
        uint32_t core = 0u;
        std::memcpy(&core, ctx.rdram + (kCorePointer & kRamMask), 4);
        core &= 0x1FFFFFFFu;
        if (core < 0x100000u || core + kCoreMinSpan > kRamSize) return;
        // Verify TEX0 header at icon sheet (data - 0xC0) matches 0x20000001DD308000 (128x128 PSMT8).
        uint64_t tex0 = 0u;
        std::memcpy(&tex0, ctx.rdram + ((core + kIconSheetData - 0xC0u) & kRamMask), 8);
        if (tex0 != 0x20000001DD308000ull) return;

        std::vector<uint32_t> origIcon, origAction;
        decodeSheetRgba(ctx.rdram + core + kIconSheetData, ctx.rdram + core + kIconSheetClut, origIcon);
        decodeSheetRgba(ctx.rdram + core + kActionSheetData, ctx.rdram + core + kActionSheetClut, origAction);

        const uint64_t iconHash = ps2::gpu::TextureStore::compute_hash(0u, kSheetSize, kSheetSize, origIcon.data());
        const uint64_t actionHash = ps2::gpu::TextureStore::compute_hash(0u, kSheetSize, kSheetSize, origAction.data());

        {
            std::lock_guard lk(g_mu);
            g_origIcon = std::move(origIcon);
            g_origAction = std::move(origAction);
            g_iconHash = iconHash;
            g_actionHash = actionHash;
            g_initialized = true;
            rebuildSheetsLocked(desiredSet());
        }
        ps2::gpu::TextureStore::instance().set_extra_lookup(extraLookup);
        LOGR("prompts: hooked core_usa.bin at 0x%08X (icon=0x%016llx action=0x%016llx)",
             core, static_cast<unsigned long long>(iconHash), static_cast<unsigned long long>(actionHash));
        return;
    }

    const input::PromptDevice want = desiredSet();
    if (want != g_activeSet) {
        {
            std::lock_guard lk(g_mu);
            if (want == g_activeSet) return;
            rebuildSheetsLocked(want);
        }
        ps2::gpu::TextureStore::instance().clear_cache();
    }
}
