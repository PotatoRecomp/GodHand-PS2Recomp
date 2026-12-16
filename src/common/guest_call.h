#pragma once

#include "core/log.h"
#include "cpu/ee_context.h"
#include "kernel/runtime.h"

#include <cstddef>
#include <cstring>
#include <initializer_list>

// A game function run to its end with these arguments (a0..a3, t0..t3), the registers as they were after it
// (not cop0, the interrupts or the cycle count: those go on).
inline void callGuest(ps2::CpuContext &c, uint32_t address, std::initializer_list<uint32_t> args)
{
    const ps2::RecompFn fn = c.rt->lookup_fn(address);
    if (!fn)
    {
        LOGW("guest call: no function at %08x", address);
        return;
    }
    constexpr size_t kGprs = offsetof(ps2::CpuContext, cop0), kFprs = offsetof(ps2::CpuContext, fpr);
    constexpr size_t kFprsEnd = offsetof(ps2::CpuContext, rdram);
    alignas(16) uint8_t saved[kGprs + (kFprsEnd - kFprs)];
    auto *raw = reinterpret_cast<uint8_t *>(&c);
    std::memcpy(saved, raw, kGprs);
    std::memcpy(saved + kGprs, raw + kFprs, kFprsEnd - kFprs);
    int reg = 4;
    for (const uint32_t a : args)
        c.gpr[reg++].s64[0] = static_cast<int32_t>(a);
    c.gpr[31].u64[0] = c.pc;
    fn(c);
    std::memcpy(raw, saved, kGprs);
    std::memcpy(raw + kFprs, saved + kGprs, kFprsEnd - kFprs);
}
