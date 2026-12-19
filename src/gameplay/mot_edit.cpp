#include "mot_edit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace gh_mot {

float halfToFloat(uint16_t v) {
    const int expo = (v >> 9) & 0x3F;
    const int mant = v & 0x1FF;
    if (expo == 0 && mant == 0) return 0.0f;
    const float value = std::ldexp(1.0f + mant / 512.0f, expo - 47);
    return (v & 0x8000u) ? -value : value;
}

uint16_t floatToHalf(float x) {
    if (x == 0.0f || !std::isfinite(x)) return 0u;
    const uint16_t sign = x < 0.0f ? 0x8000u : 0u;
    const float a = std::fabs(x);
    int e = static_cast<int>(std::floor(std::log2(a)));
    int m = static_cast<int>(std::lround((a / std::ldexp(1.0f, e) - 1.0f) * 512.0f));
    if (m >= 512) {
        m = 0;
        ++e;
    }
    const int expo = std::clamp(e + 47, 1, 62);
    return static_cast<uint16_t>(sign | (expo << 9) | (m & 0x1FF));
}

uint32_t motionLength(const uint8_t* m, uint32_t available) {
    if (!m || available < 8u || std::memcmp(m, "mtb3", 4) != 0) return 0u;
    const uint32_t records = m[6];
    uint32_t end = 8u + 12u * records;
    if (end > available) return 0u;
    for (uint32_t i = 0; i < records; ++i) {
        const uint8_t* r = m + 8u + 12u * i;
        uint16_t count = 0;
        uint32_t payload = 0;
        std::memcpy(&count, r + 2u, 2);
        std::memcpy(&payload, r + 8u, 4);
        if (r[1] != 0xFFu && (r[1] & 0xF0u) == 0x10u) end = std::max(end, payload + 12u + 4u * count);
    }
    return end <= available ? end : 0u;
}

bool parse(const std::vector<uint8_t>& m, std::vector<Rec>& recs) {
    if (m.size() < 8u) return false;
    const uint32_t n = m[6];
    if (8u + 12u * n > m.size()) return false;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* r = m.data() + 8u + 12u * i;
        if (r[1] == 0xFFu) continue;
        Rec rec;
        rec.bone = r[0];
        rec.channel = r[1];
        std::memcpy(&rec.count, r + 2u, 2);
        std::memcpy(&rec.flags, r + 4u, 4);
        uint32_t payload = 0;
        std::memcpy(&payload, r + 8u, 4);
        if ((r[1] & 0xF0u) == 0x10u) {
            const uint32_t size = 12u + 4u * rec.count;
            if (static_cast<size_t>(payload) + size > m.size()) return false;
            rec.block.assign(m.begin() + payload, m.begin() + payload + size);
        } else {
            std::memcpy(&rec.constant, &payload, 4);
        }
        recs.push_back(std::move(rec));
    }
    return true;
}

std::vector<uint8_t> serialize(uint16_t frames, uint8_t loop, const std::vector<Rec>& recs) {
    const uint32_t n = static_cast<uint32_t>(recs.size()) + 1u;
    std::vector<uint8_t> out(8u + 12u * n, 0u);
    std::memcpy(out.data(), "mtb3", 4);
    std::memcpy(out.data() + 4u, &frames, 2);
    out[6] = static_cast<uint8_t>(n);
    out[7] = loop;
    for (size_t i = 0; i < recs.size(); ++i) {
        const Rec& rec = recs[i];
        out[8u + 12u * i] = rec.bone;
        out[8u + 12u * i + 1u] = rec.channel;
        std::memcpy(out.data() + 8u + 12u * i + 2u, &rec.count, 2);
        std::memcpy(out.data() + 8u + 12u * i + 4u, &rec.flags, 4);
        uint32_t payload = 0;
        if ((rec.channel & 0xF0u) == 0x10u) {
            payload = static_cast<uint32_t>(out.size());
            out.insert(out.end(), rec.block.begin(), rec.block.end());
            std::memcpy(out.data() + 8u + 12u * i + 8u, &payload, 4);
        } else {
            std::memcpy(&payload, &rec.constant, 4);
            std::memcpy(out.data() + 8u + 12u * i + 8u, &payload, 4);
        }
    }
    uint8_t* end = out.data() + 8u + 12u * recs.size();
    end[0] = 127u;
    end[1] = 0xFFu;
    end[2] = 0xFFu;
    end[3] = 0xFFu;
    return out;
}

