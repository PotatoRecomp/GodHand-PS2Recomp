#pragma once

#include <array>
#include <cstdint>
#include <vector>

// In-place editor for PlatinumGames' "mtb3" MOT motions (parse, sample, encode, serialize, addCurve, preRotate).
namespace gh_mot {

float halfToFloat(uint16_t v);
uint16_t floatToHalf(float x);
uint32_t motionLength(const uint8_t* m, uint32_t available);

struct Rec {
    uint8_t bone = 0;
    uint8_t channel = 0;
    uint32_t flags = 0;
    uint16_t count = 0;
    float constant = 0.0f;
    std::vector<uint8_t> block;
};

bool parse(const std::vector<uint8_t>& m, std::vector<Rec>& recs);
std::vector<uint8_t> serialize(uint16_t frames, uint8_t loop, const std::vector<Rec>& recs);
float sample(const Rec& rec, float t);
Rec encode(uint8_t bone, uint8_t component, const std::vector<float>& v, int every = 0, bool loop = true,
           const std::vector<float>* inSlopes = nullptr, const std::vector<float>* outSlopes = nullptr);
void addCurve(std::vector<uint8_t>& m, int bone, int component, const std::vector<float>& delta, int every = 0);

using Mat = std::array<float, 9>;
Mat mul(const Mat& a, const Mat& b);
Mat rotX(float a);
Mat rotY(float a);
Mat rotZ(float a);
Mat euler(float x, float y, float z);
void toEuler(const Mat& r, float& x, float& y, float& z);
float nearAngle(float a, float ref);
void preRotate(std::vector<uint8_t>& m, int bone, const std::vector<Mat>& pre, int every = 0,
               const std::vector<Mat>& post = {});

}  // namespace gh_mot
