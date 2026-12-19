#pragma once

#include <cstddef>
#include <cstdint>

// Host-side sampler for PlatinumGames' "mtb3" MOT motions + Euler (R = Rz * Ry * Rx) / quaternion helpers.
namespace gh_mot_sample {

bool valid(const uint8_t* mot, size_t size);
uint32_t frames(const uint8_t* mot);
bool sample(const uint8_t* mot, size_t size, uint32_t bone, uint32_t component, float t, float& out);

struct Quat {
    float w = 1.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

void eulerMatrix(const float e[3], float r[3][3]);
Quat matrixQuat(const float r[3][3]);
void quatMatrix(const Quat& q, float r[3][3]);
Quat eulerQuat(const float e[3]);
Quat slerp(const Quat& a, Quat b, float u);
Quat mul(const Quat& a, const Quat& b);
bool eulerNear(const float r[3][3], const float near[3], float out[3]);

}  // namespace gh_mot_sample
