// Better Shop & Casino Poses (SLUS_215.03), ported from God Hand: Rearmed's npc_poses.cpp (GPL-3) onto our own SDK.
#include "npc_poses.h"

#include "npc_motions.inc"
#include "npc_poses_core.h"
#include "punish_fit.h"

#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_context.h"

#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#endif

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

bool gh_npc_poses = false;

namespace gh_npc_poses_mod {
namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kRoomAddr = kGameWork + 0x5B0u;
constexpr uint32_t kObjPos = 0x0F0u;
constexpr uint32_t kObjMode = 0x2F4u;
constexpr uint32_t kObjMotionData = 0x304u;

// Unused RDRAM below the 0x100000 ELF: 15 posed NPCs, two 16 KB halves each (0x00084000..0x000FC000).
constexpr uint32_t kSlotBase = 0x00084000u;
constexpr uint32_t kSlotCount = (0x000FC000u - kSlotBase) / (2u * kSlotSize);  // 15
constexpr uint32_t kMaxMotion = 0x4000u;

struct Npc {
    int slot = -1;
    float spawn[3] = {};
    uint32_t original = 0u;
    bool dirty = true;
    std::string playing;
    int half = 0;
    std::vector<uint8_t> layout;
    bool restart = false;
    uint32_t args[4] = {};
    float fargs[3] = {};
    uint32_t motionData = 0u;
    uint8_t mode = 0u;
    int skeleton = 0;
};

bool g_inited = false;
bool g_lastEnabled = false;
std::vector<Motion> g_motions;
std::vector<std::pair<Key, Pose>> g_poses;
std::map<uint32_t, Npc> g_npcs;
std::map<uint32_t, Skeleton> g_skeletons;
std::vector<bool> g_slotUsed(kSlotCount, false);
uint16_t g_room = 0xFFFFu;

bool inRam(uint32_t address, uint32_t size) {
    const uint32_t a = address & 0x1FFFFFFFu;
    return a >= 0x100000u && a < kRamSize && size <= kRamSize - a;
}
uint32_t rd32(const uint8_t* rdram, uint32_t address) {
    uint32_t v = 0u;
    std::memcpy(&v, rdram + (address & kRamMask), 4);
    return v;
}
uint16_t rd16(const uint8_t* rdram, uint32_t address) {
    uint16_t v = 0u;
    std::memcpy(&v, rdram + (address & kRamMask), 2);
    return v;
}
float rdF(const uint8_t* rdram, uint32_t address) {
    float v = 0.0f;
    std::memcpy(&v, rdram + (address & kRamMask), 4);
    return v;
}

bool readSkeleton(const uint8_t* rdram, uint32_t actor, Skeleton& s) {
    if (!inRam(actor, 0x2B8u)) return false;
    const int n = rdram[(actor + 0x2B4u) & kRamMask];
    if (n < 17 || n > 32) return false;
    uint32_t parts[32] = {};
    uint32_t p = rd32(rdram, actor + 0x144u);
    for (int i = 0; i < n; ++i) {
        if (!inRam(p, 0x150u)) return false;
        parts[i] = p;
        p = rd32(rdram, p + 0x144u);
    }
    Skeleton out;
    out.count = n;
    for (int i = 0; i < n; ++i) {
        float t[3] = {};
        std::memcpy(t, rdram + ((parts[i] + 0xE0u) & kRamMask), 12);
        if (!std::isfinite(t[0]) || !std::isfinite(t[1]) || !std::isfinite(t[2])) return false;
        out.t[i] = {t[0], t[1], t[2]};
        const uint32_t parent = rd32(rdram, parts[i] + 0x148u);
        out.parent[i] = -1;
        for (int j = 0; j < n; ++j)
            if (parts[j] == parent && j != i) out.parent[i] = j;
    }
    if (!armsReadable(out)) return false;
    s = out;
    return true;
}

const Pose* poseFor(uint16_t room, const float spawn[3]) {
    const int x = static_cast<int>(std::lround(spawn[0] * 100.0f));
    const int z = static_cast<int>(std::lround(spawn[2] * 100.0f));
    for (const auto& [key, pose] : g_poses)
        if (key.room == room && std::abs(key.x - x) <= 20 && std::abs(key.z - z) <= 20) return &pose;
    return nullptr;
}

const Motion* motionFor(const std::string& id) {
    for (const Motion& mo : g_motions)
        if (mo.id == id) return &mo;
    return g_motions.empty() ? nullptr : &g_motions.front();
}

uint32_t slotAddress(const Npc& npc) {
    return kSlotBase + 2u * kSlotSize * static_cast<uint32_t>(npc.slot) + kSlotSize * static_cast<uint32_t>(npc.half);
}

void writeSlot(uint8_t* rdram, uint32_t actor, Npc& npc, bool starting) {
    const Pose* pose = poseFor(g_room, npc.spawn);
    std::vector<uint8_t> bytes;
    std::string playing;
    if (gh_npc_poses && pose && pose->lean) {
        if (npc.skeleton == 0 && pinOf(*pose) > 0.0f) {
            Skeleton own;
            if (readSkeleton(rdram, actor, own)) {
                g_skeletons[actor] = own;
                npc.skeleton = 1;
            } else {
                g_skeletons[actor] = womanSkeleton();
                npc.skeleton = 2;
            }
        }
        const auto sk = g_skeletons.find(actor);
        bytes = buildLeanMotion(g_motions, *pose, sk != g_skeletons.end() ? &sk->second : nullptr);
        playing = motionFor(pose->motion) ? motionFor(pose->motion)->id : std::string();
        if (bytes.size() > kSlotSize) bytes.clear();
    }
    if (!bytes.empty() && npc.slot < 0) {
        const auto free = std::find(g_slotUsed.begin(), g_slotUsed.end(), false);
        if (free == g_slotUsed.end()) {
            bytes.clear();
        } else {
            *free = true;
            npc.slot = static_cast<int>(free - g_slotUsed.begin());
            npc.half = 0;
            npc.layout.clear();
            npc.restart = !starting;
        }
    }
    if (bytes.empty()) {
        if (npc.slot >= 0) {
            g_slotUsed[static_cast<size_t>(npc.slot)] = false;
            npc.slot = -1;
            npc.restart = !starting;
        }
        npc.playing.clear();
        npc.layout.clear();
        npc.dirty = false;
        return;
    }
    const std::vector<uint8_t> layout = tableLayout(bytes);
    if (!starting && !npc.restart && !npc.layout.empty() && (layout != npc.layout || playing != npc.playing)) {
        npc.half ^= 1;
        npc.restart = true;
    }
    npc.layout = layout;
    std::memcpy(rdram + slotAddress(npc), bytes.data(), bytes.size());
    npc.playing = playing;
    npc.dirty = false;
}

void forgetRoom() {
    g_npcs.clear();
    g_skeletons.clear();
    std::fill(g_slotUsed.begin(), g_slotUsed.end(), false);
}

void restartNpcMotion(ps2::CpuContext& ctx, uint32_t actor, const Npc& npc) {
    const uint32_t start = (npc.slot >= 0) ? slotAddress(npc) : npc.original;
    if (start == 0u) return;

    constexpr size_t kGprs = offsetof(ps2::CpuContext, cop0);
    constexpr size_t kFprs = offsetof(ps2::CpuContext, fpr);
    constexpr size_t kFprsEnd = offsetof(ps2::CpuContext, rdram);
    alignas(16) uint8_t saved[kGprs + (kFprsEnd - kFprs)];
    auto* raw = reinterpret_cast<uint8_t*>(&ctx);
    std::memcpy(saved, raw, kGprs);
    std::memcpy(saved + kGprs, raw + kFprs, kFprsEnd - kFprs);

    ctx.gpr[4].s64[0] = static_cast<int32_t>(actor);
    ctx.gpr[5].s64[0] = static_cast<int32_t>(start);
    ctx.gpr[6].s64[0] = static_cast<int32_t>(npc.args[0]);
    ctx.gpr[7].s64[0] = static_cast<int32_t>(npc.args[1]);
    ctx.gpr[8].s64[0] = static_cast<int32_t>(npc.args[2]);
    ctx.gpr[9].s64[0] = static_cast<int32_t>(npc.args[3]);
    ctx.fpr[12] = std::bit_cast<uint32_t>(npc.fargs[0]);
    ctx.fpr[13] = std::bit_cast<uint32_t>(npc.fargs[1]);
    ctx.fpr[14] = std::bit_cast<uint32_t>(npc.fargs[2]);
    ctx.gpr[31].u64[0] = ctx.pc;

    gh_call_start_motion_orig(ctx);

    std::memcpy(raw, saved, kGprs);
    std::memcpy(raw + kFprs, saved + kGprs, kFprsEnd - kFprs);
}

bool addMotionBytes(std::string id, std::vector<uint8_t> bytes) {
    if (gh_mot::motionLength(bytes.data(), static_cast<uint32_t>(bytes.size())) == 0u || bytes.size() > kSlotSize)
        return false;
    std::replace(id.begin(), id.end(), ' ', '_');
    for (Motion& m : g_motions) {
        if (m.id == id) {
            m.bytes = std::move(bytes);
            return true;
        }
    }
    g_motions.push_back(Motion{std::move(id), std::move(bytes)});
    return true;
}

}  // namespace

