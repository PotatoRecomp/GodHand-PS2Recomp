#include "mot_sample.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gh_mot_sample {
namespace {

// PlatinumGames 16-bit float: sign 1, exponent 6 (bias 47), mantissa 9.
float decodeHalf(uint16_t v) {
    const uint32_t sign = (v >> 15) & 1u;
    const uint32_t expo = (v >> 9) & 0x3Fu;
    const uint32_t mant = v & 0x1FFu;
    if (expo == 0u && mant == 0u) return 0.0f;
    const uint32_t bits = (sign << 31) | ((expo - 47u + 127u) << 23) | (mant << 14);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

uint16_t rd16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t rd32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

float windNear(float a, float nearVal) {
    constexpr float kTurn = 6.2831853f;
    return a + kTurn * std::round((nearVal - a) / kTurn);
}

}  // namespace

bool valid(const uint8_t* mot, size_t size) {
    return mot != nullptr && size >= 8u && std::memcmp(mot, "mtb3", 4) == 0 &&
           8u + 12u * static_cast<size_t>(mot[6]) <= size;
}

uint32_t frames(const uint8_t* mot) { return rd16(mot + 4u); }

bool sample(const uint8_t* mot, size_t size, uint32_t bone, uint32_t component, float t, float& out) {
    if (!valid(mot, size)) return false;
    bool found = false;
    const uint32_t records = mot[6];
    for (uint32_t i = 0; i < records; ++i) {
        const uint8_t* r = mot + 8u + 12u * i;
        const uint32_t channel = r[1];
        if (channel == 0xFFu) break;
        if (r[0] != bone || (channel & 0x0Fu) != component) continue;
        const uint32_t keys = rd16(r + 2u);
        const uint32_t payload = rd32(r + 8u);
        if ((channel & 0xF0u) == 0x00u) {
            std::memcpy(&out, &payload, sizeof(out));
            found = true;
            continue;
        }
        if ((channel & 0xF0u) != 0x10u || keys == 0u ||
            static_cast<size_t>(payload) + 12u + 4u * static_cast<size_t>(keys) > size) {
            continue;
        }
        const uint8_t* c = mot + payload;
        const float p = decodeHalf(rd16(c));
        const float dp = decodeHalf(rd16(c + 2u));
        const float m0 = decodeHalf(rd16(c + 4u));
        const float dm0 = decodeHalf(rd16(c + 6u));
        const float m1 = decodeHalf(rd16(c + 8u));
        const float dm1 = decodeHalf(rd16(c + 10u));
        float f0 = 0.0f, v0 = 0.0f, out0 = 0.0f, value = 0.0f;
        uint32_t frame = 0u;
        for (uint32_t k = 0; k < keys; ++k) {
            const uint8_t* key = c + 12u + 4u * k;
            frame += key[0];
            const float f = static_cast<float>(frame);
            const float v = p + dp * key[1];
            const float in = m0 + dm0 * key[2];
            const float o = m1 + dm1 * key[3];
            if (k == 0u) {
                value = v;
                if (t < f) break;
            } else if (f > t && f > f0) {
                const float u = (t - f0) / (f - f0);
                const float u2 = u * u;
                const float u3 = u2 * u;
                value = (2.0f * u3 - 3.0f * u2 + 1.0f) * v0 + (u3 - 2.0f * u2 + u) * out0 +
                        (-2.0f * u3 + 3.0f * u2) * v + (u3 - u2) * in;
                break;
            } else {
                value = v;
            }
            f0 = f;
            v0 = v;
            out0 = o;
        }
        out = value;
        found = true;
    }
    return found;
}

void eulerMatrix(const float e[3], float r[3][3]) {
    const float cx = std::cos(e[0]), sx = std::sin(e[0]);
    const float cy = std::cos(e[1]), sy = std::sin(e[1]);
    const float cz = std::cos(e[2]), sz = std::sin(e[2]);
    r[0][0] = cy * cz;
    r[0][1] = sx * sy * cz - cx * sz;
    r[0][2] = cx * sy * cz + sx * sz;
    r[1][0] = cy * sz;
    r[1][1] = sx * sy * sz + cx * cz;
    r[1][2] = cx * sy * sz - sx * cz;
    r[2][0] = -sy;
    r[2][1] = sx * cy;
    r[2][2] = cx * cy;
}

Quat matrixQuat(const float r[3][3]) {
    Quat q;
    q.w = std::sqrt(std::max(0.0f, 1.0f + r[0][0] + r[1][1] + r[2][2])) * 0.5f;
    q.x = std::copysign(std::sqrt(std::max(0.0f, 1.0f + r[0][0] - r[1][1] - r[2][2])) * 0.5f, r[2][1] - r[1][2]);
    q.y = std::copysign(std::sqrt(std::max(0.0f, 1.0f - r[0][0] + r[1][1] - r[2][2])) * 0.5f, r[0][2] - r[2][0]);
    q.z = std::copysign(std::sqrt(std::max(0.0f, 1.0f - r[0][0] - r[1][1] + r[2][2])) * 0.5f, r[1][0] - r[0][1]);
    const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return n > 0.0f ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : Quat{};
}

void quatMatrix(const Quat& q, float r[3][3]) {
    const float w = q.w, x = q.x, y = q.y, z = q.z;
    r[0][0] = 1.0f - 2.0f * (y * y + z * z);
    r[0][1] = 2.0f * (x * y - w * z);
    r[0][2] = 2.0f * (x * z + w * y);
    r[1][0] = 2.0f * (x * y + w * z);
    r[1][1] = 1.0f - 2.0f * (x * x + z * z);
    r[1][2] = 2.0f * (y * z - w * x);
    r[2][0] = 2.0f * (x * z - w * y);
    r[2][1] = 2.0f * (y * z + w * x);
    r[2][2] = 1.0f - 2.0f * (x * x + y * y);
}

Quat eulerQuat(const float e[3]) {
    const float cx = std::cos(e[0] * 0.5f), sx = std::sin(e[0] * 0.5f);
    const float cy = std::cos(e[1] * 0.5f), sy = std::sin(e[1] * 0.5f);
    const float cz = std::cos(e[2] * 0.5f), sz = std::sin(e[2] * 0.5f);
    return Quat{cz * cy * cx + sz * sy * sx, cz * cy * sx - sz * sy * cx, cz * sy * cx + sz * cy * sx,
                sz * cy * cx - cz * sy * sx};
}

Quat mul(const Quat& a, const Quat& b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

Quat slerp(const Quat& a, Quat b, float u) {
    float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0.0f) {
        b = {-b.w, -b.x, -b.y, -b.z};
        d = -d;
    }
    float ka = 1.0f - u;
    float kb = u;
    if (d < 0.9995f) {
        const float th = std::acos(std::clamp(d, -1.0f, 1.0f));
        const float s = std::sin(th);
        ka = std::sin((1.0f - u) * th) / s;
        kb = std::sin(u * th) / s;
    }
    Quat q{ka * a.w + kb * b.w, ka * a.x + kb * b.x, ka * a.y + kb * b.y, ka * a.z + kb * b.z};
    const float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return n > 0.0f ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : Quat{};
}

bool eulerNear(const float r[3][3], const float nearVal[3], float out[3]) {
    const float x0 = std::atan2(r[2][1], r[2][2]);
    const float xs[3] = {x0, x0 + 3.14159265f, nearVal[0]};
    float best = 1e30f;
    for (const float x : xs) {
        const float c = std::cos(x), s = std::sin(x);
        const float p01 = r[0][1] * c - r[0][2] * s;
        const float p11 = r[1][1] * c - r[1][2] * s;
        const float p20 = r[2][0];
        const float p22 = r[2][1] * s + r[2][2] * c;
        const float e[3] = {windNear(x, nearVal[0]), windNear(std::atan2(-p20, p22), nearVal[1]),
                            windNear(std::atan2(-p01, p11), nearVal[2])};
        float check[3][3];
        eulerMatrix(e, check);
        float err = 0.0f;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) err = std::max(err, std::fabs(check[i][j] - r[i][j]));
        const float distance = std::fabs(e[0] - nearVal[0]) + std::fabs(e[1] - nearVal[1]) + std::fabs(e[2] - nearVal[2]);
        if (err < 1e-3f && distance < best) {
            best = distance;
            std::copy(e, e + 3, out);
        }
    }
    return best < 1e30f;
}

}  // namespace gh_mot_sample
