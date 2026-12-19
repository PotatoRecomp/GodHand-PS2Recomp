#include "kernel/runtime.h"
#include "core/log.h"
#include "kernel/hle_install.h"
#include "cpu/ops_vu0.h"
#include "../fps60/fps60.h"
#include "../gameplay/game_options.h"

namespace {
using namespace ps2;

// The game relocates SNR2 code in place. Only fetch instructions from the
// loaded image, not its relocation records or arbitrary guest data.
struct Module {
    uint32_t base, end;
    std::unordered_map<uint32_t, RecompFn> services;
    std::vector<OverlayPatch> fps60;
    std::vector<OptOverlayPatch> opts;
};
std::vector<Module> modules;
std::unordered_map<uint32_t, OverlayPatch> fps60_patches; // the loaded modules', by pc
std::unordered_map<uint32_t, OptOverlayPatch> opt_patches; // option patches (always checked)

bool load_module(CpuContext& c, uint32_t base) {
    if (base > mem::kRdramSize - 64 || mem::read32(c,base) != 0x32524e53) return false;
    const auto offset = [&](uint32_t addr) {
        const auto value = mem::read32(c,addr);
        return value >= base ? value - base : value;
    };
    const auto end = offset(base+4);
    const auto table = offset(base+12);
    const auto count = mem::read32(c,base+16);
    const auto available = mem::kRdramSize - base;
    if (end > available || table > available || count > (available-table)/12) return false;
    std::erase_if(modules, [=](const Module& m) { return base < m.end && m.base < base + end; });
    auto& image = modules.emplace_back(Module{base,base+end,{}});
    for (uint32_t i=0; i<count; ++i) {
        const auto entry = base + table + i*12;
        const auto name = offset(entry), addr = offset(entry+4);
        if (name >= end || !addr || addr >= end) continue;
        auto text = reinterpret_cast<const char*>(c.rdram + base + name);
        auto stop = static_cast<const char*>(std::memchr(text,0,end-name));
        if (!stop) continue;
        if (auto handler = hle::lookup_standard_hle({text,size_t(stop-text)}))
            image.services.emplace(base+addr,handler);
    }
    image.fps60 = gh_fps60_module_patches(c.rdram, base, end);
    image.opts = gh_overlay_opt_patches(c.rdram, base, end);
    fps60_patches.clear();
    opt_patches.clear();
    for (const auto& m : modules) {
        for (const auto& p : m.fps60) fps60_patches.emplace(p.pc, p);
        for (const auto& p : m.opts) opt_patches.emplace(p.pc, p);
    }
    LOGD("SNR2: base=%08x end=%08x services=%zu",base,image.end,image.services.size());
    return true;
}

const Module* lookup(uint32_t pc) {
    if (pc & 3) return nullptr;
    for (const auto& image : modules)
        if (pc >= image.base + 0x40 && pc < image.end) return &image;
    return nullptr;
}

[[noreturn]] void unsupported(CpuContext& c, uint32_t pc, uint32_t w) {
    LOGE("SNR2: unsupported instruction %08x at %08x (ra=%08x)", w, pc, c.gpr[31].u32[0]);
    c.rt->request_stop(2);
}

void execute(CpuContext& c) {
    uint32_t pc = c.pc;
    const uint32_t ret = c.gpr[31].u32[0];
    uint32_t next = pc + 4;
    bool delay = false;
    bool entry = true;
    uint32_t end = 0;
    for (;;) {
        if (entry || pc >= end) {
            const auto* image = lookup(pc);
            if (!image) {
                if (pc == ret) return;
                call_indirect(c, c.pc, pc);
            } else {
                end = image->end;
                auto it = image->services.find(pc);
                if (it == image->services.end()) entry = false;
                else it->second(c);
            }
            if (entry) {
                pc = c.gpr[31].u32[0];
                if (pc == ret) return;
                next = pc + 4;
                continue;
            }
        }
        uint32_t w = mem::read32(c, pc);
        bool skip = false;
        if (!fps60_patches.empty() && gh_fps60_on())
            if (const auto p = fps60_patches.find(pc); p != fps60_patches.end()) {
                if (p->second.hook) p->second.hook(c);
                if (p->second.replace) skip = p->second.replace(c);
                if (p->second.alt) w = p->second.alt;
            }
        if (!opt_patches.empty())
            if (const auto p = opt_patches.find(pc); p != opt_patches.end()) {
                if (!p->second.enabled || p->second.enabled())
                    if (p->second.alt) w = p->second.alt;
            }
        const unsigned op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31;
        const unsigned rd = w >> 11 & 31, sa = w >> 6 & 31, fn = w & 63;
        const int32_t imm = int16_t(w);
        const uint64_t a = c.gpr[rs].u64[0], b = c.gpr[rt].u64[0];
        const uint32_t addr = uint32_t(a) + imm;
        uint32_t after = next + 4;
        bool transfer = false;
        auto jump = [&](uint32_t dst) { after = dst; transfer = true; };
        auto branch = [&](bool take, bool likely) {
            if (take) jump(pc + 4 + imm * 4);
            else if (likely) { next += 4; after += 4; }
        };
        using namespace ops;
        if (!skip) switch (op) {
        case 0:
            switch (fn) {
            case 0: write_s32(c,rd,uint32_t(b) << sa); break;
            case 2: write_s32(c,rd,uint32_t(b) >> sa); break;
            case 3: write_s32(c,rd,int32_t(b) >> sa); break;
            case 4: write_s32(c,rd,uint32_t(b) << (a & 31)); break;
            case 6: write_s32(c,rd,uint32_t(b) >> (a & 31)); break;
            case 7: write_s32(c,rd,int32_t(b) >> (a & 31)); break;
            case 8: jump(a); break;
            case 9: write_s32(c,rd,pc+8); jump(a); break;
            case 10: if (!b) write_u64(c,rd,a); break;
            case 11: if (b) write_u64(c,rd,a); break;
            case 12: kernel::syscall(c,pc); break;
            case 13: guest_break(c,pc);
            case 15: break;
            case 16: write_u64(c,rd,c.hi.u64[0]); break;
            case 18: write_u64(c,rd,c.lo.u64[0]); break;
            case 20: write_u64(c,rd,b<<(a&63)); break;
            case 22: write_u64(c,rd,b>>(a&63)); break;
            case 23: write_u64(c,rd,int64_t(b)>>(a&63)); break;
            case 24: mult32(c,rd,rs,rt); break;
            case 25: multu32(c,rd,rs,rt); break;
            case 26: div32(c,rs,rt,false); break;
            case 27: divu32(c,rs,rt,false); break;
            case 33: write_s32(c,rd,a+b); break;
            case 35: write_s32(c,rd,a-b); break;
            case 36: write_u64(c,rd,a&b); break;
            case 37: write_u64(c,rd,a|b); break;
            case 38: write_u64(c,rd,a^b); break;
            case 39: write_u64(c,rd,~(a|b)); break;
            case 42: write_u64(c,rd,int64_t(a)<int64_t(b)); break;
            case 43: write_u64(c,rd,a<b); break;
            case 45: write_u64(c,rd,a+b); break;
            case 47: write_u64(c,rd,a-b); break;
            case 56: write_u64(c,rd,b<<sa); break;
            case 58: write_u64(c,rd,b>>sa); break;
            case 59: write_u64(c,rd,int64_t(b)>>sa); break;
            case 60: write_u64(c,rd,b<<(sa+32)); break;
            case 62: write_u64(c,rd,b>>(sa+32)); break;
            case 63: write_u64(c,rd,int64_t(b)>>(sa+32)); break;
            default: unsupported(c,pc,w);
            }
            break;
        case 1:
            if (rt > 3) unsupported(c,pc,w);
            branch((int64_t(a)<0) != bool(rt&1),rt&2); break;
        case 2: case 3:
            if (op==3) write_s32(c,31,pc+8);
            jump((w & 0x03ffffff) << 2); break;
        case 4: case 20: branch(a==b,op==20); break;
        case 5: case 21: branch(a!=b,op==21); break;
        case 6: case 22: branch(int64_t(a)<=0,op==22); break;
        case 7: case 23: branch(int64_t(a)>0,op==23); break;
        case 9: write_s32(c,rt,addr); break;
        case 10: write_u64(c,rt,int64_t(a)<imm); break;
        case 11: write_u64(c,rt,a<uint64_t(imm)); break;
        case 12: write_u64(c,rt,a&uint16_t(w)); break;
        case 13: write_u64(c,rt,a|uint16_t(w)); break;
        case 14: write_u64(c,rt,a^uint16_t(w)); break;
        case 15: write_s32(c,rt,w<<16); break;
        case 17: {
            const auto x=c.fpr[rd], y=c.fpr[rt];
            auto& z=c.fpr[sa];
            if (rs==0) write_s32(c,rt,x);
            else if (rs==4) c.fpr[rd]=b;
            else if (rs==8) branch(fpu::cond_flag(c)==bool(rt&1),rt&2);
            else if (rs==20 && fn==32) z=fpu::cvt_s_w(x);
            else if (rs==16) {
                switch (fn) {
                case 0: z=fpu::add_s(x,y); break;
                case 1: z=fpu::sub_s(x,y); break;
                case 2: z=fpu::mul_s(x,y); break;
                case 3: z=fpu::div_s(c,x,y); break;
                case 4: z=fpu::sqrt_s(c,y); break;
                case 5: z=fpu::abs_s(x); break;
                case 6: z=x; break;
                case 7: z=fpu::neg_s(x); break;
                case 36: z=fpu::cvt_w_s(x); break;
                case 50: fpu::cmp_eq(c,x,y); break;
                case 52: fpu::cmp_lt(c,x,y); break;
                case 54: fpu::cmp_le(c,x,y); break;
                default: unsupported(c,pc,w);
                }
            } else unsupported(c,pc,w);
            break;
        }
        case 18: {
            // VU0 macro mode. Covers what the disc's SNR2 modules use.
            using vu0::ScalarOp;
            const uint8_t dest = rs & 15, fs = rd, ft = rt, fd = sa;
            if (rs == 1) { if (rt) c.gpr[rt] = c.vf[rd]; }
            else if (rs == 5) { if (rd) c.vf[rd] = c.gpr[rt]; }
            else if (!(rs & 16)) unsupported(c,pc,w);
            else if (fn <= 0x1b && (fn >> 2) < 7) {
                static constexpr ScalarOp kBc[] = {ScalarOp::Add, ScalarOp::Sub, ScalarOp::Madd,
                    ScalarOp::Msub, ScalarOp::Max, ScalarOp::Mini, ScalarOp::Mul};
                vu0::vscalar(c, kBc[fn >> 2], fd, fs, c.vf[ft].u32[fn & 3], dest);
            } else switch (fn) {
            case 0x28: vu0::vadd(c,fd,fs,ft,dest); break;
            case 0x29: vu0::vmadd(c,fd,fs,ft,dest); break;
            case 0x2a: vu0::vmul(c,fd,fs,ft,dest); break;
            case 0x2b: vu0::vmax(c,fd,fs,ft,dest); break;
            case 0x2c: vu0::vsub(c,fd,fs,ft,dest); break;
            case 0x2d: vu0::vmsub(c,fd,fs,ft,dest); break;
            case 0x2f: vu0::vmini(c,fd,fs,ft,dest); break;
            default: unsupported(c,pc,w);
            }
            break;
        }
        case 28:
            if (fn != 0x18) unsupported(c,pc,w);
            mult1(c,rd,rs,rt); break;
        case 25: write_u64(c,rt,a+imm); break;
        case 26: ldl(c,rt,addr); break;
        case 27: ldr(c,rt,addr); break;
        case 30: if (rt) c.gpr[rt]=mem::read128(c,addr); break;
        case 31: mem::write128(c,addr,c.gpr[rt]); break;
        case 32: write_s32(c,rt,int8_t(mem::read8(c,addr))); break;
        case 33: write_s32(c,rt,int16_t(mem::read16(c,addr))); break;
        case 34: lwl(c,rt,addr); break;
        case 35: write_s32(c,rt,mem::read32(c,addr)); break;
        case 36: write_u64(c,rt,mem::read8(c,addr)); break;
        case 37: write_u64(c,rt,mem::read16(c,addr)); break;
        case 38: lwr(c,rt,addr); break;
        case 39: write_u64(c,rt,mem::read32(c,addr)); break;
        case 40: mem::write8(c,addr,b); break;
        case 41: mem::write16(c,addr,b); break;
        case 42: swl(c,rt,addr); break;
        case 43: mem::write32(c,addr,b); break;
        case 44: sdl(c,rt,addr); break;
        case 45: sdr(c,rt,addr); break;
        case 46: swr(c,rt,addr); break;
        case 49: c.fpr[rt]=mem::read32(c,addr); break;
        case 54: if (rt) c.vf[rt]=mem::read128(c,addr); break;
        case 55: write_u64(c,rt,mem::read64(c,addr)); break;
        case 57: mem::write32(c,addr,c.fpr[rt]); break;
        case 62: mem::write128(c,addr,c.vf[rt]); break;
        case 63: mem::write64(c,addr,b); break;
        default: unsupported(c,pc,w);
        }
        if (delay) {
            entry = true;
            if (next == ret) return;
            c.pc = pc - 4;
            if (next < pc) kernel::poll_irqs(c,pc);
        }
        delay = transfer;
        pc = next;
        next = after;
    }
}

RecompFn resolve(CpuContext& c, uint32_t target) {
    if (c.pc == 0x394ef8 && !load_module(c,c.gpr[18].u32[0])) return nullptr;
    if (!lookup(target)) return nullptr;
    c.pc = target;
    return execute;
}
}

void install_overlays() {
    modules.clear();
    fps60_patches.clear();
    opt_patches.clear();
    ps2::resolve_missing = resolve;
}
