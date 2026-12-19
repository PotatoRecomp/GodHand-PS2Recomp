// Strafing Tiger's side-step / side-run baking from em00.dat, ported from God Hand: Rearmed (GPL-3).
#include "strafe_motions.h"

#include "strafe_run_data.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace gh_strafe_motions {
namespace {
using gh_mot_sample::Quat;

float wrap(float t, float span) { return t - std::floor(t / span) * span; }

uint32_t fnv(const std::vector<uint8_t>& bytes) {
    uint32_t h = 2166136261u;
    for (const uint8_t b : bytes) h = (h ^ b) * 16777619u;
    return h;
}

struct Src {
    float span = 0.0f;
    virtual ~Src() = default;
    virtual bool rot(uint32_t b, float t, Quat& q) const = 0;
    virtual bool tr(uint32_t b, float t, float v[3]) const = 0;
    virtual void root(float t, float v[3]) const = 0;
};

struct Game : Src {
    std::vector<uint8_t> bytes;
    bool keyed(uint32_t b, uint32_t c) const {
        float v = 0.0f;
        return gh_mot_sample::sample(bytes.data(), bytes.size(), b, c, 0.0f, v);
    }
    float get(uint32_t b, uint32_t c, float t) const {
        float v = 0.0f;
        return gh_mot_sample::sample(bytes.data(), bytes.size(), b, c, t, v) ? v : 0.0f;
    }
    bool rot(uint32_t b, float t, Quat& q) const override {
        if (!keyed(b, 3u) && !keyed(b, 4u) && !keyed(b, 5u)) return false;
        t = wrap(t, span);
        const float f0 = std::floor(t), u = t - f0;
        const float e0[3] = {get(b, 3u, f0), get(b, 4u, f0), get(b, 5u, f0)};
        q = gh_mot_sample::eulerQuat(e0);
        if (u >= 1e-6f) {
            const float e1[3] = {get(b, 3u, f0 + 1.0f), get(b, 4u, f0 + 1.0f), get(b, 5u, f0 + 1.0f)};
            q = gh_mot_sample::slerp(q, gh_mot_sample::eulerQuat(e1), u);
        }
        return true;
    }
    bool tr(uint32_t b, float t, float v[3]) const override {
        if (!keyed(b, 0u)) return false;
        t = wrap(t, span);
        for (uint32_t c = 0; c < 3u; ++c) v[c] = get(b, c, t);
        return true;
    }
    void root(float t, float v[3]) const override {
        const float n = std::floor(t / span), f = t - n * span;
        for (uint32_t c = 0; c < 3u; ++c)
            v[c] = get(255u, c, f) + n * (get(255u, c, span) - get(255u, c, 0.0f));
    }
};

struct Scaled : Src {
    const Src& m;
    float k;
    Scaled(const Src& m_, float k_) : m(m_), k(k_) { span = m.span; }
    bool rot(uint32_t b, float t, Quat& q) const override { return m.rot(b, t, q); }
    bool tr(uint32_t b, float t, float v[3]) const override {
        if (!m.tr(b, t, v)) return false;
        for (int c = 0; c < 3; ++c) v[c] *= k;
        return true;
    }
    void root(float t, float v[3]) const override {
        m.root(t, v);
        for (int c = 0; c < 3; ++c) v[c] *= k;
    }
};

uint32_t swapped(uint32_t b) {
    if (b >= 5u && b <= 10u) return b + 6u;
    if (b >= 11u && b <= 16u) return b - 6u;
    if (b >= 18u && b <= 21u) return b + 4u;
    if (b >= 22u && b <= 25u) return b - 4u;
    return b;
}

struct Mirror : Src {
    const Src& m;
    explicit Mirror(const Src& m_) : m(m_) { span = m.span; }
    bool rot(uint32_t b, float t, Quat& q) const override {
        if (!m.rot(swapped(b), t, q)) return false;
        q.y = -q.y;
        q.z = -q.z;
        return true;
    }
    bool tr(uint32_t b, float t, float v[3]) const override {
        if (!m.tr(swapped(b), t, v)) return false;
        v[0] = -v[0];
        return true;
    }
    void root(float t, float v[3]) const override {
        m.root(t, v);
        v[0] = -v[0];
    }
};

struct Reverse : Src {
    const Src& m;
    explicit Reverse(const Src& m_) : m(m_) { span = m.span; }
    bool rot(uint32_t b, float t, Quat& q) const override { return m.rot(b, -t, q); }
    bool tr(uint32_t b, float t, float v[3]) const override { return m.tr(b, -t, v); }
    void root(float t, float v[3]) const override {
        float a[3], z[3];
        m.root(-t, a);
        m.root(0.0f, z);
        for (int c = 0; c < 3; ++c) v[c] = a[c] - z[c];
    }
};

struct Warp {
    std::vector<float> ref, src;
    float span = 0.0f;
    float s(float tau) const {
        float t = tau, back = 0.0f;
        while (t < ref.front()) t += span, back += 1.0f;
        while (t >= ref.back()) t -= span, back -= 1.0f;
        size_t k = 0;
        while (k + 2 < ref.size() && ref[k + 1] <= t) ++k;
        const float u = (t - ref[k]) / (ref[k + 1] - ref[k]);
        return src[k] + u * (src[k + 1] - src[k]) - back * (src.back() - src.front());
    }
};

bool bake(const Src& m, const std::vector<Warp>& warps, int span, float travel, bool close, Motion& out, int axis = 0) {
    const size_t frames = static_cast<size_t>(span) + 1u, n = warps.size();
    out.span = span;
    out.rot.assign(frames * kBones, Quat{});
    out.tr.assign(frames * kTranslated, {});
    out.root.assign(frames, {});
    out.rotated = 0u;
    std::vector<std::array<float, 3>> start(n);
    for (size_t i = 0; i < n; ++i) m.root(warps[i].s(0.0f), start[i].data());
    for (size_t f = 0; f < frames; ++f) {
        for (uint32_t b = 0; b < static_cast<uint32_t>(kBones); ++b) {
            Quat q0, q1;
            if (!m.rot(b, warps[0].s(static_cast<float>(f)), q0)) continue;
            if (n > 1u && m.rot(b, warps[1].s(static_cast<float>(f)), q1))
                q0 = gh_mot_sample::slerp(q0, q1, 0.5f);
            out.rot[f * kBones + b] = q0;
            out.rotated |= 1u << b;
        }
        for (int j = 0; j < kTranslated; ++j) {
            std::array<float, 3> sum{};
            for (size_t i = 0; i < n; ++i) {
                float v[3];
                if (!m.tr(kTranslatedBones[j], warps[i].s(static_cast<float>(f)), v)) return false;
                for (int c = 0; c < 3; ++c) sum[c] += v[c] / static_cast<float>(n);
            }
            out.tr[f * kTranslated + static_cast<size_t>(j)] = sum;
        }
        std::array<float, 3> r{};
        for (size_t i = 0; i < n; ++i) {
            float v[3];
            m.root(warps[i].s(static_cast<float>(f)), v);
            for (int c = 0; c < 3; ++c) r[c] += (v[c] - start[i][c]) / static_cast<float>(n);
        }
        out.root[f] = r;
    }
    if (close) {
        for (int b = 0; b < kBones; ++b) out.rot[static_cast<size_t>(span) * kBones + b] = out.rot[b];
        for (int j = 0; j < kTranslated; ++j) out.tr[static_cast<size_t>(span) * kTranslated + j] = out.tr[j];
        for (int c = 0; c < 3; ++c)
            if (c != axis) out.root[static_cast<size_t>(span)][c] = out.root[0][c];
    }
    for (int j = 0; j < kTranslated; ++j) {
        for (int c = 0; c < 3; ++c) {
            float sum = 0.0f;
            for (int f = 0; f < span; ++f) sum += out.tr[static_cast<size_t>(f) * kTranslated + j][c];
            out.mean[j][c] = sum / static_cast<float>(span);
        }
    }
    const float native = std::fabs(out.root[static_cast<size_t>(span)][axis] - out.root[0][axis]);
    if (!(native > 1e-3f)) return false;
    const float k = travel > 0.0f ? travel / native : 1.0f;
    out.native = native;
    out.sourceFrames = warps[0].src.back() - warps[0].src.front();
    out.touch = warps[0].ref;
    out.sourceRate = 1.0f;
    for (size_t f = 0; f < frames; ++f) {
        for (int j = 0; j < kTranslated; ++j) {
            auto& tv = out.tr[f * kTranslated + static_cast<size_t>(j)];
            tv[axis] = out.mean[j][axis] + k * (tv[axis] - out.mean[j][axis]);
        }
        out.root[f][axis] *= k;
    }
    for (int b = 0; b < kBones; ++b) {
        const Quat& q0 = out.rot[static_cast<size_t>(b)];
        Quat sum{0.0f, 0.0f, 0.0f, 0.0f};
        for (int f = 0; f < span; ++f) {
            const Quat& q = out.rot[static_cast<size_t>(f) * kBones + static_cast<size_t>(b)];
            const float sgn = q.w * q0.w + q.x * q0.x + q.y * q0.y + q.z * q0.z < 0.0f ? -1.0f : 1.0f;
            sum.w += sgn * q.w;
            sum.x += sgn * q.x;
            sum.y += sgn * q.y;
            sum.z += sgn * q.z;
        }
        const float len = std::sqrt(sum.w * sum.w + sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
        out.armMean[b] = len > 0.0f ? Quat{sum.w / len, sum.x / len, sum.y / len, sum.z / len} : q0;
    }
    out.axis = axis;
    out.travel = out.root[static_cast<size_t>(span)][axis] - out.root[0][axis];
    return true;
}

constexpr uint32_t kWalk = 3450u, kWalkHash = 0xB9D8E5E3u;
constexpr float kWalkSize = 0.998343871f;
constexpr int kWalkSpan = 56, kRunSpan = 13, kBackSpan = 42;
constexpr float kWalkSpeed = 1.74f, kRunSpeed = 3.0f, kBackSpeed = 1.97f;

struct Candidate {
    WalkSource source;
    uint32_t index, hash;
    float size, right[5], left[5];
};

struct SideRun : Src {
    SideRun() { span = static_cast<float>(gh_strafe_run::kFrames - 1); }
    static int index(uint32_t b) {
        for (int i = 0; i < gh_strafe_run::kBoneCount; ++i)
            if (gh_strafe_run::kBones[i] == static_cast<int>(b)) return i;
        return -1;
    }
    static void at(float t, int& f0, float& u) {
        f0 = std::min(static_cast<int>(t), gh_strafe_run::kFrames - 2);
        u = t - static_cast<float>(f0);
    }
    bool rot(uint32_t b, float t, Quat& q) const override {
        const int k = index(b);
        if (k < 0) return false;
        int f0 = 0;
        float u = 0.0f;
        at(wrap(t, span), f0, u);
        const float* a = gh_strafe_run::kRot[f0][k];
        const float* c = gh_strafe_run::kRot[f0 + 1][k];
        q = gh_mot_sample::slerp(Quat{a[0], a[1], a[2], a[3]}, Quat{c[0], c[1], c[2], c[3]}, u);
        return true;
    }
    bool tr(uint32_t b, float t, float v[3]) const override {
        const int j = (b == 0u) ? 0 : (b == 20u ? 1 : (b == 24u ? 2 : -1));
        if (j < 0) return false;
        int f0 = 0;
        float u = 0.0f;
        at(wrap(t, span), f0, u);
        for (int c = 0; c < 3; ++c)
            v[c] = gh_strafe_run::kTr[f0][j][c] + (gh_strafe_run::kTr[f0 + 1][j][c] - gh_strafe_run::kTr[f0][j][c]) * u;
        return true;
    }
    void root(float t, float v[3]) const override {
        const float n = std::floor(t / span), f = t - n * span;
        int f0 = 0;
        float u = 0.0f;
        at(f, f0, u);
        v[0] = gh_strafe_run::kRootX[f0] + (gh_strafe_run::kRootX[f0 + 1] - gh_strafe_run::kRootX[f0]) * u +
               n * (gh_strafe_run::kRootX[gh_strafe_run::kFrames - 1] - gh_strafe_run::kRootX[0]);
        v[1] = v[2] = 0.0f;
    }
};

constexpr Candidate kCandidates[] = {
    {Cell7, 1604u, 0xA04F6E34u, 1.062444885f,
     {23.5f, 42.5f, 69.75f, 90.75f, 119.5f},
     {42.5f, 69.75f, 90.75f, 119.5f, 138.5f}},
};
}  // namespace

bool build(const Fetch& em00, Set& set, std::string& why) {
    auto& out = set.motions;
    Game game;
    if (!em00(kWalk, game.bytes) || !gh_mot_sample::valid(game.bytes.data(), game.bytes.size())) {
        why = "em00.dat motion " + std::to_string(kWalk) + " not read";
        return false;
    }
    if (fnv(game.bytes) != kWalkHash) {
        why = "em00.dat motion " + std::to_string(kWalk) + " hash mismatch";
        return false;
    }
    game.span = static_cast<float>(gh_mot_sample::frames(game.bytes.data())) - 1.0f;
    const std::vector<float> walkRef = {22.25f, 36.75f, 50.25f, 64.75f, 78.25f};
    const std::vector<float> runRef = {10.5f, 17.0f, 23.5f};
    const std::vector<float> backRef = {6.75f, 17.0f, 27.75f, 38.0f, 48.75f};
    const float walkTravel = kWalkSpeed * kWalkSpan / 30.0f;
    const float runTravel = kRunSpeed * kRunSpan / 30.0f;
    const float backTravel = kBackSpeed * kBackSpan / 30.0f;

    auto walkGrid = [&](const float* at) {
        std::vector<float> ref = walkRef;
        for (int c = 0; c < 2; ++c)
            ref[static_cast<size_t>(1 + 2 * c)] =
                ref[static_cast<size_t>(2 * c)] +
                (at[1 + 2 * c] - at[2 * c]) / (at[2 + 2 * c] - at[2 * c]) *
                    (ref[static_cast<size_t>(2 + 2 * c)] - ref[static_cast<size_t>(2 * c)]);
        return ref;
    };

    auto strafe = [&](const Src& right, const float r[5], const float l[5],
                      std::array<Motion, 2>& walk, std::array<Motion, 2>& run, std::array<Motion, 2>& back) {
        const Mirror left(right);
        const Src* src[2] = {&left, &right};
        const float* at[2] = {l, r};
        for (int k = 0; k < 2; ++k) {
            if (!bake(*src[k], {Warp{walkGrid(at[k]), std::vector<float>(at[k], at[k] + 5), float(kWalkSpan)}},
                      kWalkSpan, walkTravel, false, walk[k]) ||
                !bake(*src[k],
                      {Warp{runRef, {at[k][0], at[k][1], at[k][2]}, float(kRunSpan)},
                       Warp{runRef, {at[k][2], at[k][3], at[k][4]}, float(kRunSpan)}},
                      kRunSpan, runTravel, true, run[k]) ||
                !bake(*src[k], {Warp{backRef, std::vector<float>(at[k], at[k] + 5), float(kBackSpan)}},
                      kBackSpan, backTravel, false, back[k])) {
                return false;
            }
        }
        return true;
    };

    const Scaled walkRight(game, kWalkSize);
    const float r16[5] = {19.5f, 39.5f, 68.5f, 90.5f, 118.5f};
    const float l16[5] = {39.5f, 68.5f, 90.5f, 118.5f, 138.5f};
    if (!strafe(walkRight, r16, l16, set.walks[Cell16], set.runs[Cell16], set.backs[Cell16])) {
        why = "side-steps failed to build";
        return false;
    }
    out[WalkLeft] = set.walks[Cell16][0];
    out[WalkRight] = set.walks[Cell16][1];
    out[RunLeft] = set.runs[Cell16][0];
    out[RunRight] = set.runs[Cell16][1];
    set.walksBuilt = 1u << Cell16;

    for (const Candidate& c : kCandidates) {
        Game g;
        if (!em00(c.index, g.bytes) || !gh_mot_sample::valid(g.bytes.data(), g.bytes.size()) || fnv(g.bytes) != c.hash)
            continue;
        g.span = static_cast<float>(gh_mot_sample::frames(g.bytes.data())) - 1.0f;
        const Scaled right(g, c.size);
        if (strafe(right, c.right, c.left, set.walks[c.source], set.runs[c.source], set.backs[c.source]))
            set.walksBuilt |= 1u << c.source;
    }

    const SideRun right;
    const Mirror left(right);
    const Reverse flipRight(left), flipLeft(right);
    auto one = [&](const Src& src, const float touch[3], float split, Motion& dst) {
        const std::vector<float> ref = {runRef[0], runRef[0] + split * float(kRunSpan), runRef[0] + float(kRunSpan)};
        return bake(src, {Warp{ref, {touch[0], touch[1], touch[2]}, float(kRunSpan)}}, kRunSpan, 0.0f, false, dst);
    };
    set.sideRunBuilt = one(left, gh_strafe_run::kLeftTouch, gh_strafe_run::kLeftSplit, set.sideRun[0][0]) &&
                       one(right, gh_strafe_run::kRightTouch, gh_strafe_run::kRightSplit, set.sideRun[0][1]) &&
                       one(flipLeft, gh_strafe_run::kFlipLeftTouch, gh_strafe_run::kFlipLeftSplit, set.sideRun[1][0]) &&
                       one(flipRight, gh_strafe_run::kFlipRightTouch, gh_strafe_run::kFlipRightSplit, set.sideRun[1][1]);
    for (auto& pair : set.sideRun)
        for (Motion& m : pair) m.sourceRate = gh_strafe_run::kSourceRate;
    return true;
}

void sample(const Motion& m, float t, float stride, Pose& out) {
    t = wrap(t, static_cast<float>(m.span));
    const int f0 = std::min(static_cast<int>(t), m.span - 1);
    const int f1 = f0 + 1;
    const float u = t - static_cast<float>(f0);
    for (int b = 0; b < kBones; ++b) {
        out.rot[b] = ((m.rotated >> b) & 1u)
                         ? gh_mot_sample::slerp(m.rot[static_cast<size_t>(f0) * kBones + b],
                                                m.rot[static_cast<size_t>(f1) * kBones + b], u)
                         : Quat{};
    }
    for (int j = 0; j < kTranslated; ++j) {
        const auto& a = m.tr[static_cast<size_t>(f0) * kTranslated + j];
        const auto& b = m.tr[static_cast<size_t>(f1) * kTranslated + j];
        for (int c = 0; c < 3; ++c) out.tr[j][c] = a[c] + (b[c] - a[c]) * u;
        out.tr[j][m.axis] = m.mean[j][m.axis] + stride * (out.tr[j][m.axis] - m.mean[j][m.axis]);
    }
}

float rootAt(const Motion& m, float t, float stride) {
    const float span = static_cast<float>(m.span);
    const float n = std::floor(t / span);
    const float f = t - n * span;
    const int f0 = std::min(static_cast<int>(f), m.span - 1);
    const int a = m.axis;
    const float u = f - static_cast<float>(f0);
    const float x = m.root[static_cast<size_t>(f0)][a] +
                    (m.root[static_cast<size_t>(f0 + 1)][a] - m.root[static_cast<size_t>(f0)][a]) * u;
    return (x + n * m.travel - m.root[0][a]) * stride;
}

}  // namespace gh_strafe_motions
