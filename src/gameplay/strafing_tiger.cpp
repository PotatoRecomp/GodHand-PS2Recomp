// Strafing Tiger animation blending, root delta matching, and clock pacing (SLUS_215.03),
// ported from God Hand: Rearmed's strafing_tiger.cpp (GPL-3) onto our own SDK.
#include "strafing_tiger.h"

#include "mot_sample.h"
#include "strafe_motions.h"

#include "core/log.h"
#include "cpu/ee_abi.h"
#include "elf/iso9660.h"
#include "kernel/runtime.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kPlayerPointer = 0x7474A0u + 0x5F4u;

constexpr uint32_t kMajor = 0x2F4u, kSub = 0x2F5u, kParts = 0x278u, kPartCount = 0x2B4u, kPack = 0x304u;
constexpr uint32_t kMotion = 0x428u, kClock = 0x430u, kDelta = 0x330u, kMotionStep = 0x444u;
constexpr uint32_t kPartRotation = 0x100u, kPartAnchor = 0xD0u;
constexpr uint32_t kBlendLeft = 0x438u, kBlendLen = 0x43Cu, kRootLast = 0x320u;
constexpr uint32_t kCarried = 0x6A0u, kCarrier = 0x644u, kRate = 0x440u;

constexpr float kHalfTurn = 3.14159265f;
constexpr float kQuarterTurn = 1.57079633f;
constexpr float kDegToRad = kHalfTurn / 180.0f;

constexpr float kWalkSideSpeed = 1.74f, kRunSideSpeed = 3.0f, kBackSideSpeed = 1.97f;
constexpr float kBackPedalSpeed = 1.97f, kBackPedalStep = 1.5f;
constexpr float kBackFrom = 112.5f * kDegToRad;
constexpr float kBackEnter = 122.5f * kDegToRad;
constexpr float kBackLeave = 102.5f * kDegToRad;

constexpr float kEaseSeconds = 0.05f;
constexpr float kFlipFrom = 67.5f * kDegToRad;
constexpr int64_t kFlipMs = 250;
constexpr int64_t kStillMs = 250;
constexpr int64_t kLetGoMs = 300;
constexpr float kLetGoSeconds = 0.12f;
constexpr int64_t kStopMs = 200;

constexpr float kTurnRate = 3.0f * kHalfTurn;
constexpr float kRateSeconds = 0.1f;
constexpr float kJumpFrom = 75.0f * kDegToRad;
constexpr float kSnapFrom = 120.0f * kDegToRad;
constexpr float kSpinSeconds = 0.3f;
constexpr float kSpinFrom = 75.0f * kDegToRad;
constexpr float kSpinFull = 120.0f * kDegToRad;
constexpr float kSpinShorter = 0.4f;

// Rearmed tuned defaults (K's picks, Nov 27-29).
constexpr float kRunSpeedShare = 0.48f;
constexpr float kRunPaceShare = 0.88f;
constexpr float kRunBounce = 1.0f;
constexpr float kRunHipsDropCm = 0.0f;
constexpr float kRunArms = 1.0f;
constexpr float kRunTorso = 1.0f;
constexpr float kRunTurnDeg = 45.0f;
constexpr int kRunFlip = 1;
constexpr float kWalkPace = 1.3f;
constexpr float kBackTurnDeg = 40.0f;

using gh_strafe_motions::Side;

struct Loop {
    uint32_t index, frames;
    bool run, back;
    int anchors;
    float from[5], to[5];
    bool carry = false;
};

constexpr Loop kLoops[] = {
    {21u, 57u, false, false, 0, {}, {}, false},
    {25u, 14u, true, false, 0, {}, {}, false},
    {428u, 14u, true, false, 0, {}, {}, false},
    {298u, 19u, true, false, 3, {14.5f, 23.5f, 32.5f}, {10.5f, 17.0f, 23.5f}, true},
    {23u, 43u, false, true, 0, {}, {}, false},
    {210u, 57u, false, false, 0, {}, {}, true},
    {212u, 43u, false, true, 0, {}, {}, true},
};

struct Split {
    float from, enter, leave;
};

float backTurnRad() { return kBackTurnDeg * kDegToRad; }

Split splitFor(bool run) {
    constexpr float kTen = 10.0f * kDegToRad;
    constexpr float kMost = 160.0f * kDegToRad;
    if (!run || backTurnRad() <= 0.0f) return {kBackFrom, kBackEnter, kBackLeave};
    const float from = std::fmin(kBackFrom + backTurnRad(), kMost);
    return {from, from + kTen, from - kTen};
}

// Shared cross-thread state.
std::atomic<bool> g_setting{false};
std::atomic<bool> g_slide{false};
std::atomic<bool> g_sprint{false};
std::atomic<float> g_angle{0.0f};
std::atomic<bool> g_runStick{false};
std::atomic<float> g_offsetYaw{0.0f};
std::atomic<float> g_drawnStick{0.0f};
std::atomic<int64_t> g_drawnMs{-100000};

// Window/pad-filter thread state for backPedal().
bool g_padBack = false, g_padWant = false, g_padHave = false;
float g_padLast = 0.0f;

// EE thread state.
gh_strafe_motions::Set g_set;
bool g_ready = false;
bool g_buildAttempted = false;
float g_pace = 1.0f;
float g_paceApplied = 1.0f;

struct Forward {
    uint32_t motion = 0u;
    float mean[gh_strafe_motions::kTranslated][3] = {};
    float speed = 0.0f;
    gh_mot_sample::Quat legMean[gh_strafe_motions::kBones];
    uint32_t legs = 0u;
} g_forward[3];

float g_theta = 0.0f;
float g_presence = 0.0f;
float g_frontRate[2] = {0.0f, 0.0f};
int g_lastRun = -1;
int64_t g_lastMs = -100000, g_stickMs = -100000;

struct Track {
    bool valid = false;
    uint32_t motion = 0u;
    int side = -1;
    float sigma = 0.0f;
} g_track;

struct Held {
    bool valid = false;
    int64_t ms = -100000;
    float euler[gh_strafe_motions::kBones][3] = {};
    float tr[gh_strafe_motions::kTranslated][3] = {};
} g_held, g_switched, g_heldPrev, g_switchedPrev;

int64_t g_switchMs = -100000;

struct Inert {
    float sign = 1.0f, x0 = 0.0f, v0 = 0.0f, a0 = 0.0f, a = 0.0f, b = 0.0f, c = 0.0f, t1 = 0.0f;
    void init(float x, float v, float most) {
        sign = x < 0.0f ? -1.0f : 1.0f;
        x0 = std::fabs(x);
        v0 = std::fmin(v * sign, 0.0f);
        t1 = v0 < 0.0f ? std::fmin(most, -5.0f * x0 / v0) : most;
        if (!(t1 > 1e-4f) || !(x0 > 1e-7f)) {
            t1 = 0.0f;
            return;
        }
        const float t2 = t1 * t1, t3 = t2 * t1, t4 = t3 * t1, t5 = t4 * t1;
        a0 = std::fmax((-8.0f * v0 * t1 - 20.0f * x0) / t2, 0.0f);
        a = -(a0 * t2 + 6.0f * v0 * t1 + 12.0f * x0) / (2.0f * t5);
        b = (3.0f * a0 * t2 + 16.0f * v0 * t1 + 30.0f * x0) / t4;
        c = -(3.0f * a0 * t2 + 12.0f * v0 * t1 + 20.0f * x0) / t3;
    }
    float at(float t) const {
        if (!(t < t1)) return 0.0f;
        return sign * ((((a * t + b) * t + c) * t + 0.5f * a0) * t * t + v0 * t + x0);
    }
};

struct Offset {
    bool set = false;
    float axis[gh_strafe_motions::kBones][3] = {};
    Inert rot[gh_strafe_motions::kBones];
    float dir[gh_strafe_motions::kTranslated][3] = {};
    Inert tr[gh_strafe_motions::kTranslated];
} g_offset;

int64_t g_flipMs = -100000;

struct LastMove {
    const Loop* loop = nullptr;
    const gh_strafe_motions::Motion* side = nullptr;
    float clock = 0.0f;
    int64_t ms = -100000;
} g_lastMove;

float g_chase = 0.0f, g_lastStick = 0.0f, g_stickRate = 0.0f, g_rateStick = 0.0f;
float g_spinTurn = 0.0f;
int64_t g_rateMs = -100000;
const gh_strafe_motions::Motion* g_drawnSide = nullptr;

struct Ours {
    bool valid = false;
    float base[3] = {};
    float wrote[3] = {};
};
Ours g_oursRot[gh_strafe_motions::kBones], g_oursTr[gh_strafe_motions::kTranslated];
float g_beforeRot[gh_strafe_motions::kBones][3] = {}, g_beforeTr[gh_strafe_motions::kTranslated][3] = {};
bool g_beforeValid = false;

struct CarryPose {
    bool valid = false;
    gh_mot_sample::Quat hips, spine, chest;
    float at[3] = {};
};
float g_carryShift[3] = {};

struct CarryClock {
    uint32_t object = 0u, frames = 0u;
    float clock = 0.0f, step = 0.0f;
} g_carryClock;

