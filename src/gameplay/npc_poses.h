#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps2 {
struct CpuContext;
}

// Better Shop & Casino Poses (SLUS_215.03): replaces casino & shop bystander idles with custom motions from
// resources/npc_poses.txt and resources/npc_motions/*.mot, rewritten live into unused guest RDRAM slots
// (0x00084000..0x000FC000, below the ELF).
extern bool gh_npc_poses;

namespace gh_npc_poses_mod {

void init();
void onStartMotion(ps2::CpuContext& ctx);
void frame(ps2::CpuContext& ctx);

// Pure helpers exposed for isolated unit tests.
void clearForTest();
bool registerMotionForTest(const std::string& id, std::vector<uint8_t> bytes);
size_t loadFromText(const std::string& text, const char* sourceName);
size_t poseCount();
size_t motionCount();
std::vector<uint8_t> buildPoseMotionForTest(size_t poseIndex, bool withWomanSkeleton);

}  // namespace gh_npc_poses_mod
