#pragma once

// Pure C++20 motion editing, pose parsing, and 2-bone arm-pinning IK for Better Shop & Casino Poses.
// Zero SDK/runtime dependencies so it can be compiled and verified directly under MSVC /W4 /WX.
#include "mot_edit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace gh_npc_poses_mod {

inline constexpr uint32_t kSlotSize = 0x4000u;
inline constexpr float kDeg = 3.14159265358979f / 180.0f;

struct Pose {
    bool lean = false;
    float waist = 0.0f;
    float sway = 0.0f;
    float height = 0.0f;
    float forward = 0.0f;
    float side = 0.0f;
    float turn = 0.0f;
    std::string motion = "rail";
    float headPitch = 0.0f;
    float headYaw = 0.0f;
    float arms = 0.0f;
    float elbows = 0.0f;
    float butt = 0.0f;
    float amount = 100.0f;
    float headRoll = 0.0f;
    float legTurn = 0.0f;
    float stance = 100.0f;
    float wiggle = 0.0f;
    float pin = -1.0f;
};

struct Motion {
    std::string id;
    std::vector<uint8_t> bytes;
};

struct Key {
    uint16_t room = 0u;
    int x = 0;
    int z = 0;
};

using Vec = std::array<float, 3>;

struct Skeleton {
    int count = 0;
    int parent[32] = {};
    Vec t[32] = {};
};

inline float pinOf(const Pose& p) {
    if (p.pin >= 0.0f) return p.pin;
    return (p.motion == "counter_idle" || p.motion == "counter_tease") ? 100.0f : 0.0f;
}

inline const char* renamedMotion(const std::string& id) {
    static constexpr std::pair<const char*, const char*> kRenamed[] = {
        {"table_tease", "counter_tease"},
        {"counter_idle_calm_slow", "counter_idle"},
        {"counter_idle_calm", "counter_idle"},
        {"counter_idle_slow", "counter_idle"},
    };
    for (const auto& [from, to] : kRenamed)
        if (id == from) return to;
    return nullptr;
}

inline uint32_t fnv1a32(const uint8_t* data, uint32_t size) {
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < size; ++i) h = (h ^ data[i]) * 0x01000193u;
    return h;
}

inline std::vector<std::pair<Key, Pose>> parsePosesText(const std::string& text) {
    std::vector<std::pair<Key, Pose>> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string room;
        Key key;
        Pose pose;
        int lean = 0;
        if (!(fields >> room >> key.x >> key.z >> lean >> pose.waist >> pose.sway >> pose.height >> pose.forward >>
              pose.side >> pose.turn))
            continue;
        key.room = static_cast<uint16_t>(std::strtoul(room.c_str(), nullptr, 16));
        pose.lean = (lean != 0);
        std::string motion;
        if (fields >> motion) {
            pose.motion = renamedMotion(motion) ? renamedMotion(motion) : motion;
            fields >> pose.headPitch >> pose.headYaw >> pose.arms >> pose.elbows >> pose.butt >> pose.amount;
            fields >> pose.headRoll >> pose.legTurn >> pose.stance;
            if (fields >> pose.wiggle) {
                fields >> pose.pin;
            } else {
                pose.wiggle = std::max(0.0f, pose.sway - 100.0f);
                pose.sway = 0.0f;
            }
        } else {
            pose.wiggle = std::max(0.0f, pose.sway - 100.0f);
            pose.sway = 0.0f;
        }
        out.emplace_back(key, std::move(pose));
    }
    return out;
}

