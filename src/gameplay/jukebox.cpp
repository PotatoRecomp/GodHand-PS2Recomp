// Shop Jukebox Gene visibility fix (SLUS_215.03), ported from God Hand: Rearmed's jukebox.cpp (GPL-3):
// Opening the shop Jukebox (D_007474B0 != 0) sets STP_PL | STP_EM (0xC0000000) in GameWork.flags5D8 (0x747A78),
// which makes Gene's Move (0x00100530) return immediately and hides him. Temporarily lift those two bits around
// Gene's Move while the Jukebox is open so Gene stays in the picture.
#include "cpu/ee_abi.h"

#include <cstdint>
#include <cstring>

namespace {

constexpr uint32_t kRamMask = 0x1FFFFFFu;
constexpr uint32_t kJukeBoxOpen = 0x7474B0u;    // GameWork + 0x10: JukeBox object pointer (0 when closed)
constexpr uint32_t kGameFlags5D8 = 0x747A78u;   // GameWork + 0x5D8 (STP flags)
constexpr uint32_t kPlayerOffBits = 0xC0000000u;  // STP_PL | STP_EM

uint32_t rd32(const uint8_t* rdram, uint32_t addr) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (addr & kRamMask), 4);
    return v;
}
void wr32(uint8_t* rdram, uint32_t addr, uint32_t v) { std::memcpy(rdram + (addr & kRamMask), &v, 4); }

}  // namespace

EE_FUNC(sub_00100530) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t flags = rd32(rdram, kGameFlags5D8);
    const bool lift = rd32(rdram, kJukeBoxOpen) != 0u && (flags & kPlayerOffBits) != 0u;
    if (lift) wr32(rdram, kGameFlags5D8, flags & ~kPlayerOffBits);
    __imp__sub_00100530(ctx);
    if (lift) wr32(rdram, kGameFlags5D8, (rd32(rdram, kGameFlags5D8) & ~kPlayerOffBits) | (flags & kPlayerOffBits));
}
