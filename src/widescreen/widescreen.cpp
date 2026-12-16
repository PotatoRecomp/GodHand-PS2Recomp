// Widescreen 3D (config/widescreen.toml), after God Hand: Rearmed's widescreen.cpp (GPL-3), its port of the PCSX2 16:9
// patch by nemesis2000 and Arapapa: the camera sees A / (4/3) wider, A being the SDK's output aspect, and the text and
// the health gauge are drawn (4/3) / A as wide. The rest of the 2D stays stretched: the game draws it into its own
// buffer (fbp 0xE00) and copies that to the screen in one sprite, so the SDK's 2D squeeze never sees it.
// ponytail: the pnach's 2D only; Rearmed's hud_layout.cpp (per-widget anchors, 4:3 menus) when the stretch matters.
#include "app/app.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_context.h"

#include <bit>
#include <cstring>

namespace {
constexpr float kCamera = 0.93333334f; // 0x3F6EEEEF, the PS2's camera width (0x30B8F0)
constexpr uint32_t kCameraStore = 0x586B88u, kRamMask = 0x1FFFFFFu;

float wider() { return app::OutputAspect() / (4.0f / 3.0f); }

// The value a replaced lui/ori leaves in $at.
bool loadAt(ps2::CpuContext& ctx, float value) {
    ctx.gpr[1].s64[0] = std::bit_cast<int32_t>(value);
    return true;
}
} // namespace

// ori at,at,0xEEEF: the camera's horizontal view.
EE_MID_HOOK_BOOL(gh_ws_camera_width) {
    const float w = wider();
    return w > 1.001f && loadAt(ctx, kCamera * w);
}

// ori at,at,0x6666 (0.9): the font's width.
EE_MID_HOOK_BOOL(gh_ws_font_width) {
    const float w = wider();
    return w > 1.001f && loadAt(ctx, 0.9f / w);
}

// lui at,0x3F80 (1.0): the health gauge's width.
EE_MID_HOOK_BOOL(gh_ws_gauge_width) {
    const float w = wider();
    return w > 1.001f && loadAt(ctx, 1.0f / w);
}

// lwc1 f4,0x6B88(v0): the screen fade reads the camera width; it keeps the PS2's, or wide screens fade only part.
EE_MID_HOOK_BOOL(gh_ws_fade_scale) {
    ctx.fpr[4] = std::bit_cast<uint32_t>(kCamera);
    return true;
}

// swc1 f24,0xD4(s4): the models' clip height, scaled back to the PS2's so wide screens stay in the GS's range.
EE_MID_HOOK_BOOL(gh_ws_model_clip) {
    float stored;
    std::memcpy(&stored, ctx.rdram + kCameraStore, 4);
    const float value = std::bit_cast<float>(ctx.fpr[24]) * stored / kCamera;
    std::memcpy(ctx.rdram + ((ctx.gpr[20].u32[0] + 0xD4u) & kRamMask), &value, 4);
    return true;
}
