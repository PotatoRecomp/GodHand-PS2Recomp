// The 60 FPS fixes of God Hand: Rearmed (GPL-3, https://github.com/Chizuui/God-Hand-Rearmed), ported to this
// runtime. body.inc / hooks.inc / config/fps60.toml come from tools/fps60_port.py; this file supplies what they
// need from Rearmed's runtime (its context accessors, the frame-rate grid of kamite/game/frame_rate.cpp and the
// countdown notes of kamite/game/countdown_notes.cpp) and switches them on with the 60 FPS mode.
#include "fps60.h"

#include "core/diag.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#include "cpu/ee_context.h"
#include "cpu/ops_fpu.h"

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#else
// ARM64 (Android): the handlers only move four floats through these two.
#include <arm_neon.h>
using __m128 = float32x4_t;
inline __m128 _mm_load_ps(const float* p) { return vld1q_f32(p); }
inline void _mm_store_ps(float* p, __m128 v) { vst1q_f32(p, v); }
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_map>

using R5900Context = ps2::CpuContext;
class PS2Runtime;

constexpr uint32_t PS2_RDRAM_SIZE = 0x2000000u;
constexpr uint32_t PS2_RAM_MASK = PS2_RDRAM_SIZE - 1u;

inline uint32_t GPR_U32(const R5900Context* c, int n) { return n ? c->gpr[n].u32[0] : 0u; }
inline int32_t GPR_S32(const R5900Context* c, int n) { return n ? c->gpr[n].s32[0] : 0; }
inline void SET_GPR_S32(R5900Context* c, int n, int32_t v) { if (n) c->gpr[n].s64[0] = v; }
inline void SET_GPR_U32(R5900Context* c, int n, uint32_t v) { SET_GPR_S32(c, n, static_cast<int32_t>(v)); }
inline int32_t FPU_CVT_W_S(float f) { return static_cast<int32_t>(ps2::fpu::cvt_w_s(std::bit_cast<uint32_t>(f))); }
inline float FPU_MUL_S(float a, float b) {
    return std::bit_cast<float>(ps2::fpu::mul_s(std::bit_cast<uint32_t>(a), std::bit_cast<uint32_t>(b)));
}

// Rearmed's ctx->f[n] and ctx->vu0_vf[n] are floats / __m128; ours are bits, so the handlers go through these.
struct FprRef {
    uint32_t& bits;
    operator float() const { return std::bit_cast<float>(bits); }
    FprRef& operator=(float v) { bits = std::bit_cast<uint32_t>(v); return *this; }
    FprRef& operator=(const FprRef& o) { bits = o.bits; return *this; }
    FprRef& operator+=(float v) { return *this = float(*this) + v; }
    FprRef& operator-=(float v) { return *this = float(*this) - v; }
    FprRef& operator*=(float v) { return *this = float(*this) * v; }
};
struct VfRef {
    ps2::R128& r;
    operator __m128() const { return _mm_load_ps(r.f32); }
    VfRef& operator=(__m128 v) { _mm_store_ps(r.f32, v); return *this; }
};
#define FPR(ctx, n) FprRef{(ctx)->fpr[n]}
#define VF(ctx, n) VfRef{(ctx)->vf[n]}

