#pragma once

#include "mot_sample.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Strafing Tiger's side-step and side-run motions built at runtime from em00.dat on the user's disc,
// ported from God Hand: Rearmed's strafe_motions.h/.cpp (GPL-3).
namespace gh_strafe_motions {

constexpr int kBones = 27;
constexpr int kTranslated = 3;
constexpr uint32_t kTranslatedBones[kTranslated] = {0u, 20u, 24u};

enum Side {
    WalkLeft,
    WalkRight,
    RunLeft,
    RunRight,
    kSides
};

struct Motion {
    int span = 0;
    uint32_t rotated = 0u;
    std::vector<gh_mot_sample::Quat> rot;
    std::vector<std::array<float, 3>> tr;
    std::vector<std::array<float, 3>> root;
    std::array<std::array<float, 3>, kTranslated> mean{};
    gh_mot_sample::Quat armMean[kBones];
    int axis = 0;
    float travel = 0.0f;
    float native = 0.0f;
    float sourceFrames = 0.0f;
    float sourceRate = 1.0f;
    std::vector<float> touch;
};

struct Pose {
    gh_mot_sample::Quat rot[kBones];
    float tr[kTranslated][3];
};

enum WalkSource {
    Cell16,
    Cell7,
    kWalkSources
};

struct Set {
    std::array<Motion, kSides> motions;
    std::array<std::array<Motion, 2>, kWalkSources> walks;
    std::array<std::array<Motion, 2>, kWalkSources> runs;
    std::array<std::array<Motion, 2>, kWalkSources> backs;
    uint32_t walksBuilt = 0u;
    std::array<std::array<Motion, 2>, 2> sideRun;
    bool sideRunBuilt = false;
};

using Fetch = std::function<bool(uint32_t index, std::vector<uint8_t>& bytes)>;

bool build(const Fetch& em00, Set& out, std::string& why);
void sample(const Motion& m, float t, float stride, Pose& out);
float rootAt(const Motion& m, float t, float stride);

}  // namespace gh_strafe_motions