uint32_t rd32(const uint8_t* rdram, uint32_t a) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (a & kRamMask), sizeof(v));
    return v;
}
float rdF(const uint8_t* rdram, uint32_t a) {
    float v = 0.0f;
    std::memcpy(&v, rdram + (a & kRamMask), sizeof(v));
    return v;
}
void wrF(uint8_t* rdram, uint32_t a, float v) { std::memcpy(rdram + (a & kRamMask), &v, sizeof(v)); }
bool inRam(uint32_t a, uint32_t size = 4u) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a + size <= kRamSize;
}
int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
float wrapTo(float t, float span) { return t - std::floor(t / span) * span; }
float wrapAngle(float a) { return a - 2.0f * kHalfTurn * std::round(a / (2.0f * kHalfTurn)); }
bool armBone(int b) { return b >= 5 && b <= 16; }
bool carryUpper(int i) { return (i >= 1 && i <= 16) || i == 26; }
bool across(float from, float to) {
    return std::fabs(from) > kFlipFrom && std::fabs(to) > kFlipFrom && (from >= 0.0f) != (to >= 0.0f);
}
float smooth01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

bool isPlayer(const uint8_t* rdram, uint32_t obj) {
    return g_setting.load(std::memory_order_relaxed) && inRam(obj, 0x600u) &&
           (obj & kRamMask) == (rd32(rdram, kPlayerPointer) & kRamMask);
}

bool moving(const uint8_t* rdram, uint32_t obj) {
    if (!isPlayer(rdram, obj)) return false;
    if (!g_slide.load(std::memory_order_relaxed) && nowMs() - g_stickMs >= kLetGoMs) return false;
    const uint8_t major = rdram[(obj + kMajor) & kRamMask];
    const uint8_t sub = rdram[(obj + kSub) & kRamMask];
    return major == 0u && sub >= 1u && sub <= 3u;
}

const Loop* playing(const uint8_t* rdram, uint32_t obj, uint32_t& motion) {
    motion = rd32(rdram, obj + kMotion) & kRamMask;
    const uint32_t pack = rd32(rdram, obj + kPack) & kRamMask;
    if (!inRam(motion, 8u) || !inRam(pack, 8u) || !gh_mot_sample::valid(rdram + motion, kRamSize - motion))
        return nullptr;
    const uint32_t count = rd32(rdram, pack);
    for (const Loop& loop : kLoops) {
        if (loop.index < count && ((pack + rd32(rdram, pack + 4u + 4u * loop.index)) & kRamMask) == motion &&
            gh_mot_sample::frames(rdram + motion) == loop.frames) {
            return &loop;
        }
    }
    return nullptr;
}

const Forward& forward(const uint8_t* rdram, uint32_t motion, int slot) {
    Forward& f = g_forward[slot];
    if (f.motion == motion) return f;
    const uint8_t* mot = rdram + motion;
    const size_t size = kRamSize - motion;
    const uint32_t span = gh_mot_sample::frames(mot) - 1u;
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
        for (uint32_t c = 0; c < 3u; ++c) {
            float sum = 0.0f;
            for (uint32_t t = 0; t < span; ++t) {
                float v = 0.0f;
                gh_mot_sample::sample(mot, size, gh_strafe_motions::kTranslatedBones[j], c, static_cast<float>(t), v);
                sum += v;
            }
            f.mean[j][c] = span > 0u ? sum / static_cast<float>(span) : 0.0f;
        }
    }
    float z0 = 0.0f, z1 = 0.0f;
    gh_mot_sample::sample(mot, size, 255u, 2u, 0.0f, z0);
    gh_mot_sample::sample(mot, size, 255u, 2u, static_cast<float>(span), z1);
    f.speed = span > 0u ? std::fabs(z1 - z0) * 30.0f / static_cast<float>(span) : 0.0f;
    f.legs = 0u;
    for (int b : {0, 17, 18, 19, 20, 21, 22, 23, 24, 25}) {
        gh_mot_sample::Quat q0, sum{0.0f, 0.0f, 0.0f, 0.0f};
        bool keyed = false;
        for (uint32_t c = 0; c < 3u; ++c) {
            float v = 0.0f;
            keyed = keyed || gh_mot_sample::sample(mot, size, static_cast<uint32_t>(b), 3u + c, 0.0f, v);
        }
        for (uint32_t t = 0; t < span && keyed; ++t) {
            float e[3];
            for (uint32_t c = 0; c < 3u; ++c)
                if (!gh_mot_sample::sample(mot, size, static_cast<uint32_t>(b), 3u + c, static_cast<float>(t), e[c]))
                    e[c] = 0.0f;
            const gh_mot_sample::Quat q = gh_mot_sample::eulerQuat(e);
            if (t == 0u) q0 = q;
            const float sgn = q.w * q0.w + q.x * q0.x + q.y * q0.y + q.z * q0.z < 0.0f ? -1.0f : 1.0f;
            sum.w += sgn * q.w;
            sum.x += sgn * q.x;
            sum.y += sgn * q.y;
            sum.z += sgn * q.z;
        }
        const float n = std::sqrt(sum.w * sum.w + sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
        if (keyed && span > 0u && n > 0.0f) {
            f.legMean[b] = {sum.w / n, sum.x / n, sum.y / n, sum.z / n};
            f.legs |= 1u << b;
        }
    }
    f.motion = motion;
    return f;
}

float gridClock(const Loop& loop, float t, float grid) {
    if (loop.anchors == 0) return wrapTo(t, grid);
    const float span = loop.from[loop.anchors - 1] - loop.from[0];
    const float tt = wrapTo(t - loop.from[0], span) + loop.from[0];
    int k = 0;
    while (k + 2 < loop.anchors && loop.from[k + 1] <= tt) ++k;
    const float u = (tt - loop.from[k]) / (loop.from[k + 1] - loop.from[k]);
    return wrapTo(loop.to[k] + u * (loop.to[k + 1] - loop.to[k]), grid);
}

float touchPhase(const gh_strafe_motions::Motion& m, float t) {
    const std::vector<float>& r = m.touch;
    if (r.size() < 3u) return 0.0f;
    const float x = wrapTo(t - r.front(), r.back() - r.front()) + r.front();
    size_t k = 0;
    while (k + 2 < r.size() && r[k + 1] <= x) ++k;
    return static_cast<float>(k) + (x - r[k]) / (r[k + 1] - r[k]);
}

float touchFrame(const gh_strafe_motions::Motion& m, float p) {
    const std::vector<float>& r = m.touch;
    if (r.size() < 3u) return 0.0f;
    p = wrapTo(p, static_cast<float>(r.size() - 1u));
    const size_t k = std::min(static_cast<size_t>(p), r.size() - 2u);
    return wrapTo(r[k] + (p - static_cast<float>(k)) * (r[k + 1] - r[k]), static_cast<float>(m.span));
}

float loopClock(const Loop& loop, float sigma) {
    const float span = static_cast<float>(loop.frames - 1u);
    if (loop.anchors == 0) return wrapTo(sigma, span);
    const float a = loop.to[0], z = loop.to[loop.anchors - 1];
    const float x = wrapTo(sigma - a, z - a) + a;
    int k = 0;
    while (k + 2 < loop.anchors && loop.to[k + 1] <= x) ++k;
    const float u = (x - loop.to[k]) / (loop.to[k + 1] - loop.to[k]);
    return wrapTo(loop.from[k] + u * (loop.from[k + 1] - loop.from[k]), span);
}

float stepsPerClock(const Loop& loop, const gh_strafe_motions::Motion& m) {
    const std::vector<float>& r = m.touch;
    if (r.size() < 3u || !(r.back() - r.front() > 1e-3f)) return 0.0f;
    const float grid = loop.anchors ? (loop.to[loop.anchors - 1] - loop.to[0]) / (loop.from[loop.anchors - 1] - loop.from[0]) : 1.0f;
    return static_cast<float>(r.size() - 1u) / (r.back() - r.front()) * grid;
}

const gh_strafe_motions::Motion& sideFor(const Loop& loop, int side) {
    if (!loop.back && loop.run && g_set.sideRunBuilt)
        return g_set.sideRun[kRunFlip ? 1 : 0][side];
    const int a = ((g_set.walksBuilt >> gh_strafe_motions::Cell7) & 1u) ? gh_strafe_motions::Cell7 : gh_strafe_motions::Cell16;
    return (loop.back ? g_set.backs : loop.run ? g_set.runs : g_set.walks)[a][side];
}

float backDiagonal(float a, bool run) {
    const float d = a * 180.0f / kHalfTurn;
    if (run) {
        const float lo = std::fmax(105.0f, 90.0f + kBackTurnDeg);
        return 1.0f + 0.1f * std::fmin(smooth01((d - lo) / 15.0f), std::clamp((160.0f - d) / 25.0f, 0.0f, 1.0f));
    }
    return 1.0f + 0.28f * std::fmin(smooth01((d - 90.0f) / 13.0f), std::clamp((150.0f - d) / 30.0f, 0.0f, 1.0f));
}