namespace kamite::game {
namespace GameWork {
    constexpr uint32_t address(uint32_t offset) { return 0x7474A0u + offset; }
    constexpr uint32_t kTrg = 0x1A0u, kFrameCount = 0x210u, kVblankDivider = 0x569u, kPlayerObj = 0x5F4u;
}

// kamite/game/frame_rate.cpp: k updates per 30 FPS frame, on a grid laid from the game's frame counter.
namespace rate {
    namespace {
        uint32_t g_k = 1u, g_frame30Base = 0, g_counterBase = 0;
        uint32_t counter(const uint8_t* rdram) {
            uint32_t v;
            std::memcpy(&v, rdram + GameWork::address(GameWork::kFrameCount), 4);
            return v;
        }
        uint32_t gridK() { return g_k > 1u ? g_k : 2u; }
        uint32_t gridStep(uint32_t value) { return (value - g_counterBase) % gridK(); }
        uint32_t g_enemyRateAt = ~0u;
        float g_enemyRate = 0.5f;
        float g_effectSlowRate = 0.5f;
    }
    uint32_t k() { return g_k; }
    void setK(uint32_t updates) { g_k = std::max(updates, 1u); }
    float updates() { return static_cast<float>(g_k); }
    float perUpdate() { return 1.0f / updates(); }
    float root(float f) { return g_k == 1u || f <= 0.0f ? f : g_k == 2u ? std::sqrt(f) : std::pow(f, 1.0f / updates()); }
    float arcTerm() { const float n = updates(); return (n - 1.0f) / (2.0f * n * n); }
    float rateArcTerm(float g, float r) { const float t = r * updates(); return -(g * (t * t) * arcTerm()); }
    int32_t splitPart(int32_t step, uint32_t sub, uint32_t n) {
        if (n < 2u) return step;
        const int64_t a = int64_t(step) * (n - sub), b = int64_t(step) * (n - sub - 1u);
        return static_cast<int32_t>(a / int64_t(n) - b / int64_t(n));
    }
    int32_t splitPart(int32_t step, uint32_t sub) { return splitPart(step, sub, std::max(2u, k())); }
    uint32_t subStepAt(uint32_t value) { return g_k > 1u ? gridStep(value) : 0u; }
    uint32_t subStep(const uint8_t* rdram) { return subStepAt(counter(rdram)); }
    bool oddHalf(const uint8_t* rdram) { return gridStep(counter(rdram)) != 0u; }
    uint32_t frame30(const uint8_t* rdram) { return g_frame30Base + (counter(rdram) - g_counterBase) / gridK(); }
    bool earlierThisFrame(uint32_t at, uint32_t value) { const uint32_t ago = value - at; return ago && ago <= subStepAt(value); }
    bool enemyRateHeld(bool tick, uint32_t counter, float& rate) {
        if (tick || !earlierThisFrame(g_enemyRateAt, counter)) return false;
        rate = g_enemyRate;
        return true;
    }
    void enemyRateTick(bool tick, uint32_t counter, float rate) { if (tick) g_enemyRate = rate, g_enemyRateAt = counter; }
    void setEffectSlowRate(float rate) { g_effectSlowRate = std::min(rate, perUpdate()); }
    void restartGrid(const uint8_t* rdram) { g_frame30Base = g_counterBase = counter(rdram) + 1u; }

    // kamite/game/countdown_notes.cpp: a countdown that reached 1 on the tick is not taken to 0 a second time.
    namespace countdown {
        namespace {
            struct Notes { uint32_t frame = ~0u, count = 0, addr[128] = {}; } g_notes;
            void note(uint32_t addr, uint32_t at) {
                if (g_notes.frame != at) g_notes.frame = at, g_notes.count = 0;
                if (std::find(g_notes.addr, g_notes.addr + g_notes.count, addr) == g_notes.addr + g_notes.count && g_notes.count < 128u)
                    g_notes.addr[g_notes.count++] = addr;
            }
            bool noted(uint32_t addr, uint32_t at) {
                return earlierThisFrame(g_notes.frame, at) && std::find(g_notes.addr, g_notes.addr + g_notes.count, addr) != g_notes.addr + g_notes.count;
            }
        }
        uint32_t load(uint32_t value, uint32_t addr, uint32_t at, bool held, bool doNote) {
            if (!held) {
                if (value == 1u && doNote) note(addr, at);
                return value;
            }
            return value != 0u || noted(addr, at) ? value + 1u : value;
        }
        int32_t guard(int32_t value, int32_t threshold, uint32_t addr, uint32_t at, bool held, bool doNote) {
            if (!held) {
                if (value == threshold && doNote) note(addr, at);
            } else if (value == threshold - 1 && noted(addr, at)) {
                value = threshold;
            }
            return value;
        }
    }
    namespace toggle {
        namespace { struct Notes { uint32_t frame = ~0u, count = 0, addr[16] = {}, value[16] = {}; } g_notes; }
        uint32_t load(uint32_t value, uint32_t addr, uint32_t at, bool held, bool note) {
            if (!held) {
                if (g_notes.frame + k() == at)
                    for (uint32_t i = 0; i < g_notes.count; ++i)
                        if (g_notes.addr[i] == addr) return g_notes.value[i];
                return value;
            }
            if (!note) return 0u;
            if (const uint32_t tick = at - subStepAt(at); g_notes.frame != tick) g_notes.frame = tick, g_notes.count = 0;
            if (std::find(g_notes.addr, g_notes.addr + g_notes.count, addr) == g_notes.addr + g_notes.count && g_notes.count < 16u) {
                g_notes.addr[g_notes.count] = addr;
                g_notes.value[g_notes.count++] = value;
            }
            return 0u;
        }
    }
}
}

