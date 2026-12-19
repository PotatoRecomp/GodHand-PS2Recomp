#pragma once

#include "core/log.h"
#include "cpu/ee_context.h"
#include "kernel/runtime.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

// A game function run to its end with these arguments (a0..a3, t0..t3), the registers as they were after it
// (not cop0, the interrupts or the cycle count: those go on).
inline uint32_t callGuestValue(ps2::CpuContext &c, uint32_t address, std::initializer_list<uint32_t> args,
                               bool hasF12 = false, float f12 = 0.0f, uint32_t customSp = 0u)
{
    const ps2::RecompFn fn = c.rt->lookup_fn(address);
    if (!fn)
    {
        LOGW("guest call: no function at %08x", address);
        return 0u;
    }
    constexpr size_t kGprs = offsetof(ps2::CpuContext, cop0), kFprs = offsetof(ps2::CpuContext, fpr);
    constexpr size_t kFprsEnd = offsetof(ps2::CpuContext, rdram);
    alignas(16) uint8_t saved[kGprs + (kFprsEnd - kFprs)];
    auto *raw = reinterpret_cast<uint8_t *>(&c);
    std::memcpy(saved, raw, kGprs);
    std::memcpy(saved + kGprs, raw + kFprs, kFprsEnd - kFprs);

    if (customSp != 0u)
        c.gpr[29].s64[0] = static_cast<int32_t>(customSp);
    int reg = 4;
    for (const uint32_t a : args)
    {
        if (reg > 11)
            break;
        c.gpr[reg++].s64[0] = static_cast<int32_t>(a);
    }
    if (hasF12)
        c.fpr[12] = std::bit_cast<uint32_t>(f12);
    c.gpr[31].u64[0] = c.pc;
    fn(c);
    const uint32_t ret = c.gpr[2].u32[0];
    std::memcpy(raw, saved, kGprs);
    std::memcpy(raw + kFprs, saved + kGprs, kFprsEnd - kFprs);
    return ret;
}

inline void callGuest(ps2::CpuContext &c, uint32_t address, std::initializer_list<uint32_t> args)
{
    (void)callGuestValue(c, address, args);
}

inline uint32_t callGuestF12(ps2::CpuContext &c, uint32_t address, std::initializer_list<uint32_t> args, float f12)
{
    return callGuestValue(c, address, args, true, f12, 0u);
}

inline uint32_t callGuestAtStack(ps2::CpuContext &c, uint32_t address, std::initializer_list<uint32_t> args, uint32_t customSp)
{
    return callGuestValue(c, address, args, false, 0.0f, customSp);
}