struct Blend {
    const Loop* loop = nullptr;
    uint32_t motion = 0u;
    int side = 0;
    bool left = true;
    const gh_strafe_motions::Motion* sideMotion = nullptr;
    const gh_strafe_motions::Motion* walkA[2] = {};
    float armLeft = 1.0f;
    bool run = false, front = true;
    float ws = 0.0f, u = 0.0f;
    float his = 1.0f, sd = 0.0f;
    float presence = 1.0f;
    float stride = 1.0f, grid = 0.0f;
    float hisSpeed = 0.0f, sideSpeed = 0.0f;
    float pace = 1.0f;
    float spin = 0.0f;
    float shorter = 1.0f;
    const gh_strafe_motions::Motion* guard[2] = {};
    bool sideRun = false;
    float phi = 0.0f;
    float psi = 0.0f;
    float mix = 1.0f, cross = 1.0f;
    const gh_strafe_motions::Motion* sides[2] = {};
    const Forward* fwd = nullptr;
};

bool blendFor(const uint8_t* rdram, uint32_t obj, Blend& b) {
    if (!g_ready || !moving(rdram, obj) || !(b.loop = playing(rdram, obj, b.motion))) return false;
    const bool stick = g_slide.load(std::memory_order_relaxed);
    const bool sprint = g_sprint.load(std::memory_order_relaxed);
    const float angle = g_angle.load(std::memory_order_relaxed);
    const int64_t now = nowMs();
    const float dt = static_cast<float>(now - g_lastMs) / 1000.0f;
    if (now - g_lastMs > kStillMs) {
        g_theta = stick && !sprint ? angle : 0.0f;
        g_presence = stick ? 1.0f : 0.0f;
        g_track.valid = false;
        g_flipMs = -100000;
        g_chase = wrapAngle(angle - g_theta);
        g_lastStick = g_rateStick = angle;
        g_stickRate = 0.0f;
        g_rateMs = now;
        g_spinTurn = 0.0f;
    } else {
        g_spinTurn *= std::exp(-std::fmax(dt, 0.0f) / kSpinSeconds);
        if (stick) {
            const float rdt = static_cast<float>(now - g_rateMs) / 1000.0f;
            if (rdt >= 0.008f) {
                const float rs = wrapAngle(angle - g_rateStick);
                g_stickRate = std::fabs(rs) > kJumpFrom || rdt > 0.1f
                                  ? 0.0f
                                  : g_stickRate + (rs / rdt - g_stickRate) * (1.0f - std::exp(-rdt / kRateSeconds));
                g_rateStick = angle;
                g_rateMs = now;
            }
            const float step = wrapAngle(angle - g_lastStick), to = wrapAngle(angle - g_theta);
            if (std::fabs(step) <= kJumpFrom) {
                g_chase += step;
                g_chase = to + 2.0f * kHalfTurn * std::round((g_chase - to) / (2.0f * kHalfTurn));
                if (std::fabs(g_chase) > 2.0f * kHalfTurn) g_chase -= std::copysign(2.0f * kHalfTurn, g_chase);
                if (std::fabs(g_chase) > kHalfTurn && std::fabs(g_stickRate) < 0.25f * kTurnRate) g_chase = to;
            } else if (!b.loop->back && across(g_theta, angle)) {
                const float x = std::fmin(static_cast<float>(now - g_flipMs) / static_cast<float>(kFlipMs), 1.0f);
                g_theta = -g_theta;
                g_flipMs = now - static_cast<int64_t>(std::lround((1.0f - x) * static_cast<float>(kFlipMs)));
                g_chase = wrapAngle(angle - g_theta);
            } else if (std::fabs(step) > kSnapFrom) {
                g_theta = angle;
                g_chase = 0.0f;
            } else {
                g_chase = to;
            }
            g_lastStick = angle;
            const float most = kTurnRate * std::fmax(dt, 0.0f);
            const float move = std::clamp(g_chase * (1.0f - std::exp(-std::fmax(dt, 0.0f) / kEaseSeconds)), -most, most);
            g_theta = wrapAngle(g_theta + move);
            g_chase -= move;
            g_spinTurn += move;
        }
        g_presence += ((stick ? 1.0f : 0.0f) - g_presence) * (1.0f - std::exp(-std::fmax(dt, 0.0f) / kLetGoSeconds));
    }

    if (sprint) {
        const float most = kRunTurnDeg * kDegToRad;
        g_theta = std::clamp(g_theta, -most, most);
        g_chase = wrapAngle(angle - g_theta);
        g_flipMs = -100000;
        g_spinTurn = 0.0f;
    } else if (stick) {
        g_drawnStick.store(wrapAngle(g_offsetYaw.load(std::memory_order_relaxed) - g_theta), std::memory_order_relaxed);
        g_drawnMs.store(now, std::memory_order_relaxed);
    }
    g_lastMs = now;
    if (stick) g_stickMs = now;
    if (b.loop->back) g_flipMs = -100000;

    {
        const float x = std::clamp(static_cast<float>(now - g_flipMs) / static_cast<float>(kFlipMs), 0.0f, 1.0f);
        b.mix = x * x * (3.0f - 2.0f * x);
        b.cross = 2.0f * b.mix - 1.0f;
    }

    const float a = std::fabs(g_theta);
    const bool left = g_theta >= 0.0f;
    b.run = b.loop->run;
    b.front = !b.loop->back;
    b.side = b.run ? (left ? Side::RunLeft : Side::RunRight) : (left ? Side::WalkLeft : Side::WalkRight);
    b.left = left;

    {
        const int cell = ((g_set.walksBuilt >> gh_strafe_motions::Cell7) & 1u) ? gh_strafe_motions::Cell7 : gh_strafe_motions::Cell16;
        const auto& grid = !b.front ? g_set.backs : b.run ? g_set.runs : g_set.walks;
        for (int k = 0; k < 2; ++k) b.walkA[k] = &grid[cell][k];
        b.sideMotion = b.walkA[left ? 0 : 1];
        b.sides[0] = b.walkA[0];
        b.sides[1] = b.walkA[1];
        b.side += 16 * cell + (b.front ? 0 : 256);
    }

    b.sideRun = b.front && b.run && g_set.sideRunBuilt;
    if (b.sideRun) {
        const int f = kRunFlip ? 1 : 0;
        b.sides[0] = &g_set.sideRun[f][0];
        b.sides[1] = &g_set.sideRun[f][1];
        b.sideMotion = b.sides[left ? 0 : 1];
        b.side += 1024 + (kRunFlip ? 2048 : 0);
    }

    b.armLeft = left ? 1.0f : 0.0f;
    b.ws = b.front ? std::fmin(a / kQuarterTurn, 1.0f) : 1.0f;
    if (b.front && b.run) {
        const float turnMax = kRunTurnDeg * kDegToRad;
        b.phi = std::fmin(a, turnMax) * (left ? 1.0f : -1.0f);
        b.ws = std::clamp((a - turnMax) / (kQuarterTurn - turnMax), 0.0f, 1.0f);
    }
    const Split split = splitFor(b.front ? b.run : g_runStick.load(std::memory_order_relaxed));
    if (b.front && b.run)
        b.psi = std::fmin(std::fmax(a - kQuarterTurn, 0.0f), backTurnRad()) * (left ? 1.0f : -1.0f);
    b.u = b.front ? 0.0f : std::clamp((a - split.from) / (kHalfTurn - split.from), 0.0f, 1.0f);
    b.presence = g_presence;
    b.spin = smooth01((std::fabs(g_spinTurn) - kSpinFrom) / (kSpinFull - kSpinFrom));
    {
        const int a7 = ((g_set.walksBuilt >> gh_strafe_motions::Cell7) & 1u) ? gh_strafe_motions::Cell7 : gh_strafe_motions::Cell16;
        b.guard[0] = &g_set.walks[a7][0];
        b.guard[1] = &g_set.walks[a7][1];
    }

    b.fwd = &forward(rdram, b.motion, b.front ? (b.run ? 1 : 0) : 2);
    b.hisSpeed = b.fwd->speed;
    b.sideSpeed = !b.front ? kBackSideSpeed : b.run ? kRunSideSpeed : kWalkSideSpeed;
    if (b.sideRun) b.sideSpeed = std::fabs(b.sideMotion->travel) * 30.0f / static_cast<float>(b.sideMotion->span);
    if (!(b.hisSpeed > 0.1f) || !(b.sideSpeed > 0.01f)) return false;

    const float step = std::fabs(rdF(rdram, obj + kMotionStep)) / g_paceApplied;
    const float shorter = backDiagonal(a, b.front ? b.run : g_runStick.load(std::memory_order_relaxed)) /
                          (1.0f - kSpinShorter * b.spin);
    b.shorter = shorter;
    float m = 0.0f;
    if (!b.front) {
        const float own = stepsPerClock(*b.loop, *b.sideMotion) * step;
        const float to = g_frontRate[g_runStick.load(std::memory_order_relaxed) ? 1 : 0];
        if (own > 1e-6f && to > 1e-6f) {
            const float w = std::clamp((kHalfTurn - a) / (kHalfTurn - split.from), 0.0f, 1.0f);
            b.pace = 1.0f + (std::clamp(to / own, 0.5f, 3.0f) - 1.0f) * w;
        }
        b.pace *= shorter;
        m = (b.sideSpeed + (b.hisSpeed - b.sideSpeed) * b.u) / b.pace;
    } else {
        float r90 = b.sideSpeed / b.hisSpeed;
        if (!b.run) b.pace = 1.0f + (kWalkPace - 1.0f) * b.ws;
        if (b.run) {
            r90 = kRunSpeedShare;
            b.pace = 1.0f + (kRunPaceShare - 1.0f) * b.ws;
        }
        const float back = step > 0.01f ? kBackPedalSpeed * kBackPedalStep / (b.hisSpeed * step) : r90;
        const float rampFrom = split.leave == kBackLeave ? kQuarterTurn : split.leave - (kBackLeave - kQuarterTurn);
        const float r = a <= kQuarterTurn
                            ? 1.0f + (r90 - 1.0f) * b.ws
                            : r90 + (back - r90) * std::clamp((a - rampFrom) / (split.leave - rampFrom), 0.0f, 1.0f);
        g_frontRate[b.run ? 1 : 0] = stepsPerClock(*b.loop, *b.sideMotion) * step * b.pace;
        b.pace *= shorter;
        m = r * b.hisSpeed / b.pace;
    }

    const float vx = m * std::sin(a), vz = m * std::cos(a), turn = std::fabs(b.phi);
    const float along = b.front ? vz / std::cos(turn) : -vz;
    b.his = along / b.hisSpeed;
    b.sd = (vx - (b.front ? along * std::sin(turn) : 0.0f)) / b.sideSpeed;
    if (b.front && std::fabs(b.psi) > 1e-6f) {
        const float p = std::fabs(b.psi), d = std::cos(turn - p);
        b.his = (vx * std::sin(p) + vz * std::cos(p)) / d / b.hisSpeed;
        b.sd = (std::cos(turn) * vx - std::sin(turn) * vz) / d / b.sideSpeed;
    }
    b.grid = static_cast<float>(b.sideMotion->span);
    b.stride = static_cast<float>(b.loop->frames - 1u) / b.grid;
    return true;
}