inline Vec vadd(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec vsub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec vmul(const Vec& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float vdot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec vcross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float vlen(const Vec& a) { return std::sqrt(vdot(a, a)); }
inline Vec rotateVec(const gh_mot::Mat& m, const Vec& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
            m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}
inline gh_mot::Mat transposeMat(const gh_mot::Mat& m) {
    return {m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]};
}

inline gh_mot::Mat arcMat(const Vec& a, const Vec& b) {
    const float la = vlen(a), lb = vlen(b);
    if (la < 1e-6f || lb < 1e-6f) return {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const Vec u = vmul(a, 1.0f / la), w = vmul(b, 1.0f / lb);
    Vec k = vcross(u, w);
    const float s = vlen(k), c = std::clamp(vdot(u, w), -1.0f, 1.0f);
    if (s < 1e-7f) return {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    k = vmul(k, 1.0f / s);
    const float t = 1.0f - c;
    return {t * k[0] * k[0] + c,         t * k[0] * k[1] - s * k[2], t * k[0] * k[2] + s * k[1],
            t * k[0] * k[1] + s * k[2], t * k[1] * k[1] + c,         t * k[1] * k[2] - s * k[0],
            t * k[0] * k[2] - s * k[1], t * k[1] * k[2] + s * k[0], t * k[2] * k[2] + c};
}

inline gh_mot::Mat orthonormalMat(gh_mot::Mat m) {
    for (int it = 0; it < 12; ++it) {
        const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
                          m[2] * (m[3] * m[7] - m[4] * m[6]);
        if (std::fabs(det) < 1e-12f) break;
        const gh_mot::Mat cof = {m[4] * m[8] - m[5] * m[7], m[5] * m[6] - m[3] * m[8], m[3] * m[7] - m[4] * m[6],
                                 m[2] * m[7] - m[1] * m[8], m[0] * m[8] - m[2] * m[6], m[1] * m[6] - m[0] * m[7],
                                 m[1] * m[5] - m[2] * m[4], m[2] * m[3] - m[0] * m[5], m[0] * m[4] - m[1] * m[3]};
        for (int i = 0; i < 9; ++i) m[i] = 0.5f * (m[i] + cof[i] / det);
    }
    return m;
}

inline void toEulerNear(const gh_mot::Mat& r, float prev[3], bool first) {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    gh_mot::toEuler(r, x, y, z);
    if (first) {
        prev[0] = x;
        prev[1] = y;
        prev[2] = z;
        return;
    }
    constexpr float kPi = 3.14159265358979f;
    const float a[3] = {gh_mot::nearAngle(x, prev[0]), gh_mot::nearAngle(y, prev[1]), gh_mot::nearAngle(z, prev[2])};
    const float b[3] = {gh_mot::nearAngle(x + kPi, prev[0]), gh_mot::nearAngle(kPi - y, prev[1]),
                        gh_mot::nearAngle(z + kPi, prev[2])};
    float da = 0.0f, db = 0.0f;
    for (int i = 0; i < 3; ++i) {
        da += std::fabs(a[i] - prev[i]);
        db += std::fabs(b[i] - prev[i]);
    }
    for (int i = 0; i < 3; ++i) prev[i] = (db < da) ? b[i] : a[i];
}

inline Skeleton womanSkeleton() {
    static constexpr int kParents[30] = {-1, 0,  1,  2,  3,  2,  5,  5,  7,  8,  9,  2,  11, 11, 13,
                                         14, 15, 0,  17, 18, 19, 20, 17, 22, 23, 24, 4,  -1, -1, 2};
    static constexpr float kOffsets[30][3] = {
        {0, 1.125f, 0},         {0, 0.001f, 0},          {0, 0.122f, -0.004f},   {0, 0.255f, -0.0295f},
        {0, 0.067f, 0.0145f},   {-0.025f, 0.185f, -0.04f}, {-0.125f, 0.013f, 0.004f}, {-0.125f, 0.013f, 0.004f},
        {-0.245f, 0, 0},        {-0.14f, 0, 0},          {-0.112f, 0, 0},        {0.025f, 0.185f, -0.04f},
        {0.125f, 0.013f, 0.004f}, {0.125f, 0.013f, 0.004f}, {0.245f, 0, 0},      {0.14f, 0, 0},
        {0.112f, 0, 0},         {0, 0, 0},               {-0.085f, -0.125f, -0.015f}, {0, -0.435f, 0},
        {0, -0.44f, 0},         {0, -0.092f, 0.083f},    {0.085f, -0.125f, -0.015f}, {0, -0.435f, 0},
        {0, -0.44f, 0},         {0, -0.092f, 0.083f},    {0, 0.01f, 0.04f},      {0, 0, 0},
        {0, 0, 0},              {0, 0.115f, 0.05f},
    };
    Skeleton s;
    s.count = 30;
    for (int i = 0; i < 30; ++i) {
        s.parent[i] = kParents[i];
        s.t[i] = {kOffsets[i][0], kOffsets[i][1], kOffsets[i][2]};
    }
    return s;
}

inline bool armsReadable(const Skeleton& s) {
    if (s.count < 17) return false;
    static constexpr int kChains[2][6] = {{5, 6, 7, 8, 9, 10}, {11, 12, 13, 14, 15, 16}};
    for (const int* c : kChains) {
        if (s.parent[c[1]] != c[0] || s.parent[c[2]] != c[0] || s.parent[c[3]] != c[2] || s.parent[c[4]] != c[3] ||
            s.parent[c[5]] != c[4])
            return false;
        const float upper = vlen(s.t[c[3]]);
        const float lower = vlen(s.t[c[4]]) + vlen(s.t[c[5]]);
        if (upper < 0.1f || upper > 0.5f || lower < 0.1f || lower > 0.5f) return false;
    }
    return true;
}

namespace detail {

template <class F>
inline void forRecord(std::vector<uint8_t>& m, int bone, int component, F&& f) {
    if (m.size() < 8u) return;
    const uint32_t records = m[6];
    for (uint32_t i = 0; i < records && 8u + 12u * (i + 1u) <= m.size(); ++i) {
        uint8_t* r = m.data() + 8u + 12u * i;
        if (r[1] != 0xFFu && r[0] == static_cast<uint8_t>(bone) &&
            (r[1] & 0x0Fu) == static_cast<uint8_t>(component))
            f(r);
    }
}

inline float constantOf(const uint8_t* r) {
    float v = 0.0f;
    std::memcpy(&v, r + 8, 4);
    return v;
}
inline void setConstantRec(uint8_t* r, float v) { std::memcpy(r + 8, &v, 4); }
inline uint16_t* curveHeader(std::vector<uint8_t>& m, const uint8_t* r) {
    uint32_t payload = 0u;
    std::memcpy(&payload, r + 8, 4);
    return reinterpret_cast<uint16_t*>(m.data() + payload);
}

inline void shift(std::vector<uint8_t>& m, int bone, int component, float delta) {
    forRecord(m, bone, component, [&](uint8_t* r) {
        if ((r[1] & 0xF0u) == 0x00u) {
            setConstantRec(r, constantOf(r) + delta);
        } else {
            uint16_t* h = curveHeader(m, r);
            h[0] = gh_mot::floatToHalf(gh_mot::halfToFloat(h[0]) + delta);
        }
    });
}

inline void scale(std::vector<uint8_t>& m, int bone, int component, float s) {
    forRecord(m, bone, component, [&](uint8_t* r) {
        if ((r[1] & 0xF0u) != 0x10u) return;
        uint16_t* h = curveHeader(m, r);
        uint32_t payload = 0u;
        std::memcpy(&payload, r + 8, 4);
        const float pos = gh_mot::halfToFloat(h[0]);
        const float dpos = gh_mot::halfToFloat(h[1]);
        const float first = pos + dpos * static_cast<float>(m[payload + 12u + 1u]);
        h[0] = gh_mot::floatToHalf(first + s * (pos - first));
        for (int i = 1; i < 6; ++i) h[i] = gh_mot::floatToHalf(gh_mot::halfToFloat(h[i]) * s);
    });
}

inline float constant(std::vector<uint8_t>& m, int bone, int component) {
    float v = 0.0f;
    forRecord(m, bone, component, [&](uint8_t* r) {
        if ((r[1] & 0xF0u) == 0x00u) v = constantOf(r);
    });
    return v;
}

inline void setConstant(std::vector<uint8_t>& m, int bone, int component, float value) {
    forRecord(m, bone, component, [&](uint8_t* r) {
        if ((r[1] & 0xF0u) == 0x00u) setConstantRec(r, value);
    });
}

inline constexpr int kWiggleFrames = 71;
inline constexpr float kWiggle[kWiggleFrames][3] = {
    {0.0000f, 0.0000f, 0.0000f},   {0.0007f, 0.0002f, 0.0002f},   {0.0008f, -0.0004f, 0.0003f},
    {0.0004f, -0.0017f, 0.0003f},  {-0.0003f, -0.0035f, 0.0004f}, {-0.0012f, -0.0057f, 0.0003f},
    {-0.0023f, -0.0081f, 0.0003f}, {-0.0035f, -0.0106f, 0.0002f}, {-0.0046f, -0.0131f, 0.0002f},
    {-0.0056f, -0.0155f, 0.0001f}, {-0.0064f, -0.0175f, 0.0000f}, {-0.0070f, -0.0194f, -0.0000f},
    {-0.0076f, -0.0214f, -0.0001f}, {-0.0082f, -0.0235f, -0.0002f}, {-0.0087f, -0.0256f, -0.0002f},
    {-0.0093f, -0.0278f, -0.0003f}, {-0.0099f, -0.0298f, -0.0005f}, {-0.0104f, -0.0319f, -0.0006f},
    {-0.0110f, -0.0337f, -0.0007f}, {-0.0116f, -0.0355f, -0.0008f}, {-0.0121f, -0.0370f, -0.0009f},
    {-0.0126f, -0.0383f, -0.0010f}, {-0.0132f, -0.0394f, -0.0010f}, {-0.0138f, -0.0402f, -0.0011f},
    {-0.0144f, -0.0409f, -0.0011f}, {-0.0151f, -0.0414f, -0.0012f}, {-0.0157f, -0.0417f, -0.0012f},
    {-0.0162f, -0.0419f, -0.0013f}, {-0.0167f, -0.0420f, -0.0014f}, {-0.0171f, -0.0421f, -0.0015f},
    {-0.0173f, -0.0421f, -0.0016f}, {-0.0174f, -0.0422f, -0.0017f}, {-0.0172f, -0.0421f, -0.0019f},
    {-0.0167f, -0.0420f, -0.0021f}, {-0.0160f, -0.0418f, -0.0024f}, {-0.0152f, -0.0415f, -0.0026f},
    {-0.0143f, -0.0412f, -0.0029f}, {-0.0134f, -0.0408f, -0.0032f}, {-0.0127f, -0.0404f, -0.0035f},
    {-0.0121f, -0.0400f, -0.0038f}, {-0.0119f, -0.0396f, -0.0040f}, {-0.0119f, -0.0392f, -0.0043f},
    {-0.0125f, -0.0388f, -0.0045f}, {-0.0138f, -0.0386f, -0.0047f}, {-0.0158f, -0.0385f, -0.0049f},
    {-0.0185f, -0.0385f, -0.0051f}, {-0.0215f, -0.0385f, -0.0053f}, {-0.0246f, -0.0384f, -0.0055f},
    {-0.0276f, -0.0383f, -0.0057f}, {-0.0303f, -0.0379f, -0.0058f}, {-0.0323f, -0.0374f, -0.0058f},
    {-0.0336f, -0.0365f, -0.0058f}, {-0.0337f, -0.0353f, -0.0057f}, {-0.0331f, -0.0338f, -0.0055f},
    {-0.0321f, -0.0321f, -0.0053f}, {-0.0307f, -0.0301f, -0.0050f}, {-0.0291f, -0.0280f, -0.0047f},
    {-0.0272f, -0.0257f, -0.0044f}, {-0.0251f, -0.0233f, -0.0041f}, {-0.0229f, -0.0209f, -0.0037f},
    {-0.0205f, -0.0184f, -0.0033f}, {-0.0181f, -0.0160f, -0.0030f}, {-0.0156f, -0.0136f, -0.0026f},
    {-0.0132f, -0.0112f, -0.0022f}, {-0.0108f, -0.0090f, -0.0018f}, {-0.0085f, -0.0069f, -0.0015f},
    {-0.0063f, -0.0050f, -0.0011f}, {-0.0044f, -0.0034f, -0.0008f}, {-0.0026f, -0.0019f, -0.0005f},
    {-0.0012f, -0.0008f, -0.0002f}, {0.0000f, 0.0000f, 0.0000f},
};

inline std::vector<float> wiggleCurve(int frames, int component, float scale) {
    const int cycles = std::max(1, static_cast<int>(std::lround(static_cast<float>(frames) / static_cast<float>(kWiggleFrames))));
    std::vector<float> v(static_cast<size_t>(std::max(frames, 1)));
    for (int f = 0; f < frames; ++f) {
        const float t = std::fmod(static_cast<float>(f * cycles * kWiggleFrames) / static_cast<float>(frames),
                                  static_cast<float>(kWiggleFrames));
        const int i = static_cast<int>(t);
        const int j = (i + 1) % kWiggleFrames;
        const float a = t - static_cast<float>(i);
        v[static_cast<size_t>(f)] = ((1.0f - a) * kWiggle[i][component] + a * kWiggle[j][component]) * scale;
    }
    return v;
}

}  // namespace detail

inline bool pinHands(std::vector<uint8_t>& m, const Skeleton& sk, float strength) {
    std::vector<gh_mot::Rec> recs;
    if (!gh_mot::parse(m, recs) || !armsReadable(sk)) return false;
    uint16_t frames = 0u;
    std::memcpy(&frames, m.data() + 4, 2);
    const uint8_t loop = m[7];
    if (frames < 2u) return false;
    const int n = std::min(sk.count, 32);
    const gh_mot::Rec* chan[32][6] = {};
    for (const gh_mot::Rec& r : recs)
        if (r.bone < n && (r.channel & 0x0Fu) < 6u) chan[r.bone][r.channel & 0x0Fu] = &r;
    const auto at = [&](int bone, int c, int f, float fallback) {
        return chan[bone][c] ? gh_mot::sample(*chan[bone][c], static_cast<float>(f)) : fallback;
    };

    struct Side {
        int clav, twin, upper, elbow, twist, hand;
    };
    const Side sides[2] = {{5, 6, 7, 8, 9, 10}, {11, 12, 13, 14, 15, 16}};
    std::vector<std::array<gh_mot::Mat, 32>> L(frames), W(frames);
    std::vector<std::array<Vec, 32>> P(frames);
    for (int f = 0; f < static_cast<int>(frames); ++f) {
        const size_t fi = static_cast<size_t>(f);
        for (int i = 0; i < n; ++i) {
            L[fi][static_cast<size_t>(i)] = gh_mot::euler(at(i, 3, f, 0.0f), at(i, 4, f, 0.0f), at(i, 5, f, 0.0f));
            const int pa = sk.parent[i];
            const Vec t = (i == 0) ? Vec{at(0, 0, f, sk.t[0][0]), at(0, 1, f, sk.t[0][1]), at(0, 2, f, sk.t[0][2])} : sk.t[i];
            if (pa < 0 || pa >= i) {
                W[fi][static_cast<size_t>(i)] = L[fi][static_cast<size_t>(i)];
                P[fi][static_cast<size_t>(i)] = t;
            } else {
                W[fi][static_cast<size_t>(i)] = gh_mot::mul(W[fi][static_cast<size_t>(pa)], L[fi][static_cast<size_t>(i)]);
                P[fi][static_cast<size_t>(i)] = vadd(P[fi][static_cast<size_t>(pa)], rotateVec(W[fi][static_cast<size_t>(pa)], t));
            }
        }
    }

    std::vector<std::array<gh_mot::Mat, 4>> out[2] = {std::vector<std::array<gh_mot::Mat, 4>>(frames),
                                                      std::vector<std::array<gh_mot::Mat, 4>>(frames)};
    for (int s = 0; s < 2; ++s) {
        const Side& sd = sides[s];
        Vec meanPos{};
        gh_mot::Mat sumRot{};
        for (int f = 0; f < static_cast<int>(frames); ++f) {
            const size_t fi = static_cast<size_t>(f);
            meanPos = vadd(meanPos, P[fi][static_cast<size_t>(sd.hand)]);
            for (int i = 0; i < 9; ++i) sumRot[static_cast<size_t>(i)] += W[fi][static_cast<size_t>(sd.hand)][static_cast<size_t>(i)];
        }
        meanPos = vmul(meanPos, 1.0f / static_cast<float>(frames));
        const gh_mot::Mat meanRot = orthonormalMat(sumRot);
        Vec pole{0.0f, 0.0f, 0.0f};
        for (int f = 0; f < static_cast<int>(frames); ++f) {
            const size_t fi = static_cast<size_t>(f);
            const Vec S = P[fi][static_cast<size_t>(sd.upper)];
            const Vec E = P[fi][static_cast<size_t>(sd.elbow)];
            const Vec H = P[fi][static_cast<size_t>(sd.hand)];
            const Vec T = vadd(H, vmul(vsub(meanPos, H), strength));
            gh_mot::Mat blend{};
            for (int i = 0; i < 9; ++i)
                blend[static_cast<size_t>(i)] =
                    W[fi][static_cast<size_t>(sd.hand)][static_cast<size_t>(i)] +
                    strength * (meanRot[static_cast<size_t>(i)] - W[fi][static_cast<size_t>(sd.hand)][static_cast<size_t>(i)]);
            const gh_mot::Mat handRot = orthonormalMat(blend);
            const float a = vlen(vsub(E, S)), b = vlen(vsub(H, E));
            Vec st = vsub(T, S);
            float d = vlen(st);
            const float dmin = std::fabs(a - b) + 1e-4f, dmax = a + b - 1e-4f;
            if (d < 1e-6f) {
                st = vsub(H, S);
                d = vlen(st);
            }
            const Vec u = vmul(st, 1.0f / std::max(d, 1e-6f));
            d = std::clamp(d, dmin, dmax);
            Vec v = vsub(vsub(E, S), vmul(u, vdot(vsub(E, S), u)));
            if (vlen(v) > 1e-5f)
                pole = vmul(v, 1.0f / vlen(v));
            else if (vlen(pole) < 0.5f)
                pole = vmul(vcross(u, Vec{0.0f, 1.0f, 0.0f}), 1.0f / std::max(vlen(vcross(u, Vec{0.0f, 1.0f, 0.0f})), 1e-6f));
            const float along = (a * a + d * d - b * b) / (2.0f * d);
            const float outLen = std::sqrt(std::max(0.0f, a * a - along * along));
            const Vec E2 = vadd(S, vadd(vmul(u, along), vmul(pole, outLen)));
            const Vec T2 = vadd(S, vmul(u, d));
            const gh_mot::Mat q1 = arcMat(vsub(E, S), vsub(E2, S));
            const Vec H1 = vadd(S, rotateVec(q1, vsub(H, S)));
            const gh_mot::Mat q2 = arcMat(vsub(H1, E2), vsub(T2, E2));
            const gh_mot::Mat Wc = W[fi][static_cast<size_t>(sd.clav)];
            const gh_mot::Mat Wu = gh_mot::mul(q1, W[fi][static_cast<size_t>(sd.upper)]);
            const gh_mot::Mat Wt = gh_mot::mul(q1, W[fi][static_cast<size_t>(sd.twin)]);
            const gh_mot::Mat We = gh_mot::mul(q2, gh_mot::mul(q1, W[fi][static_cast<size_t>(sd.elbow)]));
            const gh_mot::Mat Wtw = gh_mot::mul(We, L[fi][static_cast<size_t>(sd.twist)]);
            out[s][fi][0] = gh_mot::mul(transposeMat(Wc), Wt);
            out[s][fi][1] = gh_mot::mul(transposeMat(Wc), Wu);
            out[s][fi][2] = gh_mot::mul(transposeMat(Wu), We);
            out[s][fi][3] = gh_mot::mul(transposeMat(Wtw), handRot);
        }
    }

    std::vector<std::vector<float>> curves;
    std::vector<uint8_t> bonesOut;
    for (int s = 0; s < 2; ++s) {
        for (int k = 0; k < 4; ++k) {
            std::vector<float> xs(frames), ys(frames), zs(frames);
            float prev[3] = {};
            for (int f = 0; f < static_cast<int>(frames); ++f) {
                const size_t fi = static_cast<size_t>(f);
                toEulerNear(out[s][fi][static_cast<size_t>(k)], prev, f == 0);
                xs[fi] = prev[0];
                ys[fi] = prev[1];
                zs[fi] = prev[2];
            }
            curves.push_back(std::move(xs));
            curves.push_back(std::move(ys));
            curves.push_back(std::move(zs));
            const int bone = (k == 0) ? sides[s].twin : (k == 1) ? sides[s].upper : (k == 2) ? sides[s].elbow : sides[s].hand;
            bonesOut.push_back(static_cast<uint8_t>(bone));
        }
    }
    const auto solved = [&](uint8_t bone) {
        return std::find(bonesOut.begin(), bonesOut.end(), bone) != bonesOut.end();
    };
    for (int every : {4, 5, 6, 8, 10, 13, 16, 22, 30}) {
        std::vector<gh_mot::Rec> res;
        bool placed[8] = {};
        for (const gh_mot::Rec& r : recs) {
            const int c = r.channel & 0x0Fu;
            if (solved(r.bone) && c >= 3 && c <= 5) {
                const int idx = static_cast<int>(std::find(bonesOut.begin(), bonesOut.end(), r.bone) - bonesOut.begin());
                if (!placed[idx]) {
                    for (int cc = 0; cc < 3; ++cc)
                        res.push_back(gh_mot::encode(r.bone, static_cast<uint8_t>(3 + cc),
                                                     curves[static_cast<size_t>(idx * 3 + cc)], every));
                    placed[idx] = true;
                }
                continue;
            }
            res.push_back(r);
        }
        for (int idx = 0; idx < 8; ++idx)
            if (!placed[idx])
                for (int cc = 0; cc < 3; ++cc)
                    res.push_back(gh_mot::encode(bonesOut[static_cast<size_t>(idx)], static_cast<uint8_t>(3 + cc),
                                                 curves[static_cast<size_t>(idx * 3 + cc)], every));
        if (res.size() >= 254u) return false;
        std::vector<uint8_t> candidate = gh_mot::serialize(frames, loop, res);
        if (candidate.size() <= kSlotSize || every == 30) {
            m = std::move(candidate);
            return true;
        }
    }
    return false;
}

inline std::vector<uint8_t> buildLeanMotion(const std::vector<Motion>& motions, const Pose& p,
                                            const Skeleton* skeleton = nullptr) {
    const Motion* mo = nullptr;
    for (const Motion& item : motions)
        if (item.id == p.motion) {
            mo = &item;
            break;
        }
    if (!mo && !motions.empty()) mo = &motions.front();
    if (!mo) return {};

    std::vector<uint8_t> m = mo->bytes;
    const float amount = p.amount / 100.0f;
    for (int bone : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 26, 29})
        for (int c = 3; c <= 5; ++c) detail::scale(m, bone, c, amount);
    for (int c = 0; c <= 2; ++c) detail::scale(m, 0, c, amount);
    detail::shift(m, 17, 3, p.butt * kDeg);
    detail::shift(m, 1, 3, p.waist * kDeg);

    uint16_t frames = 1u;
    std::memcpy(&frames, m.data() + 4, 2);
    for (int c = 0; c < 3; ++c) gh_mot::addCurve(m, 17, 3 + c, detail::wiggleCurve(frames, c, p.wiggle / 100.0f));
    std::vector<float> side = detail::wiggleCurve(frames, 1, -(p.sway / 100.0f) * 0.02f / 0.0211f);
    for (float& x : side) x -= (p.sway / 100.0f) * 0.02f;
    gh_mot::addCurve(m, 0, 0, side);

    const float a = p.turn * kDeg;
    detail::shift(m, 0, 4, a);
    const float stance = p.stance / 100.0f;
    for (int bone : {20, 24}) {
        const float place = a + p.legTurn * kDeg;
        const float ca = std::cos(place), sa = std::sin(place);
        const float x = detail::constant(m, bone, 0) * stance;
        const float z = detail::constant(m, bone, 2);
        detail::setConstant(m, bone, 0, x * ca + z * sa);
        detail::setConstant(m, bone, 2, -x * sa + z * ca);
        detail::shift(m, bone, 4, a);
    }
    for (int bone : {0, 20, 24}) {
        detail::shift(m, bone, 1, p.height);
        detail::shift(m, bone, 2, p.forward);
        detail::shift(m, bone, 0, p.side);
    }

    gh_mot::preRotate(m, 4,
                      {gh_mot::mul(gh_mot::rotY(p.headYaw * kDeg),
                                   gh_mot::mul(gh_mot::rotX(p.headPitch * kDeg), gh_mot::rotZ(p.headRoll * kDeg)))});
    for (int bone : {6, 7, 12, 13}) gh_mot::preRotate(m, bone, {gh_mot::rotX(-p.arms * kDeg)});
    gh_mot::preRotate(m, 8, {gh_mot::rotY(p.elbows * kDeg)});
    gh_mot::preRotate(m, 14, {gh_mot::rotY(-p.elbows * kDeg)});

    const float pin = std::clamp(pinOf(p), 0.0f, 100.0f) / 100.0f;
    if (pin > 0.0f && skeleton) pinHands(m, *skeleton, pin);
    return m;
}

inline std::vector<uint8_t> tableLayout(const std::vector<uint8_t>& m) {
    if (m.size() < 8u) return {};
    const uint32_t n = m[6];
    std::vector<uint8_t> t(m.begin() + 4, m.begin() + std::min<size_t>(m.size(), 8u + 12u * n));
    for (uint32_t i = 0; i < n && 4u + 12u * i + 12u <= t.size(); ++i)
        if ((t[4u + 12u * i + 1u] & 0xF0u) == 0x00u)
            std::fill(t.begin() + 4u + 12u * i + 8u, t.begin() + 4u + 12u * i + 12u, static_cast<uint8_t>(0u));
    return t;
}

}  // namespace gh_npc_poses_mod
