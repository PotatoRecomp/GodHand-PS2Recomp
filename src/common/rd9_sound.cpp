// Rd9Sound: the game's IOP sound driver RPC (SID 0x19720317), driven onto the SPU2 core.
#include "core/log.h"
#include "cpu/ee_ops.h"
#include "hw/spu2.h"
#include "kernel/hle_install.h"
#include "kernel/runtime.h"
#include "../gameplay/audio_mixer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace ps2 {
namespace {

// EE RDRAM through its cached/uncached mirrors; the driver never points at SPR.
uint8_t* guest_span(CpuContext& c, uint32_t addr, size_t len) {
    const uint32_t hi = addr & 0xFE000000u;
    if (!len || (hi != 0 && hi != 0x20000000u && hi != 0x30000000u && hi != 0x80000000u && hi != 0xA0000000u))
        return nullptr;
    const uint32_t phys = addr & 0x01FFFFFFu;
    return phys + len <= mem::kRdramSize ? c.rdram + phys : nullptr;
}

struct Rd9Sound {
    struct Bank {
        uint32_t descriptors = 0;
        uint32_t spu_base = 0;
    };
    struct Voice {
        uint32_t id = 0;
        uint32_t rate = 0;
        uint16_t flags = 0;
        int16_t note = 0;
        uint16_t left = 0, right = 0;
    };
    uint32_t commands = 0, status = 0;
    Bank banks[2][48]{};
    Voice voices[hw::Spu2Core::kTotalVoices]{};