void writePart(uint8_t* rdram, uint32_t part, const float e[3], const gh_mot_sample::Quat& q) {
    float rc[3][3], ec[3];
    gh_mot_sample::quatMatrix(q, rc);
    if (gh_mot_sample::eulerNear(rc, e, ec)) std::memcpy(rdram + part + kPartRotation, ec, 12);
}

bool partsOf(const uint8_t* rdram, uint32_t obj, uint32_t part[gh_strafe_motions::kBones],
             uint32_t anchor[gh_strafe_motions::kTranslated]) {
    const uint32_t parts = rd32(rdram, obj + kParts) & kRamMask;
    if (rdram[(obj + kPartCount) & kRamMask] < gh_strafe_motions::kBones || !inRam(parts, 4u * gh_strafe_motions::kBones))
        return false;
    for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
        part[i] = rd32(rdram, parts + 4u * static_cast<uint32_t>(i)) & kRamMask;
        if (!inRam(part[i], 0x10Cu)) return false;
    }
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
        anchor[j] = rd32(rdram, part[gh_strafe_motions::kTranslatedBones[j]] + kPartAnchor) & kRamMask;
        if (!inRam(anchor[j], 12u)) return false;
    }
    return true;
}

void stopFade(uint8_t* rdram, uint32_t obj) {
    const int64_t since = nowMs() - g_held.ms;
    if (!g_held.valid || since >= kStopMs || rdram[(obj + kMajor) & kRamMask] != 0u ||
        (rdram[(obj + kSub) & kRamMask] != 0u && rdram[(obj + kSub) & kRamMask] != 10u))
        return;
    uint32_t part[gh_strafe_motions::kBones], anchor[gh_strafe_motions::kTranslated];
    if (!partsOf(rdram, obj, part, anchor)) return;
    const float x = 1.0f - static_cast<float>(since) / static_cast<float>(kStopMs);
    const float f = x * x * (3.0f - 2.0f * x);
    for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
        float e[3];
        std::memcpy(e, rdram + part[i] + kPartRotation, 12);
        if (std::isfinite(e[0]) && std::isfinite(e[1]) && std::isfinite(e[2]))
            writePart(rdram, part[i], e,
                      gh_mot_sample::slerp(gh_mot_sample::eulerQuat(e), gh_mot_sample::eulerQuat(g_held.euler[i]), f));
    }
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
        float v[3];
        std::memcpy(v, rdram + anchor[j], 12);
        for (int c = 0; c < 3; ++c) v[c] += (g_held.tr[j][c] - v[c]) * f;
        std::memcpy(rdram + anchor[j], v, 12);
    }
}

void restoreOurs(uint8_t* rdram, uint32_t obj) {
    uint32_t part[gh_strafe_motions::kBones], anchor[gh_strafe_motions::kTranslated];
    g_beforeValid = partsOf(rdram, obj, part, anchor);
    if (!g_beforeValid) return;
    auto put = [&](Ours& o, uint32_t at, float before[3]) {
        if (o.valid && std::memcmp(rdram + at, o.wrote, 12) == 0) std::memcpy(rdram + at, o.base, 12);
        o.valid = false;
        std::memcpy(before, rdram + at, 12);
    };
    for (int i = 0; i < gh_strafe_motions::kBones; ++i) put(g_oursRot[i], part[i] + kPartRotation, g_beforeRot[i]);
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) put(g_oursTr[j], anchor[j], g_beforeTr[j]);
}

void noteOurs(uint8_t* rdram, uint32_t obj) {
    uint32_t part[gh_strafe_motions::kBones], anchor[gh_strafe_motions::kTranslated];
    if (!g_beforeValid || !partsOf(rdram, obj, part, anchor)) return;
    g_beforeValid = false;
    auto note = [&](Ours& o, uint32_t at, const float before[3]) {
        if (std::memcmp(rdram + at, before, 12) == 0) return;
        o.valid = true;
        std::memcpy(o.base, before, 12);
        std::memcpy(o.wrote, rdram + at, 12);
    };
    for (int i = 0; i < gh_strafe_motions::kBones; ++i) note(g_oursRot[i], part[i] + kPartRotation, g_beforeRot[i]);
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) note(g_oursTr[j], anchor[j], g_beforeTr[j]);
}

void keepCarry(uint8_t* rdram, const uint32_t part[], const CarryPose& game) {
    float e0[3], e1[3], e2[3];
    std::memcpy(e0, rdram + part[0] + kPartRotation, 12);
    std::memcpy(e1, rdram + part[1] + kPartRotation, 12);
    std::memcpy(e2, rdram + part[2] + kPartRotation, 12);
    for (float v : {e0[0], e0[1], e0[2], e1[0], e1[1], e1[2], e2[0], e2[1], e2[2]})
        if (!std::isfinite(v)) return;
    const gh_mot_sample::Quat h = gh_mot_sample::eulerQuat(e0);
    const gh_mot_sample::Quat hInv{h.w, -h.x, -h.y, -h.z};
    writePart(rdram, part[1], e1, gh_mot_sample::mul(gh_mot_sample::mul(hInv, game.hips), game.spine));
    writePart(rdram, part[2], e2, game.chest);
    std::memcpy(g_held.euler[1], rdram + part[1] + kPartRotation, 12);
    std::memcpy(g_held.euler[2], rdram + part[2] + kPartRotation, 12);
}