namespace {

float hermite(float p0, float m0, float p1, float m1, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * p0 + (t3 - 2.0f * t2 + t) * m0 + (-2.0f * t3 + 3.0f * t2) * p1 +
           (t3 - t2) * m1;
}

uint16_t halfAtMost(float x) {
    uint16_t h = floatToHalf(x);
    for (int i = 0; i < 8 && halfToFloat(h) > x; ++i)
        h = floatToHalf(x - std::fabs(x) * 0.004f * static_cast<float>(i + 1) - 1e-6f);
    return h;
}

void computeRange(float lo, float hi, uint16_t& posBits, uint16_t& deltaBits) {
    posBits = halfAtMost(lo);
    const float pos = halfToFloat(posBits);
    deltaBits = 0u;
    if (hi - pos <= 1e-7f) return;
    float d = (hi - pos) / 255.0f;
    for (int i = 0; i < 16; ++i) {
        deltaBits = floatToHalf(d);
        if (pos + halfToFloat(deltaBits) * 255.0f >= hi) break;
        d *= 1.004f;
    }
}

uint8_t quantizeStep(float v, uint16_t posBits, uint16_t deltaBits) {
    const float pos = halfToFloat(posBits);
    const float d = halfToFloat(deltaBits);
    if (d == 0.0f) return 0u;
    return static_cast<uint8_t>(std::clamp(std::lround((v - pos) / d), 0L, 255L));
}

}  // namespace

float sample(const Rec& rec, float t) {
    if ((rec.channel & 0xF0u) != 0x10u || rec.block.size() < 12u) return rec.constant;
    uint16_t h[6];
    std::memcpy(h, rec.block.data(), sizeof(h));
    const float pos = halfToFloat(h[0]), dpos = halfToFloat(h[1]);
    const float t0 = halfToFloat(h[2]), dt0 = halfToFloat(h[3]);
    const float t1 = halfToFloat(h[4]), dt1 = halfToFloat(h[5]);
    int frame = 0, prevFrame = 0;
    float prevV = 0.0f, prevOut = 0.0f;
    for (uint16_t k = 0; k < rec.count; ++k) {
        const size_t off = 12u + 4u * static_cast<size_t>(k);
        if (off + 4u > rec.block.size()) break;
        const uint8_t* key = rec.block.data() + off;
        frame += key[0];
        const float v = pos + dpos * key[1];
        const float in = t0 + dt0 * key[2];
        const float out = t1 + dt1 * key[3];
        if (k == 0u && t < static_cast<float>(frame)) return v;
        if (k > 0u && t < static_cast<float>(frame)) {
            return frame == prevFrame
                       ? v
                       : hermite(prevV, prevOut, v, in,
                                 (t - static_cast<float>(prevFrame)) / static_cast<float>(frame - prevFrame));
        }
        prevFrame = frame;
        prevV = v;
        prevOut = out;
    }
    return prevV;
}

Rec encode(uint8_t bone, uint8_t component, const std::vector<float>& v, int every, bool loop,
           const std::vector<float>* inSlopes, const std::vector<float>* outSlopes) {
    Rec rec;
    rec.bone = bone;
    rec.channel = static_cast<uint8_t>(0x10u | component);
    const int n = static_cast<int>(v.size());
    if (n <= 0) return rec;
    std::vector<int> frames;
    if (every <= 0) every = std::max(3, n / 24);
    for (int f = 0; f < n - 1; f += every) frames.push_back(f);
    frames.push_back(n - 1);

    std::vector<float> vals, ins, outs;
    vals.reserve(frames.size());
    ins.reserve(frames.size());
    outs.reserve(frames.size());
    for (size_t i = 0; i < frames.size(); ++i) {
        const int f = frames[i];
        const float slope =
            loop ? 0.5f * (v[static_cast<size_t>((f + 1) % n)] - v[static_cast<size_t>((f - 1 + n) % n)])
                 : (f == 0 ? v[static_cast<size_t>(std::min(1, n - 1))] - v[0]
                           : (f == n - 1 ? v[static_cast<size_t>(n - 1)] - v[static_cast<size_t>(n - 2)]
                                         : 0.5f * (v[static_cast<size_t>(f + 1)] - v[static_cast<size_t>(f - 1)])));
        const int lin = i > 0 ? f - frames[i - 1] : 1;
        const int lout = i + 1 < frames.size() ? frames[i + 1] - f : 1;
        const bool given = every == 1 && inSlopes && outSlopes && static_cast<int>(inSlopes->size()) == n &&
                           static_cast<int>(outSlopes->size()) == n;
        vals.push_back(v[static_cast<size_t>(f)]);
        ins.push_back(given ? (*inSlopes)[static_cast<size_t>(f)] : slope * static_cast<float>(lin));
        outs.push_back(given ? (*outSlopes)[static_cast<size_t>(f)] : slope * static_cast<float>(lout));
    }

    uint16_t h[6];
    computeRange(*std::min_element(vals.begin(), vals.end()), *std::max_element(vals.begin(), vals.end()), h[0], h[1]);
    computeRange(*std::min_element(ins.begin(), ins.end()), *std::max_element(ins.begin(), ins.end()), h[2], h[3]);
    computeRange(*std::min_element(outs.begin(), outs.end()), *std::max_element(outs.begin(), outs.end()), h[4], h[5]);
    rec.block.resize(12u);
    std::memcpy(rec.block.data(), h, sizeof(h));
    int prev = 0;
    for (size_t i = 0; i < frames.size(); ++i) {
        rec.block.push_back(static_cast<uint8_t>(frames[i] - prev));
        rec.block.push_back(quantizeStep(vals[i], h[0], h[1]));
        rec.block.push_back(quantizeStep(ins[i], h[2], h[3]));
        rec.block.push_back(quantizeStep(outs[i], h[4], h[5]));
        prev = frames[i];
    }
    rec.count = static_cast<uint16_t>(frames.size());
    return rec;
}