    void rpc(CpuContext& c, uint32_t fno, uint32_t packet, uint32_t size);
};

void Rd9Sound::rpc(CpuContext& c, uint32_t fno, uint32_t packet, uint32_t size) {
    if (fno == 0 && size >= 12) {
        *this = {};
        commands = mem::read32(c, packet + 4);
        status = mem::read32(c, packet + 8);
        return;
    }
    if ((fno == 3 || fno == 6) && size >= 24) {
        const uint32_t bank = mem::read32(c, packet + 4);
        if (bank < 48) {
            banks[fno == 6][bank] = {mem::read32(c, packet + 16), mem::read32(c, packet + 20)};
        }
        return;
    }
    if (fno != 2 || !commands || !status || !guest_span(c, commands, 0x800) ||
        !guest_span(c, status, 0x800)) return;

    auto& spu = *c.rt->spu2;
    const auto& ram = c.rt->iop_ram;
    for (uint32_t slot = 0; slot < hw::Spu2Core::kTotalVoices; ++slot) {
        const uint32_t cmd = commands + slot * 32;
        const uint32_t reply = status + slot * 8;
        auto& v = voices[slot];
        const uint16_t flags = mem::read16(c, cmd);
        if (!flags) {
            if (v.flags) v = {};
            mem::write32(c, reply, 0);
            mem::write32(c, reply + 4, 0);
            continue;
        }

        const uint32_t id = mem::read32(c, cmd + 4);
        const uint16_t entry = static_cast<uint16_t>((slot / 24) | ((slot % 24) << 1));
        const uint32_t mask = 1u << (slot % 24);
        if (id != v.id || !v.flags) {
            v = {};
            const uint8_t kind = mem::read8(c, cmd + 3);
            const uint16_t bank = mem::read16(c, cmd + 12);
            const uint16_t wave = mem::read16(c, cmd + 16);
            if ((kind == 1 || kind == 4) && bank < 48) {
                const Bank& b = banks[kind == 4][bank];
                const uint64_t off = uint64_t(b.descriptors) + wave * 16u;
                if (b.descriptors && off + 12 <= ram.size()) {
                    uint32_t offset;
                    uint16_t adsr1, adsr2;
                    std::memcpy(&offset, ram.data() + off, 4);
                    std::memcpy(&v.rate, ram.data() + off + 4, 4);
                    std::memcpy(&adsr1, ram.data() + off + 8, 2);
                    std::memcpy(&adsr2, ram.data() + off + 10, 2);
                    if (v.rate && uint64_t(b.spu_base) + offset < hw::Spu2Core::kRamBytes) {
                        v.id = id;
                        v.flags = 1;
                        spu.set_addr(0x2000 | entry, b.spu_base + offset);
                        spu.set_param(0x0300 | entry, adsr1);
                        spu.set_param(0x0400 | entry, adsr2);
                    }
                }
            }
            if (!v.flags) {
                static std::unordered_set<uint32_t> seen;
                const bool loaded = (kind == 1 || kind == 4) && bank < 48 && banks[kind == 4][bank].descriptors;
                if (seen.insert(uint32_t(kind) << 24 | uint32_t(bank) << 8 | loaded).second)
                    LOGD("[RD9] dropped slot=%u kind=%u bank=%u wave=%u flags=%x bank_loaded=%d",
                         slot, kind, bank, wave, flags, loaded);
            }
        }
        if (v.flags) {
            const int16_t note = static_cast<int16_t>(mem::read16(c, cmd + 24));
            const float sfx_gain = gh_effects_gain();
            const auto scale_vol = [sfx_gain](uint16_t raw) -> uint16_t {
                // SPU2 voice volume bits 0..14 are signed 15-bit linear amplitude (bit 15 = sweep mode, never set here).
                if (raw & 0x8000u) return raw;
                const int16_t s = static_cast<int16_t>(static_cast<int16_t>(raw << 1) >> 1);
                const int32_t scaled = std::clamp(static_cast<int32_t>(std::lround(static_cast<float>(s) * sfx_gain)), -16384, 16383);
                return static_cast<uint16_t>(scaled & 0x7FFFu);
            };
            const uint16_t left = scale_vol(mem::read16(c, cmd + 26));
            const uint16_t right = scale_vol(mem::read16(c, cmd + 28));
            if (!(v.flags & 2) || note != v.note) {
                const double pitch = 4096.0 * v.rate / 48000.0 * std::exp2(note / 1536.0);
                spu.set_param(0x0200 | entry, static_cast<uint16_t>(std::min(16383.0, pitch)));
                v.note = note;
            }
            if (!(v.flags & 2) || v.left != left) spu.set_param(entry, left);
            if (!(v.flags & 2) || v.right != right) spu.set_param(0x0100 | entry, right);
            v.left = left;
            v.right = right;
            if ((flags & 2) && !(v.flags & 2)) {
                spu.set_switch(0x1500 | (entry & 1), mask);
                v.flags |= 2;
                static unsigned logs = 0;
                if (logs++ < 16)
                    LOGD("[RD9] SPU2 key-on slot=%u id=%x rate=%u volume=%u,%u", slot, id, v.rate, left, right);
            }
            if ((flags & 0x20) && !(v.flags & 0x20)) {
                spu.set_param(0x0300 | entry, 0x00ff);
                spu.set_param(0x0400 | entry, 0x5fc0);
                v.flags |= 0x20;
            }
            if ((flags & 0x10) && !(v.flags & 0x10)) {
                if (v.flags & 2) spu.key_off_voice(slot);
                v.flags |= flags & 0x8010;
            }
            if (v.flags & 2) {
                if (!spu.is_voice_active(slot)) v.flags |= 0x80;
            } else if (v.flags & 0x10) {
                v.flags |= 0x80;
            }
        }
        mem::write32(c, reply, v.flags);
        mem::write32(c, reply + 4, v.id);
    }
}

Rd9Sound rd9;

void rd9_rpc(CpuContext& c, const hle::RpcCall& call) {
    if (!call.recv || !call.recv_size || call.recv_size > 65536) return;
    if ((call.send & 0x01FFFFFFu) != (call.recv & 0x01FFFFFFu) || !call.send)
        if (uint8_t* p = guest_span(c, call.recv, call.recv_size)) std::memset(p, 0, call.recv_size);
    if (c.rt && c.rt->spu2 && call.send && guest_span(c, call.send, call.send_size))
        rd9.rpc(c, call.fno, call.send, call.send_size);
}

}  // namespace
}  // namespace ps2

void install_rd9_sound() { ps2::hle::register_rpc_handler(0x19720317u, ps2::rd9_rpc); }