void poseGene(ps2::CpuContext& ctx, void (*inner)(ps2::CpuContext&), uint32_t obj) {
    uint8_t* rdram = ctx.rdram;
    g_carryShift[0] = g_carryShift[1] = g_carryShift[2] = 0.0f;
    Blend b;
    if (!blendFor(rdram, obj, b)) {
        g_pace = 1.0f;
        g_drawnSide = nullptr;
        inner(ctx);
        restoreOurs(rdram, obj);
        if (g_ready && !g_sprint.load(std::memory_order_relaxed)) stopFade(rdram, obj);
        return;
    }
    g_pace = b.pace;
    g_drawnSide = b.sideMotion;
    const float t = rdF(rdram, obj + kClock);
    const int64_t now = nowMs();
    const int state = b.front ? static_cast<int>(b.run) : 2;
    if (g_lastRun >= 0 && g_lastRun != state && g_held.valid && now - g_held.ms < kStillMs) {
        g_switched = g_held;
        g_switchedPrev = g_heldPrev;
        g_switchMs = g_held.ms;
        g_offset.set = false;
    }
    g_lastRun = state;
    if (g_held.valid && now - g_held.ms >= 8) g_heldPrev = g_held;

    inner(ctx);
    restoreOurs(rdram, obj);

    if (b.presence < 1e-3f ||
        (b.front && b.ws < 1e-3f && std::fabs(b.phi) < 1e-4f && std::fabs(b.his - 1.0f) < 1e-3f) ||
        (!b.front && b.u >= 1.0f && std::fabs(b.his - 1.0f) < 1e-3f && std::fabs(b.phi) < 1e-4f)) {
        g_held.valid = false;
        return;
    }

    uint32_t part[gh_strafe_motions::kBones], anchor[gh_strafe_motions::kTranslated];
    if (!partsOf(rdram, obj, part, anchor)) return;

    CarryPose carry;
    if (b.loop->carry) {
        float e[3][3];
        for (int i = 0; i < 3; ++i) std::memcpy(e[i], rdram + part[i] + kPartRotation, 12);
        std::memcpy(carry.at, rdram + anchor[0], 12);
        carry.valid = true;
        for (const float* v : {static_cast<const float*>(e[0]), static_cast<const float*>(e[1]),
                               static_cast<const float*>(e[2]), static_cast<const float*>(carry.at)})
            carry.valid = carry.valid && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
        carry.hips = gh_mot_sample::eulerQuat(e[0]);
        carry.spine = gh_mot_sample::eulerQuat(e[1]);
        carry.chest = gh_mot_sample::eulerQuat(e[2]);
    }

    const float phi = b.phi * b.cross * b.presence;
    float mh[gh_strafe_motions::kTranslated][3];
    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) std::memcpy(mh[j], b.fwd->mean[j], 12);
    if (std::fabs(phi) > 1e-4f) {
        const float c = std::cos(phi), sn = std::sin(phi);
        const gh_mot_sample::Quat turn{std::cos(0.5f * phi), 0.0f, std::sin(0.5f * phi), 0.0f};
        const gh_mot_sample::Quat back{std::cos(0.25f * phi), 0.0f, -std::sin(0.25f * phi), 0.0f};
        auto inv = [](const gh_mot_sample::Quat& q) { return gh_mot_sample::Quat{q.w, -q.x, -q.y, -q.z}; };
        auto get = [&](int i, float e[3]) {
            std::memcpy(e, rdram + part[i] + kPartRotation, 12);
            return std::isfinite(e[0]) && std::isfinite(e[1]) && std::isfinite(e[2]);
        };
        float e0[3], e1[3], e2[3];
        if (get(0, e0) && get(1, e1) && get(2, e2)) {
            const gh_mot_sample::Quat w0 = gh_mot_sample::mul(turn, gh_mot_sample::eulerQuat(e0));
            const gh_mot_sample::Quat w1 = gh_mot_sample::mul(back, gh_mot_sample::mul(w0, gh_mot_sample::eulerQuat(e1)));
            const gh_mot_sample::Quat w2 = gh_mot_sample::mul(back, gh_mot_sample::mul(w1, gh_mot_sample::eulerQuat(e2)));
            writePart(rdram, part[0], e0, w0);
            writePart(rdram, part[1], e1, gh_mot_sample::mul(inv(w0), w1));
            writePart(rdram, part[2], e2, gh_mot_sample::mul(inv(w1), w2));
        }
        for (int i : {20, 24}) {
            float e[3];
            if (get(i, e)) writePart(rdram, part[i], e, gh_mot_sample::mul(turn, gh_mot_sample::eulerQuat(e)));
        }
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
            float v[3];
            std::memcpy(v, rdram + anchor[j], 12);
            const float x = v[0], z = v[2], mx = mh[j][0], mz = mh[j][2];
            v[0] = x * c + z * sn;
            v[2] = -x * sn + z * c;
            mh[j][0] = mx * c + mz * sn;
            mh[j][2] = -mx * sn + mz * c;
            std::memcpy(rdram + anchor[j], v, 12);
        }
    }

    const float sigma = gridClock(*b.loop, t, b.grid);
    const int own = b.left ? 0 : 1;
    const bool crossing = b.front && b.mix < 1.0f;
    uint32_t sideMask = 0u;
    gh_strafe_motions::Pose side, walkA[2];
    float ms[gh_strafe_motions::kTranslated][3];
    for (int k = 0; k < 2; ++k)
        if (k == own || !b.front || crossing) gh_strafe_motions::sample(*b.walkA[k], sigma, b.stride, walkA[k]);

    auto sidePose = [&](int k, gh_strafe_motions::Pose& out, float mo[][3], uint32_t& mask) {
        mask = b.sides[k]->rotated;
        out = walkA[k];
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j)
            for (int c = 0; c < 3; ++c) mo[j][c] = b.walkA[k]->mean[j][c];
        if (!b.sideRun) return;
        const gh_strafe_motions::Motion& sm = *b.sides[k];
        const gh_strafe_motions::Motion& a7 = *b.walkA[k];
        gh_strafe_motions::Pose sr;
        gh_strafe_motions::sample(sm, sigma, b.stride, sr);
        mask = 0u;
        for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
            const bool mapped = ((sm.rotated >> i) & 1u) != 0u;
            const bool upper = i >= 1 && i <= 16;
            if (!mapped) {
                out.rot[i] = a7.armMean[i];
                mask |= a7.rotated & (1u << i);
                continue;
            }
            out.rot[i] = sr.rot[i];
            mask |= 1u << i;
            if (upper && ((a7.rotated >> i) & 1u))
                out.rot[i] = gh_mot_sample::slerp(a7.armMean[i], sr.rot[i], armBone(i) ? kRunArms : kRunTorso);
        }
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j)
            for (int c = 0; c < 3; ++c) {
                out.tr[j][c] = sr.tr[j][c];
                mo[j][c] = sm.mean[j][c];
            }
    };

    sidePose(own, side, ms, sideMask);
    if (crossing) {
        gh_strafe_motions::Pose before;
        float mb[gh_strafe_motions::kTranslated][3];
        uint32_t maskBefore = 0u;
        sidePose(1 - own, before, mb, maskBefore);
        for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
            const bool inNew = ((sideMask >> i) & 1u) != 0u;
            const bool inBefore = ((maskBefore >> i) & 1u) != 0u;
            if (inNew && inBefore)
                side.rot[i] = gh_mot_sample::slerp(before.rot[i], side.rot[i], b.mix);
            else if (inBefore)
                side.rot[i] = before.rot[i];
        }
        sideMask |= maskBefore;
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
            for (int c = 0; c < 3; ++c) {
                side.tr[j][c] = mb[j][c] + (ms[j][c] - mb[j][c]) * b.mix +
                                (side.tr[j][c] - ms[j][c]) * b.mix + (before.tr[j][c] - mb[j][c]) * (1.0f - b.mix);
                ms[j][c] = mb[j][c] + (ms[j][c] - mb[j][c]) * b.mix;
            }
        }
    }

    if (b.front && b.run) {
        const float drop = 0.01f * kRunHipsDropCm;
        side.tr[0][1] = ms[0][1] - drop + kRunBounce * (side.tr[0][1] - ms[0][1]);
    }

    const float psi = b.psi * b.cross;
    const gh_mot_sample::Quat psiTurn{std::cos(0.5f * psi), 0.0f, std::sin(0.5f * psi), 0.0f};
    if (std::fabs(psi) > 1e-6f) {
        const float c = std::cos(psi), sn = std::sin(psi);
        const gh_mot_sample::Quat back{std::cos(0.25f * psi), 0.0f, -std::sin(0.25f * psi), 0.0f};
        auto inv = [](const gh_mot_sample::Quat& q) { return gh_mot_sample::Quat{q.w, -q.x, -q.y, -q.z}; };
        if ((sideMask & 7u) == 7u) {
            const gh_mot_sample::Quat w0 = gh_mot_sample::mul(psiTurn, side.rot[0]);
            const gh_mot_sample::Quat w1 = gh_mot_sample::mul(back, gh_mot_sample::mul(w0, side.rot[1]));
            const gh_mot_sample::Quat w2 = gh_mot_sample::mul(back, gh_mot_sample::mul(w1, side.rot[2]));
            side.rot[0] = w0;
            side.rot[1] = gh_mot_sample::mul(inv(w0), w1);
            side.rot[2] = gh_mot_sample::mul(inv(w1), w2);
        }
        for (int i : {20, 24})
            if ((sideMask >> i) & 1u) side.rot[i] = gh_mot_sample::mul(psiTurn, side.rot[i]);
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
            const float x = side.tr[j][0], z = side.tr[j][2], mx = ms[j][0], mz = ms[j][2];
            side.tr[j][0] = x * c + z * sn;
            side.tr[j][2] = -x * sn + z * c;
            ms[j][0] = mx * c + mz * sn;
            ms[j][2] = -mx * sn + mz * c;
        }
    }

    const bool shortSteps = b.shorter > 1.0f + 1e-4f;
    const gh_mot_sample::Quat phiTurn{std::cos(0.5f * phi), 0.0f, std::sin(0.5f * phi), 0.0f};
    auto sideMean = [&](int k, int i) -> const gh_mot_sample::Quat& {
        return (b.sideRun && ((b.sides[k]->rotated >> i) & 1u)) ? b.sides[k]->armMean[i] : b.walkA[k]->armMean[i];
    };

    for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
        float e[3];
        std::memcpy(e, rdram + part[i] + kPartRotation, 12);
        if (!std::isfinite(e[0]) || !std::isfinite(e[1]) || !std::isfinite(e[2])) continue;
        if (b.loop->carry && carryUpper(i)) {
            std::memcpy(g_held.euler[i], e, 12);
            continue;
        }
        const gh_mot_sample::Quat qg = gh_mot_sample::eulerQuat(e);
        const bool hasSide = ((sideMask >> i) & 1u) != 0u;
        const bool shorten = shortSteps && (i == 0 || (i >= 17 && i <= 25)) && (((b.fwd->legs >> i) & 1u) != 0u);
        if (!b.front && b.u >= 1.0f && !armBone(i) && b.presence >= 1.0f && !shorten) {
            std::memcpy(g_held.euler[i], e, 12);
            continue;
        }
        gh_mot_sample::Quat q;
        if (b.front) {
            q = gh_mot_sample::slerp(qg, hasSide ? side.rot[i] : qg, b.ws);
        } else if (!armBone(i)) {
            q = hasSide ? gh_mot_sample::slerp(side.rot[i], qg, b.u) : qg;
        } else {
            const gh_mot_sample::Quat qa = hasSide ? gh_mot_sample::slerp(walkA[1].rot[i], walkA[0].rot[i], b.armLeft) : qg;
            q = gh_mot_sample::slerp(qa, qg, 1.0f - (1.0f - b.u) * (1.0f - b.u));
        }
        if (shorten) {
            const gh_mot_sample::Quat mhQ =
                (i == 0 || i == 20 || i == 24) ? gh_mot_sample::mul(phiTurn, b.fwd->legMean[i]) : b.fwd->legMean[i];
            gh_mot_sample::Quat ms7 = mhQ;
            if (hasSide) {
                ms7 = crossing ? gh_mot_sample::slerp(sideMean(1 - own, i), sideMean(own, i), b.mix) : sideMean(own, i);
                if (std::fabs(psi) > 1e-6f && (i == 0 || i == 20 || i == 24))
                    ms7 = gh_mot_sample::mul(psiTurn, ms7);
            }
            const gh_mot_sample::Quat mean = b.front ? gh_mot_sample::slerp(mhQ, ms7, b.ws) : gh_mot_sample::slerp(ms7, mhQ, b.u);
            q = gh_mot_sample::slerp(mean, q, 1.0f / b.shorter);
        }
        if (armBone(i) && b.spin > 0.0f && (((b.guard[0]->rotated & b.guard[1]->rotated) >> i) & 1u)) {
            q = gh_mot_sample::slerp(q, gh_mot_sample::slerp(b.guard[0]->armMean[i], b.guard[1]->armMean[i], 0.5f), b.spin);
        }
        if (b.presence < 1.0f) q = gh_mot_sample::slerp(qg, q, b.presence);
        writePart(rdram, part[i], e, q);
        std::memcpy(g_held.euler[i], rdram + part[i] + kPartRotation, 12);
    }

    for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
        float v[3];
        std::memcpy(v, rdram + anchor[j], 12);
        if (!b.front && b.u >= 1.0f && std::fabs(b.his - 1.0f) < 1e-3f && std::fabs(b.sd) < 1e-3f) {
            std::memcpy(g_held.tr[j], v, 12);
            continue;
        }
        const float* mside = ms[j];
        const float* ts = side.tr[j];
        const float wSide = b.front ? b.ws : 1.0f - b.u;
        float out[3];
        for (int c = 0; c < 3; c += 2) {
            const float stance = (1.0f - wSide) * mh[j][c] + wSide * mside[c];
            out[c] = stance + b.his * (v[c] - mh[j][c]) + b.sd * (ts[c] - mside[c]);
        }
        out[1] = (1.0f - wSide) * v[1] + wSide * ts[1];
        for (int c = 0; c < 3; ++c) out[c] = v[c] + (out[c] - v[c]) * b.presence;
        std::memcpy(rdram + anchor[j], out, 12);
        std::memcpy(g_held.tr[j], out, 12);
    }

    if (carry.valid) keepCarry(rdram, part, carry);

    if (now - g_switchMs < kStopMs) {
        auto inv = [](const gh_mot_sample::Quat& q) { return gh_mot_sample::Quat{q.w, -q.x, -q.y, -q.z}; };
        if (!g_offset.set) {
            const float dtPrev = static_cast<float>(g_switched.ms - g_switchedPrev.ms) / 1000.0f;
            const bool speed = g_switchedPrev.valid && dtPrev > 0.004f && dtPrev < 0.1f;
            const float most = static_cast<float>(kStopMs) / 1000.0f;
            for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
                float e[3];
                std::memcpy(e, rdram + part[i] + kPartRotation, 12);
                const gh_mot_sample::Quat live = inv(gh_mot_sample::eulerQuat(e));
                gh_mot_sample::Quat q = gh_mot_sample::mul(gh_mot_sample::eulerQuat(g_switched.euler[i]), live);
                if (q.w < 0.0f) q = {-q.w, -q.x, -q.y, -q.z};
                const float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
                const float angle = 2.0f * std::atan2(s, q.w);
                float* ax = g_offset.axis[i];
                if (!(s > 1e-6f)) {
                    ax[0] = 1.0f;
                    ax[1] = ax[2] = 0.0f;
                    g_offset.rot[i].init(0.0f, 0.0f, most);
                    continue;
                }
                ax[0] = q.x / s;
                ax[1] = q.y / s;
                ax[2] = q.z / s;
                float v = 0.0f;
                if (speed) {
                    const gh_mot_sample::Quat p = gh_mot_sample::mul(gh_mot_sample::eulerQuat(g_switchedPrev.euler[i]), live);
                    const float along = 2.0f * std::atan2((p.x * ax[0] + p.y * ax[1] + p.z * ax[2]) * (p.w < 0.0f ? -1.0f : 1.0f),
                                                          std::fabs(p.w));
                    v = (angle - along) / dtPrev;
                }
                g_offset.rot[i].init(angle, v, most);
            }
            for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
                float x[3], len = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    x[c] = g_switched.tr[j][c] - rdF(rdram, anchor[j] + 4u * static_cast<uint32_t>(c));
                    len += x[c] * x[c];
                }
                len = std::sqrt(len);
                float* d = g_offset.dir[j];
                if (!(len > 1e-7f)) {
                    d[0] = 1.0f;
                    d[1] = d[2] = 0.0f;
                    g_offset.tr[j].init(0.0f, 0.0f, most);
                    continue;
                }
                float along = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    d[c] = x[c] / len;
                    along += (g_switchedPrev.tr[j][c] - rdF(rdram, anchor[j] + 4u * static_cast<uint32_t>(c))) * d[c];
                }
                g_offset.tr[j].init(len, speed ? (len - along) / dtPrev : 0.0f, most);
            }
            g_offset.set = true;
        }
        const float since = static_cast<float>(now - g_switchMs) / 1000.0f;
        for (int i = 0; i < gh_strafe_motions::kBones; ++i) {
            float e[3];
            std::memcpy(e, rdram + part[i] + kPartRotation, 12);
            const float h = 0.5f * g_offset.rot[i].at(since), sn = std::sin(h);
            const float* ax = g_offset.axis[i];
            const gh_mot_sample::Quat turn{std::cos(h), ax[0] * sn, ax[1] * sn, ax[2] * sn};
            writePart(rdram, part[i], e, gh_mot_sample::mul(turn, gh_mot_sample::eulerQuat(e)));
            std::memcpy(g_held.euler[i], rdram + part[i] + kPartRotation, 12);
        }
        for (int j = 0; j < gh_strafe_motions::kTranslated; ++j) {
            float v[3];
            std::memcpy(v, rdram + anchor[j], 12);
            const float x = g_offset.tr[j].at(since);
            for (int c = 0; c < 3; ++c) v[c] += g_offset.dir[j][c] * x;
            std::memcpy(rdram + anchor[j], v, 12);
            std::memcpy(g_held.tr[j], v, 12);
        }
    }

    if (carry.valid) {
        for (int c = 0; c < 3; ++c)
            g_carryShift[c] = rdF(rdram, anchor[0] + 4u * static_cast<uint32_t>(c)) - carry.at[c];
    }
    g_held.valid = true;
    g_held.ms = now;
}