void addCurve(std::vector<uint8_t>& m, int bone, int component, const std::vector<float>& delta, int every) {
    if (delta.empty()) return;
    std::vector<Rec> recs;
    if (!parse(m, recs)) return;
    uint16_t frames = 0;
    std::memcpy(&frames, m.data() + 4u, 2);
    const uint8_t loop = m[7];
    const Rec* own = nullptr;
    size_t where = recs.size();
    for (size_t i = 0; i < recs.size(); ++i) {
        if (recs[i].bone == static_cast<uint8_t>(bone)) {
            if (where == recs.size()) where = i;
            if ((recs[i].channel & 0x0Fu) == static_cast<uint32_t>(component)) {
                own = &recs[i];
                where = i;
            }
        }
    }
    std::vector<float> v(frames);
    for (int f = 0; f < frames; ++f) {
        v[static_cast<size_t>(f)] =
            (own ? sample(*own, static_cast<float>(f)) : 0.0f) + delta[static_cast<size_t>(f) % delta.size()];
    }
    std::vector<Rec> out;
    out.reserve(recs.size() + 1u);
    for (size_t i = 0; i < recs.size(); ++i) {
        if (i == where) out.push_back(encode(static_cast<uint8_t>(bone), static_cast<uint8_t>(component), v, every, loop != 0));
        if (&recs[i] != own) out.push_back(recs[i]);
    }
    if (where == recs.size())
        out.push_back(encode(static_cast<uint8_t>(bone), static_cast<uint8_t>(component), v, every, loop != 0));
    if (out.size() < 254u) m = serialize(frames, loop, out);
}

Mat mul(const Mat& a, const Mat& b) {
    Mat r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    return r;
}

Mat rotX(float a) {
    const float c = std::cos(a), s = std::sin(a);
    return {1.0f, 0.0f, 0.0f, 0.0f, c, -s, 0.0f, s, c};
}

Mat rotY(float a) {
    const float c = std::cos(a), s = std::sin(a);
    return {c, 0.0f, s, 0.0f, 1.0f, 0.0f, -s, 0.0f, c};
}

Mat rotZ(float a) {
    const float c = std::cos(a), s = std::sin(a);
    return {c, -s, 0.0f, s, c, 0.0f, 0.0f, 0.0f, 1.0f};
}

Mat euler(float x, float y, float z) { return mul(rotZ(z), mul(rotY(y), rotX(x))); }

void toEuler(const Mat& r, float& x, float& y, float& z) {
    y = std::asin(std::clamp(-r[6], -1.0f, 1.0f));
    x = std::atan2(r[7], r[8]);
    z = std::atan2(r[3], r[0]);
}

float nearAngle(float a, float ref) {
    constexpr float kTau = 6.28318530718f;
    constexpr float kPi = 3.14159265f;
    while (a - ref > kPi) a -= kTau;
    while (a - ref < -kPi) a += kTau;
    return a;
}