void clearForTest() {
    g_motions.clear();
    g_poses.clear();
    g_motions.push_back(Motion{"rail", std::vector<uint8_t>(std::begin(data::kRailLoop), std::end(data::kRailLoop))});
}

bool registerMotionForTest(const std::string& id, std::vector<uint8_t> bytes) {
    return addMotionBytes(id, std::move(bytes));
}

size_t loadFromText(const std::string& text, const char* sourceName) {
    g_poses = parsePosesText(text);
    if (sourceName)
        LOGR("npc poses: loaded %zu poses, %zu motions from %s", g_poses.size(), g_motions.size(), sourceName);
    return g_poses.size();
}

size_t poseCount() { return g_poses.size(); }
size_t motionCount() { return g_motions.size(); }

std::vector<uint8_t> buildPoseMotionForTest(size_t poseIndex, bool withWomanSkeleton) {
    if (poseIndex >= g_poses.size()) return {};
    const Skeleton sk = womanSkeleton();
    return buildLeanMotion(g_motions, g_poses[poseIndex].second, withWomanSkeleton ? &sk : nullptr);
}

void init() {
    if (g_inited) return;
    g_inited = true;
    g_lastEnabled = gh_npc_poses;
    g_motions.clear();
    g_motions.push_back(Motion{"rail", std::vector<uint8_t>(std::begin(data::kRailLoop), std::end(data::kRailLoop))});

#ifdef PS2RECOMP_ANDROID
    static constexpr const char* kShippedMotions[] = {
        "counter_idle", "counter_tease", "dance", "female_idle_1", "female_idle_2", "idle_fold_arms",
    };
    for (const char* name : kShippedMotions) {
        std::vector<uint8_t> bytes;
        const std::string assetPath = std::string("npc_motions/") + name + ".mot";
        if (ps2::android_host::ReadAssetBytes(assetPath.c_str(), bytes))
            addMotionBytes(name, std::move(bytes));
    }
    std::vector<uint8_t> textBytes;
    if (ps2::android_host::ReadAssetBytes("npc_poses.txt", textBytes)) {
        std::string text(reinterpret_cast<const char*>(textBytes.data()), textBytes.size());
        loadFromText(text, "APK assets/npc_poses.txt");
    } else {
        LOGR("npc poses: npc_poses.txt not found in APK assets");
    }
#else
    namespace fs = std::filesystem;
    std::error_code ec;
    std::map<std::string, fs::path> byName;
    for (const fs::path& folder : {app::ExeDir() / "resources" / "npc_motions", app::ExeDir() / "mods" / "npc_motions"}) {
        if (!fs::exists(folder, ec)) continue;
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".mot" &&
                !renamedMotion(entry.path().stem().string())) {
                byName[entry.path().stem().string()] = entry.path();
            }
        }
    }
    for (const auto& [name, path] : byName) {
        std::ifstream in(path, std::ios::binary);
        if (!in) continue;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!addMotionBytes(name, std::move(bytes)))
            LOGW("npc poses: %s skipped (invalid or > 16 KB)", path.filename().string().c_str());
    }
    const fs::path overridePath = app::ExeDir() / "npc_poses.txt";
    const fs::path shippedPath = app::ExeDir() / "resources" / "npc_poses.txt";
    const fs::path& file = fs::exists(overridePath, ec) ? overridePath : shippedPath;
    std::ifstream in(file);
    if (in) {
        std::ostringstream ss;
        ss << in.rdbuf();
        loadFromText(ss.str(), file.string().c_str());
    } else {
        LOGR("npc poses: %s not found", file.string().c_str());
    }