void setClock(uint8_t* rdram, uint32_t obj, uint32_t motion, float t) {
    wrF(rdram, obj + kClock, t);
    uint16_t flags = 0u;
    std::memcpy(&flags, rdram + ((obj + 0x434u) & kRamMask), 2);
    for (uint32_t c = 0; c < 3u; ++c) {
        float v = 0.0f;
        gh_mot_sample::sample(rdram + motion, kRamSize - motion, 255u, c, t, v);
        wrF(rdram, obj + kRootLast + 4u * c, (c == 0u && ((flags >> 1) & 1u)) ? -v : v);
    }
}

void handOver(uint8_t* rdram, uint32_t obj) {
    uint32_t motion = 0u;
    const Loop* loop = g_ready && moving(rdram, obj) ? playing(rdram, obj, motion) : nullptr;
    if (!loop) return;
    const LastMove& last = g_lastMove;
    const gh_strafe_motions::Motion& next = sideFor(*loop, g_theta >= 0.0f ? 0 : 1);
    const float left = rdF(rdram, obj + kBlendLeft);
    if (last.loop && last.side && last.loop->back != loop->back && nowMs() - last.ms < kStillMs &&
        left > 0.0f && left == rdF(rdram, obj + kBlendLen)) {
        const float was = touchPhase(*last.side, gridClock(*last.loop, last.clock, static_cast<float>(last.side->span)));
        setClock(rdram, obj, motion, loopClock(*loop, touchFrame(next, was)));
        wrF(rdram, obj + kBlendLeft, 0.0f);
    }
}

void noteMove(const uint8_t* rdram, uint32_t obj) {
    uint32_t motion = 0u;
    g_lastMove = LastMove{g_ready ? playing(rdram, obj, motion) : nullptr, g_drawnSide, rdF(rdram, obj + kClock), nowMs()};
}