void preRotate(std::vector<uint8_t>& m, int bone, const std::vector<Mat>& pre, int every, const std::vector<Mat>& post) {
    std::vector<Rec> recs;
    if ((pre.empty() && post.empty()) || !parse(m, recs)) return;
    const Mat identity = rotX(0.0f);
    uint16_t frames = 0;
    std::memcpy(&frames, m.data() + 4u, 2);
    const uint8_t loop = m[7];
    if (frames == 0u) return;

    const Rec* comp[3] = {};
    for (const Rec& r : recs) {
        if (r.bone == bone && (r.channel & 0x0Fu) >= 3u && (r.channel & 0x0Fu) <= 5u)
            comp[(r.channel & 0x0Fu) - 3u] = &r;
    }

    std::vector<std::array<std::array<float, 3>, 2>> cand(frames);
    std::vector<int> nearest(frames);
    for (int f = 0; f < frames; ++f) {
        float a[3];
        for (int c = 0; c < 3; ++c) a[c] = comp[c] ? sample(*comp[c], static_cast<float>(f)) : 0.0f;
        Mat r = mul(pre.empty() ? identity : pre[std::min<size_t>(static_cast<size_t>(f), pre.size() - 1u)],
                    euler(a[0], a[1], a[2]));
        if (!post.empty()) r = mul(r, post[std::min<size_t>(static_cast<size_t>(f), post.size() - 1u)]);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        toEuler(r, x, y, z);
        constexpr float kPi = 3.14159265358979f;
        cand[static_cast<size_t>(f)][0] = {nearAngle(x, a[0]), nearAngle(y, a[1]), nearAngle(z, a[2])};
        cand[static_cast<size_t>(f)][1] = {nearAngle(x + kPi, a[0]), nearAngle(kPi - y, a[1]), nearAngle(z + kPi, a[2])};
        float d[2];
        for (int k = 0; k < 2; ++k) {
            d[k] = std::fabs(cand[static_cast<size_t>(f)][k][0] - a[0]) +
                   std::fabs(cand[static_cast<size_t>(f)][k][1] - a[1]) +
                   std::fabs(cand[static_cast<size_t>(f)][k][2] - a[2]);
        }
        nearest[static_cast<size_t>(f)] = d[1] < d[0] ? 1 : 0;
    }

    const auto stepCost = [&](int f, int k, int j) {
        float t = 0.0f;
        for (int c = 0; c < 3; ++c)
            t += std::fabs(cand[static_cast<size_t>(f)][k][c] - cand[static_cast<size_t>(f - 1)][j][c]);
        return t;
    };
    std::vector<std::array<float, 2>> cost(frames);
    std::vector<std::array<int, 2>> from(frames);
    for (int k = 0; k < 2; ++k) cost[0][k] = k == nearest[0] ? 0.0f : 1e30f;
    for (int f = 1; f < frames; ++f) {
        for (int k = 0; k < 2; ++k) {
            const float c0 = cost[static_cast<size_t>(f - 1)][0] + stepCost(f, k, 0);
            const float c1 = cost[static_cast<size_t>(f - 1)][1] + stepCost(f, k, 1);
            cost[static_cast<size_t>(f)][k] = std::min(c0, c1);
            from[static_cast<size_t>(f)][k] = c1 < c0 ? 1 : 0;
        }
    }

    std::vector<float> xs(frames), ys(frames), zs(frames);
    for (int f = frames - 1, k = nearest[static_cast<size_t>(frames - 1)]; f >= 0;
         k = f > 0 ? from[static_cast<size_t>(f)][k] : k, --f) {
        xs[static_cast<size_t>(f)] = cand[static_cast<size_t>(f)][k][0];
        ys[static_cast<size_t>(f)] = cand[static_cast<size_t>(f)][k][1];
        zs[static_cast<size_t>(f)] = cand[static_cast<size_t>(f)][k][2];
    }

    const auto newAt = [&](float t, int fp, const float* ref, float out[3]) {
        float a[3];
        for (int c = 0; c < 3; ++c) a[c] = comp[c] ? sample(*comp[c], t) : 0.0f;
        const size_t pi_ = static_cast<size_t>(std::clamp(fp, 0, frames - 1));
        Mat r = mul(pre.empty() ? identity : pre[std::min(pi_, pre.size() - 1u)], euler(a[0], a[1], a[2]));
        if (!post.empty()) r = mul(r, post[std::min(pi_, post.size() - 1u)]);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        toEuler(r, x, y, z);
        constexpr float kPi = 3.14159265358979f;
        const float p[3] = {nearAngle(x, ref[0]), nearAngle(y, ref[1]), nearAngle(z, ref[2])};
        const float q[3] = {nearAngle(x + kPi, ref[0]), nearAngle(kPi - y, ref[1]), nearAngle(z + kPi, ref[2])};
        const float dp = std::fabs(p[0] - ref[0]) + std::fabs(p[1] - ref[1]) + std::fabs(p[2] - ref[2]);
        const float dq = std::fabs(q[0] - ref[0]) + std::fabs(q[1] - ref[1]) + std::fabs(q[2] - ref[2]);
        const float* pick = dq < dp ? q : p;
        for (int c = 0; c < 3; ++c) out[c] = pick[c];
    };

    std::vector<float> slope[3], ins[3], outs[3];
    for (int c = 0; c < 3; ++c) {
        slope[c].resize(frames);
        ins[c].resize(frames);
        outs[c].resize(frames);
    }
    for (int f = 0; f < frames; ++f) {
        const float ref[3] = {xs[static_cast<size_t>(f)], ys[static_cast<size_t>(f)], zs[static_cast<size_t>(f)]};
        const float t0 = std::max(0.0f, static_cast<float>(f) - 0.5f);
        const float t1 = std::min(static_cast<float>(frames) - 1.0f, static_cast<float>(f) + 0.5f);
        float lo[3], hi[3], pl[3], pr[3];
        newAt(t0, f, ref, lo);
        newAt(t1, f, ref, hi);
        const int f0 = std::max(0, f - 1);
        const int f1 = std::min(frames - 1, f + 1);
        newAt(static_cast<float>(f), f0, ref, pl);
        newAt(static_cast<float>(f), f1, ref, pr);
        for (int c = 0; c < 3; ++c) {
            slope[c][static_cast<size_t>(f)] =
                (t1 > t0 ? (hi[c] - lo[c]) / (t1 - t0) : 0.0f) +
                (f1 > f0 ? (pr[c] - pl[c]) / static_cast<float>(f1 - f0) : 0.0f);
        }
    }
    for (int c = 0; c < 3; ++c) {
        ins[c] = slope[c];
        outs[c] = slope[c];
    }
    for (int f = 0; f + 1 < frames; ++f) {
        const size_t fi = static_cast<size_t>(f);
        const float ref[3] = {0.5f * (xs[fi] + xs[fi + 1]), 0.5f * (ys[fi] + ys[fi + 1]), 0.5f * (zs[fi] + zs[fi + 1])};
        float m0[3], m1[3];
        newAt(static_cast<float>(f) + 0.5f, f, ref, m0);
        newAt(static_cast<float>(f) + 0.5f, f + 1, ref, m1);
        for (int c = 0; c < 3; ++c) {
            const float e = 0.5f * (m0[c] + m1[c]) - ref[c];
            const float d = 0.5f * (8.0f * e - slope[c][fi] + slope[c][fi + 1]);
            outs[c][fi] = slope[c][fi] + d;
            ins[c][fi + 1] = slope[c][fi + 1] - d;
        }
    }

    std::vector<Rec> out;
    out.reserve(recs.size() + 3u);
    bool placed = false;
    const auto place = [&] {
        out.push_back(encode(static_cast<uint8_t>(bone), 3u, xs, every, loop != 0, &ins[0], &outs[0]));
        out.push_back(encode(static_cast<uint8_t>(bone), 4u, ys, every, loop != 0, &ins[1], &outs[1]));
        out.push_back(encode(static_cast<uint8_t>(bone), 5u, zs, every, loop != 0, &ins[2], &outs[2]));
        placed = true;
    };
    const bool hasRotation = comp[0] != nullptr || comp[1] != nullptr || comp[2] != nullptr;
    int lastOfBone = -1;
    for (size_t i = 0; i < recs.size(); ++i)
        if (recs[i].bone == bone) lastOfBone = static_cast<int>(i);
    for (size_t i = 0; i < recs.size(); ++i) {
        const Rec& r = recs[i];
        const int ch = r.channel & 0x0Fu;
        if (r.bone == bone && ch >= 3 && ch <= 5) {
            if (!placed) place();
            continue;
        }
        if (!placed && !hasRotation && lastOfBone < 0 && r.bone > bone && r.bone != 255u) place();
        out.push_back(r);
        if (!placed && !hasRotation && static_cast<int>(i) == lastOfBone) place();
    }
    if (!placed) place();
    if (out.size() < 254u) m = serialize(frames, loop, out);
}

}  // namespace gh_mot