#endif
}

void onStartMotion(ps2::CpuContext& ctx) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t actor = ctx.gpr[4].u32[0];
    const uint32_t motion = ctx.gpr[5].u32[0];
    if (!inRam(actor, 0x600u) || !inRam(motion, 8u)) return;

    const uint32_t available = std::min(kMaxMotion, kRamSize - (motion & kRamMask));
    const uint8_t* bytes = rdram + (motion & kRamMask);
    const uint32_t length = gh_mot::motionLength(bytes, available);
    if (length == 0u || length > kSlotSize) return;

    const uint32_t hash = fnv1a32(bytes, length);
    if (std::find(std::begin(data::kIdleHashes), std::end(data::kIdleHashes), hash) == std::end(data::kIdleHashes))
        return;

    const uint16_t room = rd16(rdram, kRoomAddr);
    if (room != g_room) {
        forgetRoom();
        g_room = room;
    }

    const uint32_t posPtr = rd32(rdram, actor + kObjPos);
    if (!inRam(posPtr, 12u)) return;
    const float here[3] = {rdF(rdram, posPtr), rdF(rdram, posPtr + 4u), rdF(rdram, posPtr + 8u)};
    auto it = g_npcs.find(actor);
    if (it != g_npcs.end() && std::hypot(here[0] - it->second.spawn[0], here[2] - it->second.spawn[2]) > 1.0f) {
        if (it->second.slot >= 0) g_slotUsed[static_cast<size_t>(it->second.slot)] = false;
        g_npcs.erase(it);
        it = g_npcs.end();
    }
    if (it == g_npcs.end()) {
        Npc npc;
        std::copy(here, here + 3, npc.spawn);
        it = g_npcs.emplace(actor, std::move(npc)).first;
    }
    Npc& npc = it->second;
    npc.original = motion;
    if (npc.dirty) writeSlot(rdram, actor, npc, true);

    npc.args[0] = ctx.gpr[6].u32[0];
    npc.args[1] = ctx.gpr[7].u32[0];
    npc.args[2] = ctx.gpr[8].u32[0];
    npc.args[3] = ctx.gpr[9].u32[0];
    npc.fargs[0] = std::bit_cast<float>(ctx.fpr[12]);
    npc.fargs[1] = std::bit_cast<float>(ctx.fpr[13]);
    npc.fargs[2] = std::bit_cast<float>(ctx.fpr[14]);
    npc.motionData = rd32(rdram, actor + kObjMotionData);
    npc.mode = rdram[(actor + kObjMode) & kRamMask];
    npc.restart = false;

    if (npc.slot >= 0) ctx.gpr[5].s64[0] = static_cast<int32_t>(slotAddress(npc));
}

void frame(ps2::CpuContext& ctx) {
    uint8_t* rdram = ctx.rdram;
    if (gh_npc_poses != g_lastEnabled) {
        g_lastEnabled = gh_npc_poses;
        for (auto& [actor, npc] : g_npcs) npc.dirty = true;
    }
    const uint16_t room = rd16(rdram, kRoomAddr);
    if (room != g_room) {
        forgetRoom();
        g_room = room;
        return;
    }
    for (auto& [actor, npc] : g_npcs) {
        if (npc.dirty) writeSlot(rdram, actor, npc, false);
        if (!npc.restart) continue;
        npc.restart = false;
        if (!inRam(actor, 0x600u) || rd32(rdram, actor + kObjMotionData) != npc.motionData ||
            rdram[(actor + kObjMode) & kRamMask] != npc.mode)
            continue;
        restartNpcMotion(ctx, actor, npc);
    }
}

}  // namespace gh_npc_poses_mod