void noteCarry(const uint8_t* rdram, uint32_t obj) {
    g_carryClock.object = 0u;
    uint32_t motion = 0u;
    const Loop* loop = g_ready && moving(rdram, obj) ? playing(rdram, obj, motion) : nullptr;
    const uint32_t held = rd32(rdram, obj + kCarried) & kRamMask;
    if (loop && loop->carry && inRam(held, 0x700u)) {
        g_carryClock = CarryClock{held, gh_mot_sample::frames(rdram + motion), rdF(rdram, obj + kClock),
                                  rdF(rdram, obj + kMotionStep) * g_pace * rdF(rdram, obj + kRate)};
    }
}

bool carriedMove(ps2::CpuContext& ctx, void (*inner)(ps2::CpuContext&), uint32_t obj) {
    uint8_t* rdram = ctx.rdram;
    const CarryClock& c = g_carryClock;
    const uint32_t gene = rd32(rdram, kPlayerPointer) & kRamMask;
    const uint32_t motion = rd32(rdram, obj + kMotion) & kRamMask;
    const float rate = rdF(rdram, obj + kRate);
    if (!g_setting.load(std::memory_order_relaxed) || c.object != (obj & kRamMask) || !inRam(gene, 0x700u) ||
        (rd32(rdram, gene + kCarried) & kRamMask) != (obj & kRamMask) ||
        (rd32(rdram, obj + kCarrier) & kRamMask) != gene || !inRam(motion, 8u) ||
        !gh_mot_sample::valid(rdram + motion, kRamSize - motion) ||
        gh_mot_sample::frames(rdram + motion) != c.frames || !(std::fabs(rate) > 1e-6f)) {
        return false;
    }
    wrF(rdram, obj + kClock, c.clock);
    const float v = rdF(rdram, obj + kMotionStep), step = c.step / rate;
    wrF(rdram, obj + kMotionStep, step);
    inner(ctx);
    if (rdF(rdram, obj + kMotionStep) == step) wrF(rdram, obj + kMotionStep, v);

    float probe = 0.0f;
    const uint32_t parts = rd32(rdram, obj + kParts) & kRamMask;
    if (rdram[(obj + kPartCount) & kRamMask] == 0u || !inRam(parts) ||
        !gh_mot_sample::sample(rdram + motion, kRamSize - motion, 0u, 0u, 0.0f, probe) ||
        !gh_mot_sample::sample(rdram + motion, kRamSize - motion, 0u, 1u, 0.0f, probe) ||
        !gh_mot_sample::sample(rdram + motion, kRamSize - motion, 0u, 2u, 0.0f, probe)) {
        return true;
    }
    const uint32_t part0 = rd32(rdram, parts) & kRamMask;
    const uint32_t at = inRam(part0, 0x100u) ? (rd32(rdram, part0 + kPartAnchor) & kRamMask) : 0u;
    if (!inRam(at, 12u)) return true;
    for (uint32_t k = 0; k < 3u; ++k) {
        const float mine = rdF(rdram, gene + 0x110u + 4u * k);
        const float its = rdF(rdram, obj + 0x110u + 4u * k);
        if (std::fabs(its) > 1e-6f && std::isfinite(mine) && std::isfinite(g_carryShift[k]))
            wrF(rdram, at + 4u * k, rdF(rdram, at + 4u * k) + g_carryShift[k] * mine / its);
    }
    return true;
}

// Reads a .dat container stored inside _DATA.AFS (indexed by the disc root's .FST table)
// directly through our SDK's Iso9660Reader (works identically for .iso and .chd on PC and Android).
struct DatFile {
    ps2::host::Iso9660Reader* iso = nullptr;
    ps2::host::IsoFileEntry afs{};
    uint64_t fileBase = 0u;
    uint32_t fileSize = 0u;
    std::vector<uint8_t> head;
    uint32_t count = 0u;
    std::set<uint32_t> ends;

    static uint32_t le32(const uint8_t* p, size_t n, size_t o) {
        if (o + 4u > n) return 0u;
        uint32_t v = 0u;
        std::memcpy(&v, p + o, 4u);
        return v;
    }

    static std::string toLower(const std::string& s) {
        std::string out = s;
        for (char& c : out)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return out;
    }

    static bool findInFst(const std::vector<uint8_t>& buf, const std::string& targetLower, uint32_t& outIndex) {
        if (buf.size() < 16u || std::memcmp(buf.data(), "FST", 3) != 0) return false;
        const uint32_t stringsOff = le32(buf.data(), buf.size(), 8u);
        const uint32_t entriesOff = le32(buf.data(), buf.size(), 12u);
        if (stringsOff > buf.size() || entriesOff > buf.size() || stringsOff > entriesOff) return false;
        auto nameAt = [&](uint32_t o) {
            std::string s;
            for (size_t i = static_cast<size_t>(stringsOff) + o; i < entriesOff && buf[i] != 0u; ++i)
                s.push_back(static_cast<char>(buf[i]));
            return s;
        };
        bool found = false;
        std::function<void(uint32_t, const std::string&, int)> walk = [&](uint32_t o, const std::string& prefix, int depth) {
            if (found || depth > 16) return;
            for (;; o += 12u) {
                const size_t at = static_cast<size_t>(entriesOff) + o;
                if (at + 12u > buf.size()) return;
                const uint8_t type = buf[at];
                const uint32_t name = le32(buf.data(), buf.size(), at + 4u);
                const uint32_t val = le32(buf.data(), buf.size(), at + 8u);
                if (type == 3u) return;
                const std::string path = prefix.empty() ? nameAt(name) : (prefix + "/" + nameAt(name));
                if (type == 1u) {
                    walk(val, path, depth + 1);
                } else if (type == 2u) {
                    if (toLower(path) == targetLower) {
                        outIndex = val;
                        found = true;
                        return;
                    }
                } else {
                    return;
                }
            }
        };
        walk(0u, {}, 0);
        return found;
    }

    static std::optional<ps2::host::IsoFileEntry> findRootFst(ps2::host::Iso9660Reader& reader) {
        uint8_t pvd[ps2::host::Iso9660Reader::kSectorSize];
        if (!reader.read_sectors(16u, 1u, pvd) || pvd[0] != 1u || std::memcmp(pvd + 1, "CD001", 5) != 0)
            return std::nullopt;
        const uint32_t rootLsn = le32(pvd, sizeof(pvd), 156u + 2u);
        const uint32_t rootSize = le32(pvd, sizeof(pvd), 156u + 10u);
        if (rootSize == 0u || rootSize > (1u << 20)) return std::nullopt;
        const uint32_t sectors = (rootSize + ps2::host::Iso9660Reader::kSectorSize - 1u) / ps2::host::Iso9660Reader::kSectorSize;
        std::vector<uint8_t> root(static_cast<size_t>(sectors) * ps2::host::Iso9660Reader::kSectorSize);
        if (!reader.read_sectors(rootLsn, sectors, root.data())) return std::nullopt;
        for (size_t at = 0; at < rootSize;) {
            const uint8_t len = root[at];
            if (len == 0u) {
                at = (at / ps2::host::Iso9660Reader::kSectorSize + 1u) * ps2::host::Iso9660Reader::kSectorSize;
                continue;
            }
            if (at + 33u > rootSize || at + 33u + root[at + 32u] > rootSize) break;
            std::string name(reinterpret_cast<const char*>(&root[at + 33u]), root[at + 32u]);
            if (const size_t semi = name.find(';'); semi != std::string::npos) name.resize(semi);
            if (name.size() > 4u && toLower(name.substr(name.size() - 4u)) == ".fst") {
                if (auto f = reader.find_file(name)) return f;
            }
            at += len;
        }
        return std::nullopt;
    }

    bool open(ps2::host::Iso9660Reader& reader, const char* path) {
        auto afsOpt = reader.find_file("_DATA.AFS");
        auto fstOpt = findRootFst(reader);
        if (!afsOpt || afsOpt->is_dir || !fstOpt || fstOpt->is_dir || fstOpt->size == 0u || fstOpt->size > (1u << 22))
            return false;
        std::vector<uint8_t> fst(fstOpt->size);
        if (reader.read_file_bytes(*fstOpt, 0u, fst.data(), fst.size()) != fst.size()) return false;
        uint32_t afsIndex = 0u;
        if (!findInFst(fst, toLower(path), afsIndex)) return false;

        uint8_t afsHead[8];
        if (reader.read_file_bytes(*afsOpt, 0u, afsHead, 8u) != 8u || std::memcmp(afsHead, "AFS", 3) != 0)
            return false;
        const uint32_t afsCount = le32(afsHead, 8u, 4u);
        if (afsIndex >= afsCount) return false;
        uint8_t tocEntry[8];
        if (reader.read_file_bytes(*afsOpt, 8ull + 8ull * afsIndex, tocEntry, 8u) != 8u) return false;
        const uint32_t off = le32(tocEntry, 8u, 0u);
        const uint32_t sz = le32(tocEntry, 8u, 4u);
        if (sz < 8u || static_cast<uint64_t>(off) + sz > afsOpt->size) return false;

        iso = &reader;
        afs = *afsOpt;
        fileBase = off;
        fileSize = sz;

        uint8_t first[4];
        if (iso->read_file_bytes(afs, fileBase, first, 4u) != 4u) return false;
        std::memcpy(&count, first, 4u);
        if (count == 0u || count > 0x10000u || 4u + 4u * count > fileSize) return false;
        head.resize(4u * static_cast<size_t>(count));
        if (iso->read_file_bytes(afs, fileBase + 4u, head.data(), head.size()) != head.size()) return false;
        ends = {fileSize};
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t o = 0u;
            std::memcpy(&o, head.data() + 4u * i, 4u);
            if (o != 0u && o < fileSize) ends.insert(o);
        }
        return true;
    }

    bool fetch(uint32_t index, std::vector<uint8_t>& bytes) const {
        if (!iso || index >= count) return false;
        uint32_t o = 0u;
        std::memcpy(&o, head.data() + 4u * index, 4u);
        const auto end = ends.upper_bound(o);
        if (o == 0u || end == ends.end() || *end <= o) return false;
        const size_t len = static_cast<size_t>(*end - o);
        bytes.resize(len);
        return iso->read_file_bytes(afs, fileBase + o, bytes.data(), len) == len;
    }
};

