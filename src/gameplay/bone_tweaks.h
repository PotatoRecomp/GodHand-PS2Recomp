#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// Money (85%..130%): scales the women's chest bone (bone 29, parent spine bone 2) during cModel::Trans' first
// cModel::getMeshPtr call (0x0014B6F8 from 0x0014A4C0), amplifying jiggle & droop and respecting Buck Breaker's
// chest-grab bust hold, then restores the original matrix at frame start so physics never accumulate scale.
extern float gh_money;

namespace gh_bone_tweaks {

inline constexpr float kMoneyDroopDeg = 30.0f;  // Degrees bust tips down per +100%

struct ChestResult {
    std::array<float, 16> matrix{};
    float jiggleRad = 0.0f;
    float appliedAngleRad = 0.0f;
};

// Pure math helper (shared by runtime hook and isolated MSVC unit tests).
inline ChestResult computeChestMatrix(const std::array<float, 16>& parentMtx, const std::array<float, 16>& chestMtx,
                                      float scale, float bustHold) {
    using Vec = std::array<float, 3>;
    const auto add = [](const Vec& a, const Vec& b) -> Vec { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; };
    const auto sub = [](const Vec& a, const Vec& b) -> Vec { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto mulf = [](const Vec& a, float s) -> Vec { return {a[0] * s, a[1] * s, a[2] * s}; };
    const auto dot = [](const Vec& a, const Vec& b) -> float { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto unit = [&](const Vec& a) -> Vec {
        const float l = std::sqrt(dot(a, a));
        return l > 1e-9f ? mulf(a, 1.0f / l) : Vec{0.0f, 0.0f, 0.0f};
    };
    const auto rowOf = [](const std::array<float, 16>& m, int r) -> Vec { return {m[r * 4], m[r * 4 + 1], m[r * 4 + 2]}; };

    constexpr float kRad = 3.14159265358979f / 180.0f;
    ChestResult out;
    out.matrix = chestMtx;
    const float s = std::clamp(scale, 0.85f, 1.30f);
    const float h = std::clamp(bustHold, 0.0f, 1.0f);
    const Vec px = unit(rowOf(parentMtx, 0));
    const Vec py = unit(rowOf(parentMtx, 1));
    const Vec pz = unit(rowOf(parentMtx, 2));
    const Vec by = rowOf(chestMtx, 1);
    const float jiggle = std::atan2(dot(by, pz), dot(by, py));
    const float angle = jiggle * s * (1.0f - h) + (s - 1.0f) * kMoneyDroopDeg * kRad;
    const float c = std::cos(angle);
    const float sn = std::sin(angle);
    const Vec rows[3] = {
        mulf(px, s),
        mulf(add(mulf(py, c), mulf(pz, sn)), s),
        mulf(sub(mulf(pz, c), mulf(py, sn)), s),
    };
    for (int r = 0; r < 3; ++r)
        for (int col = 0; col < 3; ++col) out.matrix[r * 4 + col] = rows[r][col];
    out.jiggleRad = jiggle;
    out.appliedAngleRad = angle;
    return out;
}

// Restores any bone 29 matrices modified during the previous frame.
void frame(uint8_t* rdram);

}  // namespace gh_bone_tweaks
