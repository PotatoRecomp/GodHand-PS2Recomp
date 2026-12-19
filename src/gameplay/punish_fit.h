#pragma once

#include "cpu/ee_context.h"

#include <cstdint>
#include <string>

// Buck Breaker's offline punish fits (resources/punish_fit.txt): per-body placement, height, waist bend, arm poses,
// float precision sampling, Gorilla Suplex fallback, and frontcam variants.
namespace gh_punish_fit {

enum Punish : int {
    Suplex = 0,
    Stinger = 1,
    CobraTwist = 2,
    Spanking = 3,
    GorillaSuplex = 4,
    kPunishCount = 5,
};

// Unused guest RDRAM hole above Buck Breaker's motion area (0x007E0000..0x00810000).
inline constexpr uint32_t kRewriteArea = 0x00810000u;
inline constexpr uint32_t kRewriteAreaEnd = 0x00860000u;

void init();
void frame(ps2::CpuContext& ctx);
void onMotionSample(ps2::CpuContext& ctx);

void setChanged(uint32_t enemy, bool changed);
[[nodiscard]] bool doesntFit(const uint8_t* rdram, uint32_t enemy, int punish);
[[nodiscard]] bool suplexAsGorilla(const uint8_t* rdram, uint32_t enemy);
[[nodiscard]] bool suplexIsChestGrab(const uint8_t* rdram, uint32_t enemy);
[[nodiscard]] float bustHold(const uint8_t* rdram, uint32_t model);

// Pure parser test hook: returns total fits loaded from text content.
size_t loadFromText(const std::string& text, const char* sourceName);

}  // namespace gh_punish_fit

// Calls the recompiled original sub_002A8578 (startMotion) directly, bypassing the EE_FUNC hook.
void gh_call_start_motion_orig(ps2::CpuContext& ctx);