void buildSidesOnce(ps2::CpuContext& ctx) {
    if (g_buildAttempted || !ctx.rt || !ctx.rt->iso || !ctx.rt->iso->is_open()) return;
    g_buildAttempted = true;
    DatFile em;
    if (!em.open(*ctx.rt->iso, "em/em00.dat")) {
        LOGR("strafing tiger: em/em00.dat not readable (walk slides only)");
        return;
    }
    std::string why;
    if (!gh_strafe_motions::build([&](uint32_t i, std::vector<uint8_t>& bytes) { return em.fetch(i, bytes); },
                                  g_set, why)) {
        LOGR("strafing tiger: side-steps skipped (%s; walk slides only)", why.c_str());
        return;
    }
    g_ready = true;
    LOGR("strafing tiger: built side-steps (walksMask=0x%x sideRun=%d)", g_set.walksBuilt, g_set.sideRunBuilt ? 1 : 0);
}
}  // namespace

void gh_strafing_tiger_set_enabled(bool on) { g_setting.store(on, std::memory_order_relaxed); }
bool gh_strafing_tiger_enabled() { return g_setting.load(std::memory_order_relaxed); }

void gh_strafing_tiger_set_slide(float angle, float offset) {
    g_angle.store(angle, std::memory_order_relaxed);
    g_offsetYaw.store(offset, std::memory_order_relaxed);
    g_slide.store(true, std::memory_order_relaxed);
}

void gh_strafing_tiger_set_run_stick(bool run) { g_runStick.store(run, std::memory_order_relaxed); }

bool gh_strafing_tiger_back_pedal(float stick, bool sprinting) {
    if (sprinting) {
        g_padBack = g_padWant = g_padHave = false;
        return false;
    }
    const Split split = splitFor(g_runStick.load(std::memory_order_relaxed));
    g_padWant = std::fabs(stick) > (g_padWant ? split.leave : split.enter);
    const float signedDrawn = g_drawnStick.load(std::memory_order_relaxed);
    const float drawn = std::fabs(signedDrawn);
    const bool stale = nowMs() - g_drawnMs.load(std::memory_order_relaxed) >= kStillMs;
    const bool jump = !g_padHave || (std::fabs(wrapAngle(stick - g_padLast)) > kSnapFrom &&
                                     (g_padBack || stale || !across(signedDrawn, stick)));
    g_padLast = stick;
    g_padHave = true;
    if (jump || stale)
        g_padBack = g_padWant;
    else if (g_padBack)
        g_padBack = !((!g_padWant && drawn < split.from) || drawn < split.leave);
    else
        g_padBack = (g_padWant && drawn > split.from) || drawn > split.enter;
    return g_padBack;
}

void gh_strafing_tiger_clear_slide() { g_slide.store(false, std::memory_order_relaxed); }
void gh_strafing_tiger_set_sprint(bool sprint) { g_sprint.store(sprint, std::memory_order_relaxed); }

void gh_strafing_tiger_frame(ps2::CpuContext& ctx) {
    if (!g_buildAttempted) buildSidesOnce(ctx);
}

void gh_strafing_tiger_pose(ps2::CpuContext& ctx, void (*inner)(ps2::CpuContext&)) {
    const uint32_t obj = ctx.gpr[4].u32[0];
    if (!isPlayer(ctx.rdram, obj)) {
        inner(ctx);
        if (inRam(obj, 0x600u) && (obj & kRamMask) == (rd32(ctx.rdram, kPlayerPointer) & kRamMask)) {
            restoreOurs(ctx.rdram, obj);
            g_beforeValid = false;
        }
        return;
    }
    g_beforeValid = false;
    poseGene(ctx, inner, obj);
    noteOurs(ctx.rdram, obj);
}

// moveMotion (0x00157C18): clock pacing, walk/run <-> back-pedal phase handover, and carried object sync.
EE_FUNC(sub_00157C18) {
    const uint32_t obj = ctx.gpr[4].u32[0];
    if (!isPlayer(ctx.rdram, obj)) {
        if (g_carryClock.object == (obj & kRamMask) && obj != 0u && carriedMove(ctx, __imp__sub_00157C18, obj)) return;
        __imp__sub_00157C18(ctx);
        return;
    }
    uint8_t* rdram = ctx.rdram;
    handOver(rdram, obj);
    noteCarry(rdram, obj);
    const float k = g_pace;
    if (std::fabs(k - 1.0f) < 1e-4f) {
        __imp__sub_00157C18(ctx);
        noteMove(rdram, obj);
        return;
    }
    const float v = rdF(rdram, obj + kMotionStep);
    const float scaled = v * k;
    wrF(rdram, obj + kMotionStep, scaled);
    g_paceApplied = k;
    __imp__sub_00157C18(ctx);
    g_paceApplied = 1.0f;
    if (rdF(rdram, obj + kMotionStep) == scaled) wrF(rdram, obj + kMotionStep, v);
    noteMove(rdram, obj);
}

// cObjBase::addNullSpeed (0x0014F928): blends/rotates Gene's root delta so feet stay planted while strafing.
EE_FUNC(sub_0014F928) {
    const uint32_t obj = ctx.gpr[4].u32[0];
    uint8_t* rdram = ctx.rdram;
    if (!moving(rdram, obj)) {
        __imp__sub_0014F928(ctx);
        return;
    }
    Blend b;
    if (!blendFor(rdram, obj, b)) {
        g_track.valid = false;
        if (g_sprint.load(std::memory_order_relaxed)) {
            __imp__sub_0014F928(ctx);
            return;
        }
        // Fallback slide: rotate root delta by stick angle when a non-loop motion (e.g. walk start) plays.
        const float angle = (rdram[(obj + kSub) & kRamMask] == 3u)
                                ? wrapAngle(g_angle.load(std::memory_order_relaxed) - kHalfTurn)
                                : g_angle.load(std::memory_order_relaxed);
        const float c = std::cos(angle), s = std::sin(angle);
        const float x = rdF(rdram, obj + kDelta), z = rdF(rdram, obj + kDelta + 8u);
        wrF(rdram, obj + kDelta, x * c + z * s);
        wrF(rdram, obj + kDelta + 8u, -x * s + z * c);
        __imp__sub_0014F928(ctx);
        wrF(rdram, obj + kDelta, x);
        wrF(rdram, obj + kDelta + 8u, z);
        return;
    }

    const float sigma = gridClock(*b.loop, rdF(rdram, obj + kClock), b.grid);
    const float x = rdF(rdram, obj + kDelta), z = rdF(rdram, obj + kDelta + 8u);
    const gh_strafe_motions::Motion& sm = *b.sideMotion;
    float side = 0.0f;
    bool measured = false;
    if (g_track.valid && g_track.motion == b.motion && g_track.side == b.side) {
        float step = sigma - g_track.sigma;
        if (step < -0.5f * b.grid) step += b.grid;
        if (step >= 0.0f && step < 0.5f * b.grid) {
            side = gh_strafe_motions::rootAt(sm, g_track.sigma + step, b.stride) -
                   gh_strafe_motions::rootAt(sm, g_track.sigma, b.stride);
            measured = true;
        }
    }
    if (!measured) side = std::fabs(z) * b.sideSpeed / b.hisSpeed * (b.left ? 1.0f : -1.0f);
    g_track = Track{true, b.motion, b.side, sigma};
    side *= b.cross;
    const float phi = b.phi * b.cross * b.presence;
    const float c = std::cos(phi), sn = std::sin(phi);
    const float xr = x * c + z * sn, zr = -x * sn + z * c;
    float nx = b.his * xr + b.sd * side;
    float nz = b.his * zr;
    if (std::fabs(b.psi) > 1e-6f) {
        const float psi = b.psi * b.cross;
        nx = b.his * xr + b.sd * side * std::cos(psi);
        nz = b.his * zr - b.sd * side * std::sin(psi);
    }
    wrF(rdram, obj + kDelta, x + (nx - x) * b.presence);
    wrF(rdram, obj + kDelta + 8u, z + (nz - z) * b.presence);
    __imp__sub_0014F928(ctx);
    wrF(rdram, obj + kDelta, x);
    wrF(rdram, obj + kDelta + 8u, z);
}