namespace kamite {
namespace {
#include "body.inc"

// Restore motion seq/event words hidden by seqFrameStart on sub == 1 when 60 FPS drops to 30
// (cutscene entry, toggle off, or paced() catch-up), so one-shot events are not dropped.
void flushSeqTick(uint8_t* rdram) {
    for (const auto& [obj, t] : g_seqTick) {
        if (!t.hidden || obj < 0x100000u || obj >= PS2_RDRAM_SIZE - 0x500u) continue;
        uint32_t motion = 0;
        std::memcpy(&motion, &ram8(rdram, obj + 0x428u), sizeof(motion));
        if (motion != t.motion) continue;
        SeqWords cur = readSeq(rdram, obj);
        const auto undo = [&](const SeqWords& from, const SeqWords& to, bool keepNewerEvents) {
            const uint16_t d = static_cast<uint16_t>(from.w[0] ^ to.w[0]);
            if ((cur.w[0] & d) == (from.w[0] & d))
                cur.w[0] = static_cast<uint16_t>(cur.w[0] ^ d);
            for (int i = 1; i < 4; ++i)
                if (cur.w[i] == from.w[i] && !(keepNewerEvents && from.w[i] != 0u))
                    cur.w[i] = to.w[i];
            writeSeq(rdram, obj, cur);
        };
        if (t.stepped2)
            undo(t.post2, t.post, true);
        else
            undo(t.pre, t.post, false);
        for (int i = 1; i < 4; ++i)
            if (t.event[i] != 0u && (!t.stepped2 || t.post2.w[i] == 0u))
                cur.w[i] = t.event[i], writeSeq(rdram, obj, cur);
    }
    g_seqTick.clear();
    g_seqPreObj = 0;
}

}

#define FPS60_HOOK(name, ...) \
    EE_MID_HOOK(name) { if (g_fps60) __VA_ARGS__(ctx.rdram, &ctx, nullptr); }
#define FPS60_HOOK_R(name, ...) \
    EE_MID_HOOK_BOOL(name##_r) { if (g_fps60) __VA_ARGS__(ctx.rdram, &ctx, nullptr); return g_fps60; }
// A handler that finds its site by the pc gets one hook per site: our generated code does not keep c.pc.
#define FPS60_HOOK_AT(name, at, ...) \
    EE_MID_HOOK(name##_at_##at) { \
        if (!g_fps60) return; \
        const uint32_t pc = ctx.pc; \
        ctx.pc = at, __VA_ARGS__(ctx.rdram, &ctx, nullptr), ctx.pc = pc; \
    }
#include "hooks.inc"

// tools/fps60_port.py skipped effectFadeRgb (0x002FC7F0, SLUS_215.03) because body.inc has fadeRoot immediately
// above it without a blank line; wire it here alongside hooks.inc so RGB fades at sqrt(dRGB) like alpha.
FPS60_HOOK_R(gh_fps60_effect_fade_rgb, effectFadeRgb)

// Rearmed's conditional patches: the 60 FPS mode runs the patch's word in place of the game's.
EE_MID_HOOK_BOOL(gh_fps60_alt) { return g_fps60; }

struct ModuleRow {
    const char* module;
    uint32_t size, offset, word, alt;
    void (*hook)(ps2::CpuContext&);
    bool (*replace)(ps2::CpuContext&);
};
const ModuleRow kModuleRows[] = {
#include "modules.inc"
};
}

bool gh_fps60_on() { return kamite::g_fps60; }

// A module is known by its size and its words at the patch sites (but the relocated ones).
std::vector<OverlayPatch> gh_fps60_module_patches(const uint8_t* rdram, uint32_t base, uint32_t size) {
    const auto& rows = kamite::kModuleRows;
    for (size_t i = 0, j; i < std::size(rows); i = j) {
        for (j = i; j < std::size(rows) && std::strcmp(rows[j].module, rows[i].module) == 0;) ++j;
        if (rows[i].size != size) continue;
        const bool same = std::all_of(rows + i, rows + j, [&](const kamite::ModuleRow& r) {
            uint32_t w;
            std::memcpy(&w, rdram + base + r.offset, 4);
            return !r.word || w == r.word;
        });
        LOGR("fps60: %s at %08x%s", rows[i].module, base, same ? "" : ": not the build the patches are for, left alone");
        if (!same) continue;
        std::vector<OverlayPatch> out;
        for (size_t k = i; k < j; ++k) out.push_back({base + rows[k].offset, rows[k].alt, rows[k].hook, rows[k].replace});
        return out;
    }
    return {};
}

// The game steps a fixed 1/60 s a frame (1/30 at divider 2) and the host runs one vblank per present, so a host
// that could not keep 60 ran the game in slow motion. Every 30 FPS period (a 60 FPS pair, or one 30 FPS frame)
// the host's time is held against the 33.3 ms of game it ran. While the game is behind by more than half a vblank
// the next period is a single frame on the game's own 30 FPS step that waits one vblank, not two (the divider is
// 1 for the wait, 2 from gh_fps60_step on), so it catches up: the game keeps the wall clock's speed and the host
// shows as many frames as it draws, 30 to 60. A period over 100 ms (a load, a pause) is not caught up.
namespace {
uint8_t g_step = 2; // this frame's step: 1 (60 FPS) or 2 (the game boots at 2)
uint8_t g_want = 2; // requested divider: 1 (60 FPS gameplay) or 2 (cutscene / 30 FPS)
bool g_paced = false;

// MoveEffect writes 0x741DC0 at the end of the frame (0.5 at 60, 1.0 at 30) and effectSlowRate halves it under
// STA_WORLD_SLOW. Scale it on 1 <-> 2 transitions alongside rateChange's enemy rate so the first frame after a
// transition does not run MoveEmitter/MoveEsp at the previous divider's rate.
void syncEffectRate(uint8_t* rdram, uint8_t was, uint8_t now) {
    if (was == now || (was != 1u && was != 2u)) return;
    constexpr uint32_t kEffectRate = 0x741DC0u;
    float erate = 0.0f;
    std::memcpy(&erate, &kamite::ram8(rdram, kEffectRate), sizeof(erate));
    if (!(erate > 0.0f && erate <= 2.0f)) return;
    if (now == 2u) {
        if (erate <= 1.0f) erate *= 2.0f;
    } else {
        erate *= 0.5f;
    }
    std::memcpy(&kamite::ram8(rdram, kEffectRate), &erate, sizeof(erate));
}

uint8_t paced(uint8_t* rdram, uint8_t want) {
    using clock = std::chrono::steady_clock;
    static clock::time_point last;
    static double behind = 0; // ms
    const auto now = clock::now();
    if (want != 1u) return last = now, behind = 0, want; // a cutscene: the game's own 30 FPS wait
    if (kamite::g_fps60 && kamite::game::rate::subStepAt(kamite::gameFrames(rdram) + 1u) != 0u) return 1u; // mid pair
    const double ms = (last.time_since_epoch().count() != 0)
                          ? std::chrono::duration<double, std::milli>(now - last).count()
                          : (2000.0 / 60.0);
    last = now;
    behind = ms < 100.0 ? std::clamp(behind + ms - 2000.0 / 60.0, -16.0, 50.0) : 0.0;
    return behind > 8.0 ? 2u : 1u;
}
}

// Called once a game frame before its wait, with the vblanks per frame it asks for (1: 60 FPS, 2: a cutscene).
void gh_fps60_frame(uint8_t* rdram, uint8_t want) {
    using namespace kamite;
    const uint8_t step = paced(rdram, want);
    rateChange(rdram, g_step, step);
    syncEffectRate(rdram, g_step, step);
    g_step = step, g_want = want, g_paced = true;
    g_fps60 = step == 1u;
    game::rate::setK(g_fps60 ? 2u : 1u);
    if (g_fps60) seqFrameStart(rdram);
    else if (!g_seqTick.empty()) flushSeqTick(rdram);
    ram8(rdram, kFrameDivider) = want; // the wait (0x30adbc): one vblank but in a cutscene
}

bool gh_fps60_setting = false;
bool gh_fps60_wanted() {
    static const bool forced = diag::EnvFlag("PS2_GODHAND_60FPS");
    return forced || gh_fps60_setting;
}

void gh_fps60_off(uint8_t* rdram) {
    if (!g_paced) return;
    gh_fps60_frame(rdram, 2);
    g_want = 2;
    g_paced = false;
}

// 60 FPS off (when frame_skip is Auto) and in-game cutscenes on a host under 60 vblanks a second (a phone):
// the 30 FPS frame waits two vblanks, so the game ran in slow motion. Gameplay and in-game cutscenes keep
// separate pacing states so entering a cutscene never inherits gameplay lag/catch-up bursts ahead of ADX audio.
void gh_fps30_frame(uint8_t* rdram, bool is_event, bool reset) {
    using namespace kamite;
    using clock = std::chrono::steady_clock;
    constexpr double kPeriodMs = 2000.0 / 60.0;
    struct Pace30State {
        clock::time_point last{};
        double behind = 0.0;
        bool catching_up = false;
        uint8_t cooldown = 0;
    };
    static Pace30State gp_state;
    static Pace30State ev_state;
    Pace30State& st = is_event ? ev_state : gp_state;
    if (reset) {
        st = {};
    }
    const double reset_ms = is_event ? 350.0 : 100.0;
    const double max_err = is_event ? 120.0 : 22.0;
    const double max_behind = is_event ? 120.0 : 60.0;
    const double decay = is_event ? 2.0 : 3.0;
    const double enter_ms = is_event ? 20.0 : 24.0;
    const double exit_ms = is_event ? 8.0 : 6.0;
    const auto now = clock::now();
    const double ms = (st.last.time_since_epoch().count() != 0)
                          ? std::chrono::duration<double, std::milli>(now - st.last).count()
                          : kPeriodMs;
    st.last = now;
    if (ms >= reset_ms) {
        st.behind = 0.0;
        st.catching_up = false;
        st.cooldown = 0;
    } else {
        const double err = std::clamp(ms - kPeriodMs, -18.0, max_err);
        if (!st.catching_up && ms <= kPeriodMs + 1.5) {
            st.behind = std::max(0.0, st.behind - decay);
        } else {
            st.behind = std::clamp(st.behind + err, 0.0, max_behind);
        }
        if (!st.catching_up && st.behind >= enter_ms) st.catching_up = true;
        else if (st.catching_up && st.behind <= exit_ms) st.catching_up = false;
    }
    uint8_t wait_div = 2u;
    if (st.cooldown > 0u) {
        --st.cooldown;
    } else if (st.catching_up) {
        wait_div = 1u;
        // Space out catch-up frames with a breathing vblank when the GPU is still fast
        // enough to run ahead of 30 FPS; when a single frame already takes >= 24 ms
        // (e.g. heavy combat/cutscene at 100%), stay on divider 1 instead of wasting an idle vblank.
        if (ms < 24.0) st.cooldown = 1u;
    }
    rateChange(rdram, g_step, 2u);
    syncEffectRate(rdram, g_step, 2u);
    g_step = 2, g_want = 2, g_paced = true, g_fps60 = false;
    game::rate::setK(1u);
    if (!g_seqTick.empty()) flushSeqTick(rdram);
    ram8(rdram, kFrameDivider) = wait_div; // the wait; gh_fps60_step sets the step back to 2
}

// After the wait (0x30aed8, where every wait path joins, before 0x30aee8 sets the frame's step from the divider).
EE_MID_HOOK(gh_fps60_step) {
    if (g_paced) kamite::ram8(ctx.rdram, kamite::kFrameDivider) = g_step;
}

// Normal 30 FPS emit join of sub_003035D0 (0x003038BC, SLUS_215.03; mode=0, intv=0).
// The non-slow branch (0x00303880) jumps here with $v1 == 0 without checking or updating em+0x22C (acc, initialized
// to 1.0 in sub_00302790):
// - 30 -> 60 while floor(t) stays in [delay+1, end]: syncing acc = frac(t) stops a duplicate slow-path emit.
// - 60 -> 30 after an earlier sub-step already emitted (acc reset to 0.0, frac(t) > 0): suppress the duplicate
//   30 FPS emit by clearing $v0 (emit count) before syncing acc = frac(t).
EE_MID_HOOK(gh_fps60_emitter_sync_acc) {
    if (kamite::g_fps60 || ctx.gpr[3].u32[0] != 0u) return;
    const uint32_t em = ctx.gpr[18].u32[0];
    if (em < 0x100000u || em > PS2_RDRAM_SIZE - 0x230u) return;
    float t = 0.0f, acc = 0.0f;
    std::memcpy(&t, ctx.rdram + em + 0x180u, sizeof(t));
    std::memcpy(&acc, ctx.rdram + em + 0x22Cu, sizeof(acc));
    if (!std::isfinite(t) || t < 0.0f) return;
    const float frac = t - std::floor(t);
    if (frac > 1e-3f && std::isfinite(acc) && acc + 1e-3f < frac) {
        SET_GPR_U32(&ctx, 2, 0u);
    }
    std::memcpy(ctx.rdram + em + 0x22Cu, &frac, sizeof(frac));
}

// Radial zoom-blur post-effect sub_002E9D48 (esp07; 0x002EA3E4, SLUS_215.03, right after `jal sub_002EA798`).
// Pass 0 ($s7 == 0) additively samples the previous frame's display buffer (after last frame's esp07), creating
// temporal feedback. At 60 FPS the effect runs twice as many feedback steps per 30 Hz fade step while alpha decays
// by sqrt(dA) per vblank, overexposing additive (blend_id == 1) bursts (demon / roulette ulti effects). Once past
// Frame 0 and inside the EST fade-out window (age_i > fs && age_i >= fs + fh), scale Pass 0's distance falloff ($f0)
// by dA (esp+0x1B4) so 60 FPS temporal accumulation matches 30 FPS without dimming initial impact or hold frames.
EE_MID_HOOK(gh_fps60_esp07_feedback) {
    if (!kamite::g_fps60) return;
    const uint32_t esp = ctx.gpr[20].u32[0];
    if (esp < 0x100000u || esp > PS2_RDRAM_SIZE - 0x300u) return;
    if (ctx.rdram[esp + 583u] != 1u) return;
    const float falloff = std::bit_cast<float>(ctx.fpr[0]);
    if (!std::isfinite(falloff)) return;
    if (ctx.gpr[23].u64[0] != 0ull) {
        // Pass 1+: halve extra additive zoom-blur pass gain at 60 FPS to prevent whiteout.
        ctx.fpr[0] = std::bit_cast<uint32_t>(falloff * 0.50f);
        return;
    }
    float age = 0.0f;
    int16_t age_i = 0;
    std::memcpy(&age, ctx.rdram + esp + 564u, sizeof(age));
    std::memcpy(&age_i, ctx.rdram + esp + 558u, sizeof(age_i));
    if (!std::isfinite(age) || age <= 0.75f || age_i <= 0) return;
    uint32_t est = 0u;
    std::memcpy(&est, ctx.rdram + esp + 272u, sizeof(est));
    if (est < 0x100000u || est > PS2_RDRAM_SIZE - 0x2F0u) return;
    uint32_t fs = 0u, fh = 0u;
    std::memcpy(&fs, ctx.rdram + est + 704u, sizeof(fs));
    std::memcpy(&fh, ctx.rdram + est + 708u, sizeof(fh));
    const uint64_t uage = static_cast<uint64_t>(static_cast<uint32_t>(age_i));
    float scale = 0.42f; // fade-in / hold / dA>=1: tame 60 Hz double-feedback so Demon Spawn / Ulti never whiteouts
    if (uage > fs && uage >= static_cast<uint64_t>(fs) + static_cast<uint64_t>(fh)) {
        float dA = 0.0f;
        std::memcpy(&dA, ctx.rdram + esp + 436u, sizeof(dA));
        if (std::isfinite(dA) && dA > 0.0f && dA < 1.0f) {
            scale = std::min(scale, dA * 0.65f);
        }
    }
    ctx.fpr[0] = std::bit_cast<uint32_t>(falloff * scale);
}

// Scripted waits (cTaskWork::sleep at 0x002D5AA0, `sh a1, 0xE(a0)` at 0x002D5AAC, SLUS_215.03):
// Room scripts and soft events wait via sleep(N) (e.g. r301's lever sleeps 25 + 55 frames before
// the cannon minigame stops the world; without doubling N at 60 FPS the cannon game locks input
// before waitCam finishes). sleep(1) stays 1 frame for wait-until polls except scroll-layer fades
// whose caller is `jal setAlphaScrollLayer (0x2DB318)` 0x18 before $ra followed by `c.cond.s`.
EE_MID_HOOK(gh_fps60_task_sleep) {
    if (!kamite::g_fps60 && !(g_paced && g_want == 1u)) return;
    const uint32_t frames = GPR_U32(&ctx, 5) & 0xFFFFu;
    if (frames >= 2u) {
        const uint32_t scale = std::max(2u, kamite::game::rate::k());
        SET_GPR_U32(&ctx, 5, std::min(frames * scale, 0xFFFFu));
        return;
    }
    if (frames == 1u && kamite::g_fps60 && kamite::motion60(ctx.rdram)) {
        const uint32_t ra = GPR_U32(&ctx, 31);
        if (ra >= 0x100018u && ra <= PS2_RDRAM_SIZE - 4u && (ra & 3u) == 0u) {
            uint32_t before = 0, after = 0;
            std::memcpy(&before, ctx.rdram + ra - 0x18u, 4);
            std::memcpy(&after, ctx.rdram + ra, 4);
            if (before == (0x0C000000u | (0x2DB318u >> 2)) && (after >> 21) == 0x230u && (after & 0x30u) == 0x30u) {
                const uint32_t scale = std::max(2u, kamite::game::rate::k());
                SET_GPR_U32(&ctx, 5, scale - kamite::game::rate::subStep(ctx.rdram));
            }
        }
    }
}
