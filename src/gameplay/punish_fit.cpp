// Buck Breaker's offline punish fits (SLUS_215.03), ported from God Hand: Rearmed's punish_fit.cpp (GPL-3) onto our SDK.
#include "punish_fit.h"

#include "bone_tweaks.h"
#include "buck_breaker.h"
#include "mot_edit.h"
#include "npc_poses.h"

#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_abi.h"

#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace gh_punish_fit {
namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;
constexpr float kPi = 3.14159265358979f;
constexpr float kDegrees = kPi / 180.0f;
constexpr uint32_t kEm00Entries = 3998u;

constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kPlayerObj = kGameWork + 0x5F4u;
constexpr uint32_t kObjPos = 0xF0u;
constexpr uint32_t kObjMode = 0x2F4u;
constexpr uint32_t kObjMotionData = 0x304u;
constexpr uint32_t kModelId = 0x2FEu;
constexpr uint32_t kNumber = 0x564u;
constexpr uint32_t kScaleX = 0x110u;
constexpr uint32_t kScaleY = 0x114u;
constexpr uint32_t kCaught = 0x694u;
constexpr uint32_t kParts = 0x144u;
constexpr uint32_t kPartCount = 0x2B4u;
constexpr uint32_t kPartOffset = 0xE0u;
constexpr uint32_t kPartParent = 0x148u;
constexpr uint32_t kPartRotation = 0x100u;
constexpr uint32_t kPartAnchor = 0xD0u;
constexpr uint32_t kMotionPlaying = 0x428u;
constexpr uint32_t kMotionFrame = 0x430u;
constexpr uint32_t kMeshHead = 0x25Cu;
constexpr uint32_t kNodeNext = 0x404u;
constexpr uint32_t kNodeInfo = 0x414u;
constexpr uint32_t kInfoName = 0x8u;

constexpr int kRampVblanks = 12;
constexpr float kMaxStep = 1.12f;
constexpr int kValues = 14;
constexpr float kFeetIn = 0.6f;
constexpr int kCoreParts = 26;
const std::string kDetailBust = "+bust";

struct Motions {
    uint16_t gene[4];
    uint16_t victim[4];
};
constexpr Motions kMotions[kPunishCount] = {
    {{333, 0, 0, 0}, {329, 331, 0, 0}},
    {{811, 813, 815, 0}, {805, 807, 809, 0}},
    {{1551, 1553, 1557, 1555}, {1543, 1545, 1549, 1547}},
    {{1337, 1339, 1341, 0}, {1327, 1329, 1331, 0}},
    {{3840, 0, 0, 0}, {3838, 0, 0, 0}},
};

struct Call {
    uint32_t ra;
    Punish punish;
    uint16_t geneMotion;
};
constexpr Call kCalls[] = {
    {0x0011770Cu, Suplex, 333},       {0x00117AC8u, Stinger, 811}, {0x00117B90u, Stinger, 813},
    {0x00117E40u, Stinger, 815},      {0x0011825Cu, CobraTwist, 1551},
    {0x00118790u, Spanking, 1337},    {0x0011806Cu, GorillaSuplex, 3840},
};
constexpr uint8_t kGenePhase[kPunishCount] = {57u, 59u, 61u, 62u, 60u};
const char* const kFileNames[kPunishCount] = {"Suplex", "Stinger", "CobraTwist", "Spanking", "GorillaSuplex"};

struct Key {
    float frame = 0.0f;
    float v[kValues] = {};
};

struct Track {
    uint16_t motion = 0;
    bool gene = false;
    std::vector<Key> keys;

    void at(float frame, float out[kValues]) const {
        for (int i = 0; i < kValues; ++i) out[i] = 0.0f;
        if (keys.empty()) return;
        if (frame <= keys.front().frame || keys.size() == 1u) {
            std::memcpy(out, keys.front().v, sizeof(Key::v));
            return;
        }
        if (frame >= keys.back().frame) {
            std::memcpy(out, keys.back().v, sizeof(Key::v));
            return;
        }
        size_t i = 1u;
        while (keys[i].frame < frame) ++i;
        const Key& a = keys[i - 1u];
        const Key& b = keys[i];
        const float t = (frame - a.frame) / (b.frame - a.frame);
        for (int c = 0; c < kValues; ++c) out[c] = a.v[c] + (b.v[c] - a.v[c]) * t;
    }
};

struct Pose {
    uint16_t motion = 0;
    bool gene = false;
    float money = 0.0f;
    int bone = 0;
    std::vector<std::pair<float, std::array<float, 3>>> keys;

    std::array<float, 3> at(float frame) const {
        if (frame <= keys.front().first) return keys.front().second;
        if (frame >= keys.back().first) return keys.back().second;
        size_t i = 1u;
        while (keys[i].first < frame) ++i;
        const auto& [f0, a] = keys[i - 1u];
        const auto& [f1, b] = keys[i];
        const float t = (frame - f0) / (f1 - f0);
        return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
    }
};

struct Fit {
    bool off = false;
    bool gorilla = false;
    bool own = false;
    bool frontCam = false;
    std::string node;
    float scale = 1.0f;
    float size = 1.0f;
    std::vector<Track> tracks;
    std::vector<Pose> poses;
    uint16_t bustMotion = 0;
    std::vector<std::pair<float, float>> bust;
    struct CamPath {
        uint16_t motion = 0;
        int variant = 0;
        std::vector<std::pair<float, std::array<float, 6>>> keys;
    };
    std::vector<CamPath> cams;

    const CamPath* cam(uint16_t motion, int variant) const {
        for (const CamPath& c : cams)
            if (c.motion == motion && c.variant == variant) return &c;
        return nullptr;
    }
    const Track* find(uint16_t motion, bool gene) const {
        for (const Track& t : tracks)
            if (t.motion == motion && t.gene == gene) return &t;
        return nullptr;
    }
    bool hasPoses(uint16_t motion, bool gene) const {
        for (const Pose& p : poses)
            if (p.motion == motion && p.gene == gene) return true;
        return false;
    }
};

using Fits = std::vector<std::shared_ptr<Fit>>;

struct Anchor {
    bool any = false;
    bool within = false;
    const Fit* fit = nullptr;
    float scale = 1.0f;
    float k = 1.0f;
};

Anchor anchorFor(const Fits& fits, float s) {
    Anchor best;
    float bestD = 1e9f;
    const auto consider = [&](const Fit* f, float a) {
        const float d = std::fabs(std::log(s / a));
        if (d < bestD) {
            bestD = d;
            best.any = true;
            best.fit = f;
            best.scale = a;
        }
    };
    if (!fits.empty() && fits.front()->scale > 1.0f) consider(nullptr, 1.0f);
    for (const auto& f : fits)
        if (!f->off) consider(f.get(), f->scale);
    if (best.any) {
        best.within = bestD <= 2.0f * std::log(kMaxStep) + 1e-4f;
        best.k = std::clamp(std::sqrt(s / best.scale), 1.0f / kMaxStep, kMaxStep);
    }
    return best;
}

struct Pair {
    int punish = -1;
    uint32_t gene = 0;
    uint32_t enemy = 0;
    uint32_t body = 0;
    const Fit* fit = nullptr;
    int sizeKey = 100;
    float baseScale[3] = {1.0f, 1.0f, 1.0f};
    float placeScale[3] = {1.0f, 1.0f, 1.0f};
    bool live = false;
    uint32_t geneMotionPtr = 0;
    const Track* geneTrack = nullptr;
    float applied[3] = {};
    int camVariant = 0;
};

struct Resize {
    uint32_t actor = 0;
    uint32_t number = 0;
    float base[3] = {1.0f, 1.0f, 1.0f};
    float now = 1.0f;
    float target = 1.0f;
    float written = 0.0f;
    bool active = false;
};

struct FloatPose {
    int bone = 0;
    std::vector<std::pair<float, gh_mot::Mat>> keys;
};
struct FloatChannel {
    int bone = 0;
    int component = 0;
    std::vector<float> values;
};
struct FloatSet {
    std::vector<FloatPose> poses;
    std::vector<FloatChannel> channels;
};

struct Changed {
    uint32_t enemy = 0u;
    bool changed = false;
};

bool g_loaded = false;
bool g_pairOn = false;
std::map<uint64_t, Fits> g_fits;
std::map<uint64_t, Fits> g_ownFits;
std::map<uint64_t, std::vector<std::pair<std::string, uint32_t>>> g_variants;
std::map<uint32_t, std::pair<uint32_t, std::string>> g_variantOf;
std::map<uint32_t, std::string> g_bodyNames;
std::map<uint32_t, uint32_t> g_core;
Pair g_pair;
Resize g_resize[2];
std::map<std::tuple<uint32_t, int, uint16_t, bool, int, int, int>, uint32_t> g_copies;
std::map<uint32_t, FloatSet> g_floatPoses;
std::map<uint32_t, float> g_sampledAt;
uint32_t g_areaAt = kRewriteArea;
Changed g_changed[16];
size_t g_changedNext = 0u;

uint64_t fitKey(int punish, uint32_t body) { return (static_cast<uint64_t>(punish) << 32) | body; }

bool inRam(uint32_t p, uint32_t size) {
    p &= 0x1FFFFFFFu;
    return p >= 0x100000u && p < kRamSize && size <= kRamSize - p;
}
uint32_t rd32(const uint8_t* rdram, uint32_t a) {
    uint32_t v = 0;
    std::memcpy(&v, rdram + (a & kRamMask), 4);
    return v;
}
float rdF(const uint8_t* rdram, uint32_t a) {
    float v = 0.0f;
    std::memcpy(&v, rdram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* rdram, uint32_t a, float v) { std::memcpy(rdram + (a & kRamMask), &v, 4); }

float wrapAngle(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

bool pairOn(uint32_t enemy, int punish, bool starts) {
    return (!starts && g_pair.enemy == enemy && g_pair.punish == punish) ? g_pairOn : gh_buck_breaker;
}

int readParts(const uint8_t* rdram, uint32_t enemy, uint32_t parts[64]) {
    const int n = rdram[(enemy + kPartCount) & kRamMask];
    if (n < 2 || n > 64) return 0;
    uint32_t p = rd32(rdram, enemy + kParts);
    for (int i = 0; i < n; ++i) {
        if (!inRam(p, 0x150u)) return 0;
        parts[i] = p & kRamMask;
        p = rd32(rdram, p + kParts);
    }
    return n;
}

uint32_t hashParts(const uint8_t* rdram, const uint32_t* parts, int n) {
    uint32_t h = 2166136261u;
    const auto mix = [&h](const void* data, size_t size) {
        const auto* b = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) h = (h ^ b[i]) * 16777619u;
    };
    mix(&n, sizeof(n));
    for (int i = 1; i < n; ++i) {
        int8_t index = -1;
        const uint32_t parent = rd32(rdram, parts[i] + kPartParent) & kRamMask;
        for (int j = 0; j < n; ++j)
            if (parts[j] == parent && j != i) index = static_cast<int8_t>(j);
        mix(&index, 1u);
        mix(rdram + parts[i] + kPartOffset, 12u);
    }
    return h ? h : 1u;
}

uint32_t bodyOf(const uint8_t* rdram, uint32_t enemy) {
    uint32_t parts[64];
    const int n = readParts(rdram, enemy, parts);
    if (!n) return 0x80000000u | (rd32(rdram, enemy + kNumber) & 0xFFFFu);
    const uint32_t body = hashParts(rdram, parts, n);
    if (g_bodyNames.empty() || g_bodyNames.count(body)) return body;
    const uint32_t core = n >= kCoreParts ? hashParts(rdram, parts, kCoreParts) : 0u;
    const auto it = g_core.find(core);
    return (it != g_core.end() && it->second != 0u) ? it->second : body;
}

const Fits* fitsFor(int punish, uint32_t body) {
    const auto it = g_fits.find(fitKey(punish, body));
    return (it == g_fits.end() || it->second.empty()) ? nullptr : &it->second;
}

const Fits* ownFitsFor(int punish, uint32_t body) {
    const auto it = g_ownFits.find(fitKey(punish, body));
    return (it == g_ownFits.end() || it->second.empty()) ? nullptr : &it->second;
}

bool changedFor(uint32_t enemy) {
    enemy &= kRamMask;
    for (const Changed& c : g_changed)
        if (c.enemy == enemy) return c.changed;
    return false;
}

const Fits* fitsForPair(uint32_t enemy, int punish, uint32_t body) {
    return changedFor(enemy) ? fitsFor(punish, body) : ownFitsFor(punish, body);
}

bool hasNode(const uint8_t* rdram, uint32_t enemy, const std::string& prefix) {
    if (prefix.empty() || prefix.size() > 8u) return false;
    uint32_t node = rd32(rdram, enemy + kMeshHead);
    for (int i = 0; i < 64 && inRam(node, 0x418u); ++i) {
        const uint32_t info = rd32(rdram, node + kNodeInfo);
        if (inRam(info, 16u) && std::memcmp(rdram + ((info + kInfoName) & kRamMask), prefix.data(), prefix.size()) == 0)
            return true;
        node = rd32(rdram, node + kNodeNext);
    }
    return false;
}

uint32_t variantOf(const uint8_t* rdram, uint32_t enemy, int punish, uint32_t body) {
    const auto it = g_variants.find(fitKey(punish, body));
    if (it != g_variants.end()) {
        for (const auto& [prefix, key] : it->second) {
            // Detailed bust (Money > 100%) is Batch 4; false until body_detail is ported.
            if (prefix != kDetailBust && hasNode(rdram, enemy, prefix)) return key;
        }
    }
    return body;
}

uint32_t pairBody(const uint8_t* rdram, uint32_t enemy, int punish) {
    const uint32_t body = bodyOf(rdram, enemy);
    return changedFor(enemy) ? variantOf(rdram, enemy, punish, body) : body;
}

const Fit* fitFor(int punish, uint32_t body) {
    const Fits* fits = fitsFor(punish, body);
    return fits ? fits->front().get() : nullptr;
}

uint32_t motionEntry(const uint8_t* rdram, uint32_t enemy, uint16_t index) {
    const uint32_t pack = rd32(rdram, enemy + kObjMotionData) & kRamMask;
    if (!inRam(pack, 4u + 4u * kEm00Entries) || rd32(rdram, pack) != kEm00Entries) return 0u;
    const uint32_t offset = rd32(rdram, pack + 4u + 4u * index);
    return offset ? ((pack + offset) & kRamMask) : 0u;
}

uint32_t playerOf(const uint8_t* rdram) { return rd32(rdram, kPlayerObj) & kRamMask; }

void moveGene(uint8_t* rdram, uint32_t gene, const float scale[3], float side, float forward, float turn, float facing) {
    const uint32_t pos = rd32(rdram, gene + kObjPos);
    if (!inRam(pos, 12u)) return;
    const float x = side * scale[0];
    const float z = forward * scale[2];
    const float c = std::cos(facing);
    const float s = std::sin(facing);
    if (x != 0.0f || z != 0.0f) {
        wrF(rdram, pos, rdF(rdram, pos) + x * c + z * s);
        wrF(rdram, pos + 8u, rdF(rdram, pos + 8u) - x * s + z * c);
    }
    if (turn != 0.0f) wrF(rdram, gene + 0x104u, wrapAngle(rdF(rdram, gene + 0x104u) + turn));
}

void writeScale(uint8_t* rdram, uint32_t actor, const float base[3], float f) {
    for (uint32_t i = 0; i < 3u; ++i) wrF(rdram, actor + kScaleX + 4u * i, base[i] * f);
}

bool resizeOurs(const uint8_t* rdram, const Resize& r) {
    return inRam(r.actor, 0x700u) && rd32(rdram, r.actor + kNumber) == r.number &&
           rdF(rdram, r.actor + kScaleY) == r.written;
}

void finishResizes(uint8_t* rdram) {
    for (Resize& r : g_resize) {
        if (r.active && resizeOurs(rdram, r)) writeScale(rdram, r.actor, r.base, 1.0f);
        r.active = false;
    }
}

void startResize(uint8_t* rdram, Resize& r, uint32_t actor, const float base[3], float target) {
    r = Resize{};
    if (target == 1.0f) return;
    r.actor = actor;
    r.number = rd32(rdram, actor + kNumber);
    std::memcpy(r.base, base, sizeof(r.base));
    r.target = target;
    r.written = rdF(rdram, actor + kScaleY);
    r.active = true;
}

void stepResizes(uint8_t* rdram) {
    for (Resize& r : g_resize) {
        if (!r.active) continue;
        if (!resizeOurs(rdram, r)) {
            r.active = false;
            continue;
        }
        const float target = (g_pair.live && (r.actor == g_pair.enemy || r.actor == g_pair.gene)) ? r.target : 1.0f;
        const float step = std::fabs(r.target - 1.0f) / static_cast<float>(kRampVblanks);
        r.now = r.now < target ? std::min(target, r.now + step) : std::max(target, r.now - step);
        writeScale(rdram, r.actor, r.base, r.now);
        r.written = rdF(rdram, r.actor + kScaleY);
        if (target == 1.0f && r.now == 1.0f) r.active = false;
    }
}

void ownScale(const uint8_t* rdram, uint32_t actor, float out[3]) {
    const Resize* mine = nullptr;
    for (const Resize& r : g_resize)
        if (r.active && r.actor == actor) mine = &r;
    for (uint32_t i = 0; i < 3u; ++i) out[i] = mine ? mine->base[i] : rdF(rdram, actor + kScaleX + 4u * i);
}

int sizeKeyOf(const Fit* f, float s) { return static_cast<int>(std::lround(s * 100.0f)) + (f && f->own ? 100000 : 0); }

const Fit* fitNow(const uint8_t* rdram, uint32_t enemy, int punish, int& sizeKey) {
    if (g_pair.enemy == enemy && g_pair.punish == punish && g_pair.live) {
        sizeKey = g_pair.sizeKey;
        return g_pair.fit;
    }
    const Fits* fits = fitsForPair(enemy, punish, pairBody(rdram, enemy, punish));
    if (!fits) return nullptr;
    float scale[3];
    ownScale(rdram, enemy, scale);
    const Anchor an = anchorFor(*fits, scale[1]);
    if (!an.any) return nullptr;
    sizeKey = sizeKeyOf(an.fit, an.scale);
    return an.fit;
}

int pickCamera(const Fit& fit, uint16_t motion) {
    static std::mt19937 s_rng{std::random_device{}()};
    static int s_last = -1;
    std::vector<int> ways;
    for (const Fit::CamPath& c : fit.cams)
        if (c.motion == motion && c.variant != s_last) ways.push_back(c.variant);
    if (ways.empty()) return s_last < 0 ? 0 : s_last;
    s_last = ways[std::uniform_int_distribution<size_t>(0, ways.size() - 1u)(s_rng)];
    return s_last;
}

gh_mot::Mat fromRotvec(const std::array<float, 3>& v) {
    const float a = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (a < 1e-6f) return {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const float x = v[0] / a, y = v[1] / a, z = v[2] / a;
    const float c = std::cos(a * kDegrees), s = std::sin(a * kDegrees), k = 1.0f - c;
    return {c + x * x * k,     x * y * k - z * s, x * z * k + y * s,
            y * x * k + z * s, c + y * y * k,     y * z * k - x * s,
            z * x * k - y * s, z * y * k + x * s, c + z * z * k};
}

std::array<float, 4> toQuat(const gh_mot::Mat& r) {
    std::array<float, 4> q{};
    const float t = r[0] + r[4] + r[8];
    if (t > 0.0f) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = {0.25f * s, (r[7] - r[5]) / s, (r[2] - r[6]) / s, (r[3] - r[1]) / s};
    } else if (r[0] > r[4] && r[0] > r[8]) {
        const float s = std::sqrt(1.0f + r[0] - r[4] - r[8]) * 2.0f;
        q = {(r[7] - r[5]) / s, 0.25f * s, (r[1] + r[3]) / s, (r[2] + r[6]) / s};
    } else if (r[4] > r[8]) {
        const float s = std::sqrt(1.0f + r[4] - r[0] - r[8]) * 2.0f;
        q = {(r[2] - r[6]) / s, (r[1] + r[3]) / s, 0.25f * s, (r[5] + r[7]) / s};
    } else {
        const float s = std::sqrt(1.0f + r[8] - r[0] - r[4]) * 2.0f;
        q = {(r[3] - r[1]) / s, (r[2] + r[6]) / s, (r[5] + r[7]) / s, 0.25f * s};
    }
    return q;
}

gh_mot::Mat fromQuat(const std::array<float, 4>& q) {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    return {1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - w * z),         2.0f * (x * z + w * y),
            2.0f * (x * y + w * z),         1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - w * x),
            2.0f * (x * z - w * y),         2.0f * (y * z + w * x),         1.0f - 2.0f * (x * x + y * y)};
}

gh_mot::Mat slerpMat(const gh_mot::Mat& a, const gh_mot::Mat& b, float u) {
    const auto qa = toQuat(a);
    auto qb = toQuat(b);
    float d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (d < 0.0f) {
        for (float& c : qb) c = -c;
        d = -d;
    }
    float ka = 1.0f - u, kb = u;
    if (d < 0.9995f) {
        const float th = std::acos(std::min(d, 1.0f));
        const float sn = std::sin(th);
        ka = std::sin((1.0f - u) * th) / sn;
        kb = std::sin(u * th) / sn;
    }
    std::array<float, 4> q{};
    float n = 0.0f;
    for (int i = 0; i < 4; ++i) {
        q[i] = qa[i] * ka + qb[i] * kb;
        n += q[i] * q[i];
    }
    n = std::sqrt(n);
    if (n > 0.0f)
        for (float& c : q) c /= n;
    return fromQuat(q);
}

struct PoseOverride {
    int bone = 0;
    int first = 0;
    int last = -1;
    std::vector<gh_mot::Mat> pre;
};

std::vector<PoseOverride> poseOverrides(const Fit& fit, uint16_t motion, bool gene, int frames, float money) {
    std::map<int, std::vector<const Pose*>> byBone;
    for (const Pose& p : fit.poses)
        if (p.motion == motion && p.gene == gene && !p.keys.empty()) byBone[p.bone].push_back(&p);
    std::vector<PoseOverride> out;
    for (auto& [bone, list] : byBone) {
        std::sort(list.begin(), list.end(), [](const Pose* a, const Pose* b) { return a->money < b->money; });
        const Pose* lo = list.front();
        const Pose* hi = list.back();
        for (const Pose* p : list)
            if (p->money <= money) lo = p;
        for (auto it = list.rbegin(); it != list.rend(); ++it)
            if ((*it)->money >= money) hi = *it;
        if (money <= list.front()->money) lo = hi = list.front();
        if (money >= list.back()->money) lo = hi = list.back();
        const float t = hi->money > lo->money ? (money - lo->money) / (hi->money - lo->money) : 0.0f;
        PoseOverride o;
        o.bone = bone;
        o.first = std::max(0, static_cast<int>(std::ceil(lo->keys.front().first)));
        o.last = std::min(frames - 1, static_cast<int>(lo->keys.back().first));
        o.pre.resize(static_cast<size_t>(frames), fromRotvec({0.0f, 0.0f, 0.0f}));
        for (int f = o.first; f <= o.last; ++f) {
            const auto a = lo->at(static_cast<float>(f));
            const auto b = hi->at(static_cast<float>(f));
            o.pre[static_cast<size_t>(f)] =
                fromRotvec({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t});
        }
        out.push_back(std::move(o));
    }
    return out;
}

std::vector<FloatPose> buildFloatPoses(const Fit& fit, uint16_t motion, bool gene, const std::vector<uint8_t>& m,
                                       float money) {
    std::vector<FloatPose> out;
    std::vector<gh_mot::Rec> own;
    if (!gh_mot::parse(m, own)) return out;
    std::map<int, std::vector<const Pose*>> byBone;
    for (const Pose& p : fit.poses)
        if (p.motion == motion && p.gene == gene && !p.keys.empty()) byBone[p.bone].push_back(&p);
    for (auto& [bone, list] : byBone) {
        std::sort(list.begin(), list.end(), [](const Pose* a, const Pose* b) { return a->money < b->money; });
        const Pose* lo = list.front();
        const Pose* hi = list.back();
        for (const Pose* p : list)
            if (p->money <= money) lo = p;
        for (auto it = list.rbegin(); it != list.rend(); ++it)
            if ((*it)->money >= money) hi = *it;
        if (money <= list.front()->money) lo = hi = list.front();
        if (money >= list.back()->money) lo = hi = list.back();
        const float t = hi->money > lo->money ? (money - lo->money) / (hi->money - lo->money) : 0.0f;
        const gh_mot::Rec* channel[3] = {};
        for (const gh_mot::Rec& r : own)
            if (r.bone == bone && (r.channel & 0x0Fu) >= 3u && (r.channel & 0x0Fu) <= 5u)
                channel[(r.channel & 0x0Fu) - 3u] = &r;
        FloatPose fp;
        fp.bone = bone;
        for (const auto& key : lo->keys) {
            const float time = key.first;
            if (time < 0.0f) continue;
            const auto a = lo->at(time);
            const auto b = hi->at(time);
            float e[3];
            for (int c = 0; c < 3; ++c) e[c] = channel[c] ? gh_mot::sample(*channel[c], time) : 0.0f;
            fp.keys.emplace_back(time,
                                 gh_mot::mul(fromRotvec({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t,
                                                         a[2] + (b[2] - a[2]) * t}),
                                             gh_mot::euler(e[0], e[1], e[2])));
        }
        if (!fp.keys.empty()) out.push_back(std::move(fp));
    }
    return out;
}

void setCamera(std::vector<uint8_t>& m, uint16_t frames, const Fit::CamPath& path) {
    const auto& keys = path.keys;
    const auto value = [&](float f, int i) {
        if (f <= keys.front().first) return keys.front().second[static_cast<size_t>(i)];
        if (f >= keys.back().first) return keys.back().second[static_cast<size_t>(i)];
        size_t k = 1u;
        while (keys[k].first < f) ++k;
        const float t = (f - keys[k - 1u].first) / (keys[k].first - keys[k - 1u].first);
        return keys[k - 1u].second[static_cast<size_t>(i)] +
               (keys[k].second[static_cast<size_t>(i)] - keys[k - 1u].second[static_cast<size_t>(i)]) * t;
    };
    for (int part = 0; part < 2; ++part) {
        for (int c = 0; c < 3; ++c) {
            std::vector<gh_mot::Rec> recs;
            if (!gh_mot::parse(m, recs)) return;
            const gh_mot::Rec* own = nullptr;
            for (const gh_mot::Rec& r : recs)
                if (r.bone == 27 + part && (r.channel & 0x0Fu) == c) own = &r;
            if (!own) continue;
            std::vector<float> delta(frames, 0.0f);
            for (int f = 0; f < frames && static_cast<float>(f) <= keys.back().first; ++f)
                delta[static_cast<size_t>(f)] =
                    value(static_cast<float>(f), part * 3 + c) - gh_mot::sample(*own, static_cast<float>(f));
            gh_mot::addCurve(m, 27 + part, c, delta, 1);
        }
    }
}

struct CurveEdit {
    int bone = 0;
    int component = 0;
    std::vector<float> delta;
};
struct PreEdit {
    int bone = 0;
    std::vector<gh_mot::Mat> pre;
    std::vector<gh_mot::Mat> post;
};

FloatSet editedFloats(const std::vector<gh_mot::Rec>& own, int frames, const std::vector<CurveEdit>& curves,
                      const std::vector<PreEdit>& pres) {
    FloatSet out;
    const int steps = 2 * (frames - 1);
    if (steps < 0) return out;
    auto ownRec = [&](int bone, int component) -> const gh_mot::Rec* {
        for (const gh_mot::Rec& r : own)
            if (r.bone == bone && (r.channel & 0x0Fu) == component) return &r;
        return nullptr;
    };
    auto deltaAt = [&](int bone, int component, float t) {
        float d = 0.0f;
        for (const CurveEdit& c : curves) {
            if (c.bone == bone && c.component == component && !c.delta.empty()) {
                const int n = static_cast<int>(c.delta.size());
                const int f = std::min(static_cast<int>(t), n - 1);
                const int g = std::min(f + 1, n - 1);
                const float u = t - static_cast<float>(static_cast<int>(t));
                d += c.delta[static_cast<size_t>(f)] + (c.delta[static_cast<size_t>(g)] - c.delta[static_cast<size_t>(f)]) * u;
            }
        }
        return d;
    };
    auto matAt = [](const std::vector<gh_mot::Mat>& v, float t) {
        if (v.empty()) return gh_mot::euler(0.0f, 0.0f, 0.0f);
        const int n = static_cast<int>(v.size());
        const int f = std::min(static_cast<int>(t), n - 1);
        const int g = std::min(f + 1, n - 1);
        const float u = t - static_cast<float>(static_cast<int>(t));
        return (u > 0.0f && f != g) ? slerpMat(v[static_cast<size_t>(f)], v[static_cast<size_t>(g)], u)
                                    : v[static_cast<size_t>(f)];
    };
    std::set<int> preBones;
    for (const PreEdit& p : pres) {
        preBones.insert(p.bone);
        FloatPose fp;
        fp.bone = p.bone;
        const gh_mot::Rec* rec[3] = {ownRec(p.bone, 3), ownRec(p.bone, 4), ownRec(p.bone, 5)};
        for (int i = 0; i <= steps; ++i) {
            const float t = 0.5f * static_cast<float>(i);
            float e[3];
            for (int c = 0; c < 3; ++c)
                e[c] = (rec[c] ? gh_mot::sample(*rec[c], t) : 0.0f) + deltaAt(p.bone, 3 + c, t);
            gh_mot::Mat r = gh_mot::mul(matAt(p.pre, t), gh_mot::euler(e[0], e[1], e[2]));
            if (!p.post.empty()) r = gh_mot::mul(r, matAt(p.post, t));
            fp.keys.emplace_back(t, r);
        }
        out.poses.push_back(std::move(fp));
    }
    for (const CurveEdit& c : curves) {
        const bool rotation = c.component >= 3 && c.component <= 5;
        if ((rotation && preBones.count(c.bone)) || (!rotation && !(c.bone == 0 && (c.component == 1 || c.component == 2))))
            continue;
        if (std::any_of(out.channels.begin(), out.channels.end(),
                        [&](const FloatChannel& f) { return f.bone == c.bone && f.component == c.component; }))
            continue;
        const gh_mot::Rec* rec = ownRec(c.bone, c.component);
        if (!rotation && !rec) continue;
        FloatChannel fc;
        fc.bone = c.bone;
        fc.component = c.component;
        for (int i = 0; i <= steps; ++i) {
            const float t = 0.5f * static_cast<float>(i);
            fc.values.push_back((rec ? gh_mot::sample(*rec, t) : 0.0f) + deltaAt(c.bone, c.component, t));
        }
        out.channels.push_back(std::move(fc));
    }
    return out;
}

uint32_t rewriteMotion(uint8_t* rdram, uint32_t motion, const Track& track, const Fit& fit, uint32_t body, int punish,
                       int sizeKey) {
    const bool posed = fit.hasPoses(track.motion, track.gene);
    const float money = std::clamp(gh_money, 0.85f, 1.30f);
    const int camVariant = (track.gene && fit.frontCam && fit.cam(track.motion, g_pair.camVariant)) ? g_pair.camVariant : -1;
    const auto key = std::make_tuple(body, punish, track.motion, track.gene, sizeKey,
                                     posed ? static_cast<int>(std::lround(money * 100.0f)) : 0, camVariant);
    if (const auto it = g_copies.find(key); it != g_copies.end()) return it->second;

    const uint32_t length = gh_mot::motionLength(rdram + motion, kRamSize - motion);
    if (length == 0u || length > 0x10000u) return 0u;
    std::vector<uint8_t> m(rdram + motion, rdram + motion + length);
    uint16_t frames = 0;
    std::memcpy(&frames, m.data() + 4u, 2);
    if (frames == 0u) return 0u;

    std::vector<gh_mot::Rec> ownRecs;
    if (posed) gh_mot::parse(m, ownRecs);
    std::vector<CurveEdit> curveEdits;
    std::vector<PreEdit> preEdits;
    auto addCurve = [&](int bone, int component, const std::vector<float>& delta) {
        gh_mot::addCurve(m, bone, component, delta, 1);
        if (posed) curveEdits.push_back({bone, component, delta});
    };
    auto preRotate = [&](int bone, const std::vector<gh_mot::Mat>& pre, const std::vector<gh_mot::Mat>& post = {}) {
        gh_mot::preRotate(m, bone, pre, 1, post);
        if (posed) preEdits.push_back({bone, pre, post});
    };

    std::vector<float> height(frames), bend(frames), lift(frames), back(frames), tilt(frames), legs(frames);
    std::vector<float> feet(frames), thighs(frames), knees(frames);
    constexpr int kPoseBones[7] = {1, 13, 12, 7, 6, 14, 8};
    std::vector<gh_mot::Mat> pose[7];
    std::vector<gh_mot::Mat> twist;
    bool anyHeight = false, anyBend = false, anyPose = false, anyTwist = false, anyLift = false, anyLegs = false;
    bool anyFeet = false, anyFold = false;

    for (int f = 0; f < frames; ++f) {
        float v[kValues];
        track.at(static_cast<float>(f), v);
        const size_t fi = static_cast<size_t>(f);
        height[fi] = track.gene ? (v[3] + v[13]) : v[0];
        lift[fi] = track.gene ? v[13] : 0.0f;
        anyLift = anyLift || lift[fi] != 0.0f;
        bend[fi] = track.gene ? 0.0f : v[1] * kDegrees;
        anyHeight = anyHeight || height[fi] != 0.0f;
        anyBend = anyBend || bend[fi] != 0.0f;
        if (!track.gene) {
            back[fi] = -v[2];
            tilt[fi] = v[3] * kDegrees;
            legs[fi] = std::clamp(v[4], 0.0f, 1.0f);
            anyLegs = anyLegs || back[fi] != 0.0f || tilt[fi] != 0.0f || legs[fi] != 0.0f;
            feet[fi] = -v[5];
            thighs[fi] = v[6] * kDegrees;
            knees[fi] = v[7] * kDegrees;
            anyFeet = anyFeet || feet[fi] != 0.0f;
            anyFold = anyFold || thighs[fi] != 0.0f || knees[fi] != 0.0f;
            continue;
        }
        float a[8];
        for (int i = 0; i < 8; ++i) {
            a[i] = v[4 + i] * kDegrees;
            anyPose = anyPose || a[i] != 0.0f;
        }
        pose[0].push_back(gh_mot::mul(gh_mot::rotZ(a[1]), gh_mot::rotX(a[0])));
        pose[1].push_back(gh_mot::mul(gh_mot::rotZ(a[2]), gh_mot::rotY(a[3])));
        pose[2].push_back(gh_mot::mul(gh_mot::rotZ(a[2] * 0.5f), gh_mot::rotY(a[3] * 0.5f)));
        pose[3].push_back(gh_mot::mul(gh_mot::rotZ(-a[5]), gh_mot::rotY(-a[6])));
        pose[4].push_back(gh_mot::mul(gh_mot::rotZ(-a[5] * 0.5f), gh_mot::rotY(-a[6] * 0.5f)));
        pose[5].push_back(gh_mot::rotY(a[4]));
        pose[6].push_back(gh_mot::rotY(-a[7]));
        twist.push_back(gh_mot::rotX(v[12] * kDegrees * 0.5f));
        anyTwist = anyTwist || v[12] != 0.0f;
    }

    std::vector<std::pair<int, std::vector<gh_mot::Mat>>> extra;
    std::vector<FloatPose> floats;
    if (posed) {
        floats = buildFloatPoses(fit, track.motion, track.gene, m, money);
        for (PoseOverride& o : poseOverrides(fit, track.motion, track.gene, frames, money)) {
            int slot = -1;
            for (int i = 0; i < 7 && track.gene; ++i)
                if (kPoseBones[i] == o.bone) slot = i;
            if (slot < 0) {
                extra.emplace_back(o.bone, std::move(o.pre));
                continue;
            }
            for (int f = o.first; f <= o.last; ++f) pose[slot][static_cast<size_t>(f)] = o.pre[static_cast<size_t>(f)];
            anyPose = true;
        }
    }

    const Fit::CamPath* camera = (track.gene && fit.frontCam) ? fit.cam(track.motion, g_pair.camVariant) : nullptr;
    if (!anyHeight && !anyBend && !anyPose && !anyTwist && !anyLegs && !anyFeet && !anyFold && extra.empty() && !camera) {
        g_copies[key] = 0u;
        return 0u;
    }

    if (anyHeight) addCurve(0, 1, height);
    if (anyLift)
        for (int bone : {20, 24}) addCurve(bone, 1, lift);
    if (anyBend) addCurve(1, 3, bend);
    if (anyLegs) {
        std::vector<gh_mot::Rec> recs;
        gh_mot::parse(m, recs);
        auto scaled = [&](int bone, int component, float k) {
            std::vector<float> d(frames, 0.0f);
            for (const gh_mot::Rec& r : recs)
                if (r.bone == bone && (r.channel & 0x0Fu) == component)
                    for (int f = 0; f < frames; ++f)
                        d[static_cast<size_t>(f)] = -k * legs[static_cast<size_t>(f)] * gh_mot::sample(r, static_cast<float>(f));
            return d;
        };
        addCurve(0, 2, back);
        addCurve(17, 3, tilt);
        addCurve(18, 4, scaled(18, 4, 1.0f));
        addCurve(20, 0, scaled(20, 0, kFeetIn));
        addCurve(22, 4, scaled(22, 4, 1.0f));
        addCurve(24, 0, scaled(24, 0, kFeetIn));
    }
    if (anyFeet) {
        std::vector<gh_mot::Rec> recs;
        gh_mot::parse(m, recs);
        for (int bone : {20, 24})
            if (std::any_of(recs.begin(), recs.end(),
                            [&](const gh_mot::Rec& r) { return r.bone == bone && (r.channel & 0x0Fu) == 2u; }))
                addCurve(bone, 2, feet);
    }
    if (anyFold) {
        for (int bone : {18, 22}) addCurve(bone, 3, thighs);
        for (int bone : {19, 23}) addCurve(bone, 3, knees);
    }
    if (anyPose)
        for (int i = 0; i < 7; ++i) preRotate(kPoseBones[i], pose[i]);
    if (anyTwist)
        for (int bone : {15, 16}) preRotate(bone, {}, twist);
    for (const auto& [bone, pre] : extra) preRotate(bone, pre);
    if (camera) setCamera(m, frames, *camera);

    const uint32_t size = (static_cast<uint32_t>(m.size()) + 0x3Fu) & ~0x3Fu;
    if (size > kRewriteAreaEnd - kRewriteArea) return 0u;
    if (g_areaAt + size > kRewriteAreaEnd) {
        g_copies.clear();
        g_floatPoses.clear();
        g_sampledAt.clear();
        g_areaAt = kRewriteArea;
    }
    const uint32_t at = g_areaAt;
    std::memcpy(rdram + at, m.data(), m.size());
    g_areaAt += size;
    g_copies[key] = at;
    if (posed) {
        FloatSet set = editedFloats(ownRecs, frames, curveEdits, preEdits);
        for (FloatPose& f : floats) set.poses.push_back(std::move(f));
        if (!set.poses.empty() || !set.channels.empty()) g_floatPoses[at] = std::move(set);
    }
    return at;
}

}  // namespace

size_t loadFromText(const std::string& text, const char* sourceName) {
    g_fits.clear();
    g_ownFits.clear();
    g_variants.clear();
    g_variantOf.clear();
    g_bodyNames.clear();
    g_core.clear();

    std::istringstream in(text);
    std::string line;
    Fit* fit = nullptr;
    size_t count = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string kind;
        fields >> kind;
        if (kind == "fit") {
            std::string name, bodies, token;
            fields >> name >> bodies;
            int punish = -1;
            for (int i = 0; i < kPunishCount; ++i)
                if (name == kFileNames[i]) punish = i;
            auto made = std::make_shared<Fit>();
            while (fields >> token && token[0] != '#') {
                if (token == "off")
                    made->off = true;
                else if (token == "gorilla")
                    made->gorilla = true;
                else if (token == "own")
                    made->own = true;
                else if (token == "frontcam")
                    made->frontCam = true;
                else if (token.rfind("node=", 0) == 0)
                    made->node = token.substr(5, 8);
                else if (token == "bust=detail")
                    made->node = kDetailBust;
                else if (token.rfind("scale=", 0) == 0)
                    made->scale = std::strtof(token.c_str() + 6, nullptr);
                else if (token.rfind("size=", 0) == 0)
                    made->size = std::clamp(std::strtof(token.c_str() + 5, nullptr), 0.9f, 1.1f);
            }
            fit = nullptr;
            std::istringstream keys(bodies);
            std::string body;
            while (punish >= 0 && std::getline(keys, body, ',')) {
                if (uint32_t key = static_cast<uint32_t>(std::strtoul(body.c_str(), nullptr, 16))) {
                    if (!made->node.empty()) {
                        uint32_t h = 2166136261u;
                        for (int i = 0; i < 4; ++i) h = (h ^ ((key >> (8 * i)) & 0xFFu)) * 16777619u;
                        for (const char c : made->node) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
                        h = h ? h : 1u;
                        auto& list = g_variants[fitKey(punish, key)];
                        if (std::none_of(list.begin(), list.end(), [&](const auto& v) { return v.second == h; }))
                            list.emplace_back(made->node, h);
                        g_variantOf[h] = {key, made->node};
                        key = h;
                    }
                    (made->own ? g_ownFits : g_fits)[fitKey(punish, key)].push_back(made);
                    fit = made.get();
                }
            }
            count += (fit != nullptr) ? 1u : 0u;
        } else if (kind == "body") {
            std::string bodies, name;
            fields >> bodies >> name;
            std::istringstream keys(bodies);
            std::string body;
            while (std::getline(keys, body, ','))
                if (const uint32_t key = static_cast<uint32_t>(std::strtoul(body.c_str(), nullptr, 16)))
                    g_bodyNames[key] = name;
        } else if (kind == "core") {
            std::string core, body;
            fields >> core >> body;
            const auto key = static_cast<uint32_t>(std::strtoul(core.c_str(), nullptr, 16));
            const auto to = static_cast<uint32_t>(std::strtoul(body.c_str(), nullptr, 16));
            if (key && to) g_core[key] = to;
        } else if (fit && kind == "pose") {
            Pose p;
            std::string who, item;
            unsigned motion = 0;
            fields >> who >> motion >> p.money >> p.bone;
            p.gene = (who == "gene");
            p.motion = static_cast<uint16_t>(motion);
            while (fields >> item) {
                std::array<float, 3> v{};
                if (std::sscanf(item.c_str(), "%*f:%f,%f,%f", &v[0], &v[1], &v[2]) == 3)
                    p.keys.emplace_back(std::strtof(item.c_str(), nullptr), v);
            }
            if (!p.keys.empty() && p.bone > 0 && p.bone < 64) fit->poses.push_back(std::move(p));
        } else if (fit && kind == "cam") {
            Fit::CamPath path;
            unsigned motion = 0;
            std::string item;
            fields >> motion >> path.variant;
            path.motion = static_cast<uint16_t>(motion);
            while (fields >> item) {
                std::array<float, 6> v{};
                if (std::sscanf(item.c_str(), "%*f:%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6)
                    path.keys.emplace_back(std::strtof(item.c_str(), nullptr), v);
            }
            if (!path.keys.empty()) fit->cams.push_back(std::move(path));
        } else if (fit && kind == "bust") {
            unsigned motion = 0;
            std::string item;
            fields >> motion;
            fit->bustMotion = static_cast<uint16_t>(motion);
            while (fields >> item) {
                const size_t colon = item.find(':');
                if (colon != std::string::npos)
                    fit->bust.emplace_back(std::strtof(item.c_str(), nullptr),
                                           std::strtof(item.c_str() + colon + 1u, nullptr));
            }
        } else if (fit && (kind == "gene" || kind == "victim")) {
            Track track;
            track.gene = (kind == "gene");
            unsigned motion = 0;
            fields >> motion;
            track.motion = static_cast<uint16_t>(motion);
            std::string item;
            while (fields >> item) {
                Key k;
                const size_t colon = item.find(':');
                if (colon == std::string::npos) continue;
                k.frame = std::strtof(item.c_str(), nullptr);
                const char* at = item.c_str() + colon + 1u;
                for (int c = 0; c < kValues && *at; ++c) {
                    char* end = nullptr;
                    k.v[c] = std::strtof(at, &end);
                    at = (*end == ',') ? (end + 1) : end;
                }
                track.keys.push_back(k);
            }
            if (!track.keys.empty()) fit->tracks.push_back(std::move(track));
        }
    }
    for (auto* map : {&g_fits, &g_ownFits})
        for (auto& [key, fits] : *map)
            std::stable_sort(fits.begin(), fits.end(), [](const auto& a, const auto& b) { return a->scale < b->scale; });

    g_loaded = count > 0u;
    if (sourceName)
        LOGR("punish fit: loaded %zu fits for %zu body/punish entries from %s", count, g_fits.size(), sourceName);
    return count;
}

void init() {
    if (g_loaded) return;
#ifdef PS2RECOMP_ANDROID
    std::vector<uint8_t> bytes;
    if (!ps2::android_host::ReadAssetBytes("punish_fit.txt", bytes)) {
        LOGR("punish fit: punish_fit.txt not found in APK assets");
        return;
    }
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    loadFromText(text, "APK assets/punish_fit.txt");
#else
    std::error_code ec;
    const std::filesystem::path overridePath = app::ExeDir() / "punish_fit.txt";
    const std::filesystem::path shippedPath = app::ExeDir() / "resources" / "punish_fit.txt";
    const std::filesystem::path& file = std::filesystem::exists(overridePath, ec) ? overridePath : shippedPath;
    std::ifstream in(file);
    if (!in) {
        LOGR("punish fit: %s not found", file.string().c_str());
        return;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    loadFromText(ss.str(), file.string().c_str());
#endif
}

void setChanged(uint32_t enemy, bool changed) {
    enemy &= kRamMask;
    for (Changed& c : g_changed) {
        if (c.enemy == enemy) {
            c.changed = changed;
            return;
        }
    }
    g_changed[g_changedNext] = Changed{enemy, changed};
    g_changedNext = (g_changedNext + 1u) % std::size(g_changed);
}

bool doesntFit(const uint8_t* rdram, uint32_t enemy, int punish) {
    if (!gh_buck_breaker || punish < 0 || punish >= kPunishCount || !inRam(enemy, 0x700u)) return false;
    enemy &= kRamMask;
    const Fits* fits = fitsFor(punish, variantOf(rdram, enemy, punish, bodyOf(rdram, enemy)));
    if (!fits) return false;
    float scale[3];
    ownScale(rdram, enemy, scale);
    return !anchorFor(*fits, scale[1]).within;
}

bool suplexAsGorilla(const uint8_t* rdram, uint32_t enemy) {
    if (!gh_buck_breaker || !inRam(enemy, 0x700u)) return false;
    enemy &= kRamMask;
    const Fit* fit = fitFor(Suplex, variantOf(rdram, enemy, Suplex, bodyOf(rdram, enemy)));
    return fit && fit->gorilla;
}

bool suplexIsChestGrab(const uint8_t* rdram, uint32_t enemy) {
    if (!gh_buck_breaker || !inRam(enemy, 0x700u)) return false;
    enemy &= kRamMask;
    const Fit* fit = fitFor(Suplex, variantOf(rdram, enemy, Suplex, bodyOf(rdram, enemy)));
    return fit && fit->frontCam && !fit->off;
}

float bustHold(const uint8_t* rdram, uint32_t model) {
    const Fit* fit = g_pair.fit;
    if (!g_pair.live || !fit || fit->bust.empty() || (model & kRamMask) != g_pair.enemy || !g_pair.geneTrack ||
        g_pair.geneTrack->motion != fit->bustMotion || !inRam(g_pair.gene, 0x700u) ||
        (rd32(rdram, g_pair.gene + kMotionPlaying) & kRamMask) != g_pair.geneMotionPtr)
        return 0.0f;
    const float frame = rdF(rdram, g_pair.gene + kMotionFrame);
    const auto& b = fit->bust;
    if (frame <= b.front().first || frame >= b.back().first)
        return frame <= b.front().first ? b.front().second : b.back().second;
    size_t i = 1u;
    while (b[i].first < frame) ++i;
    const float t = (frame - b[i - 1u].first) / (b[i].first - b[i - 1u].first);
    return std::clamp(b[i - 1u].second + (b[i].second - b[i - 1u].second) * t, 0.0f, 1.0f);
}

void frame(ps2::CpuContext& ctx) {
    uint8_t* rdram = ctx.rdram;
    stepResizes(rdram);
    if (!g_pair.live) return;
    const uint32_t gene = playerOf(rdram);
    if (gene != g_pair.gene || !inRam(gene, 0x700u) || rdram[gene + kObjMode] != 0u ||
        rdram[gene + kObjMode + 1u] != kGenePhase[g_pair.punish] || (rd32(rdram, gene + kCaught) & kRamMask) != g_pair.enemy) {
        g_pair.live = false;
        return;
    }
    if (!g_pair.geneTrack || (rd32(rdram, gene + kMotionPlaying) & kRamMask) != g_pair.geneMotionPtr) return;
    float v[kValues];
    g_pair.geneTrack->at(rdF(rdram, gene + kMotionFrame), v);
    const float want[3] = {v[0], v[1], v[2] * kDegrees};
    if (want[0] == g_pair.applied[0] && want[1] == g_pair.applied[1] && want[2] == g_pair.applied[2]) return;
    const float facing = wrapAngle(rdF(rdram, gene + 0x104u) - g_pair.applied[2]);
    moveGene(rdram, gene, g_pair.placeScale, want[1] - g_pair.applied[1], want[0] - g_pair.applied[0],
             want[2] - g_pair.applied[2], facing);
    std::memcpy(g_pair.applied, want, sizeof(want));
}

void onMotionSample(ps2::CpuContext& ctx) {
    if (g_floatPoses.empty()) return;
    const uint8_t* rdram = ctx.rdram;
    const uint32_t actor = ctx.gpr[4].u32[0] & kRamMask;
    if (!inRam(actor, 0x700u) || !g_floatPoses.count(rd32(rdram, actor + kMotionPlaying) & kRamMask)) return;
    g_sampledAt[actor] = rdF(rdram, actor + kMotionFrame);
}

}  // namespace gh_punish_fit

// ---- EE_FUNC overrides ------------------------------------------------------------------------------------------

// Punish pair alignment (0x001299F0).
EE_FUNC(sub_001299F0) {
    using namespace gh_punish_fit;
    uint8_t* rdram = ctx.rdram;
    const uint32_t ra = ctx.gpr[31].u32[0];
    const Call* call = nullptr;
    for (const Call& c : kCalls)
        if (c.ra == ra) call = &c;
    const uint32_t gene = ctx.gpr[4].u32[0] & kRamMask;
    const uint32_t enemy = ctx.gpr[5].u32[0] & kRamMask;
    if (!call || !inRam(gene, 0x700u) || !inRam(enemy, 0x700u)) {
        __imp__sub_001299F0(ctx);
        return;
    }

    const uint32_t body = pairBody(rdram, enemy, call->punish);
    const bool first = (call->geneMotion == kMotions[call->punish].gene[0]);
    const bool newPair = first || g_pair.enemy != enemy || g_pair.punish != call->punish || g_pair.gene != gene;
    if (newPair) g_pairOn = gh_buck_breaker;
    if (!g_pairOn) {
        if (newPair) {
            finishResizes(rdram);
            g_pair = Pair{};
            g_pair.punish = call->punish;
            g_pair.gene = gene;
            g_pair.enemy = enemy;
        }
        __imp__sub_001299F0(ctx);
        return;
    }

    if (newPair) {
        finishResizes(rdram);
        ownScale(rdram, enemy, g_pair.baseScale);
        std::memcpy(g_pair.placeScale, g_pair.baseScale, sizeof(g_pair.placeScale));
        const Fits* fits = fitsForPair(enemy, call->punish, body);
        const Anchor an = fits ? anchorFor(*fits, g_pair.baseScale[1]) : Anchor{};
        g_pair.fit = an.fit;
        g_pair.camVariant = an.fit ? pickCamera(*an.fit, call->geneMotion) : 0;
        g_pair.sizeKey = sizeKeyOf(an.fit, an.scale);
        g_pair.live = an.any;
        if (an.any) {
            const float e = an.scale * an.k / g_pair.baseScale[1];
            for (int i = 0; i < 3; ++i) g_pair.placeScale[i] = g_pair.baseScale[i] * e;
            startResize(rdram, g_resize[0], enemy, g_pair.baseScale, e * (an.fit ? an.fit->size : 1.0f));
            float geneBase[3];
            ownScale(rdram, gene, geneBase);
            startResize(rdram, g_resize[1], gene, geneBase, an.k);
        }
    }

    const Track* track = g_pair.fit ? g_pair.fit->find(call->geneMotion, true) : nullptr;
    float v[kValues] = {};
    if (track) track->at(0.0f, v);
    const float turn = v[2] * kDegrees;
    const uint32_t mode = ctx.gpr[7].u32[0];
    if (mode == 1u) {
        if (turn != 0.0f) wrF(rdram, gene + 0x104u, wrapAngle(rdF(rdram, gene + 0x104u) - turn));
    } else {
        ctx.fpr[12] = std::bit_cast<uint32_t>(std::bit_cast<float>(ctx.fpr[12]) + turn);
    }

    float held[3];
    for (uint32_t i = 0; i < 3u; ++i) held[i] = rdF(rdram, enemy + kScaleX + 4u * i);
    if (g_pair.live) writeScale(rdram, enemy, g_pair.placeScale, 1.0f);
    __imp__sub_001299F0(ctx);
    if (g_pair.live) writeScale(rdram, enemy, held, 1.0f);

    const float facing = wrapAngle(rdF(rdram, gene + 0x104u) - (mode == 1u ? 0.0f : turn));
    moveGene(rdram, gene, g_pair.placeScale, v[1], v[0], mode == 1u ? turn : 0.0f, facing);

    g_pair.punish = call->punish;
    g_pair.gene = gene;
    g_pair.enemy = enemy;
    g_pair.body = body;
    g_pair.geneTrack = track;
    g_pair.geneMotionPtr = 0u;
    g_pair.applied[0] = v[0];
    g_pair.applied[1] = v[1];
    g_pair.applied[2] = turn;
}

// Motion start (0x002A8578): substitute rewritten punish motions for Gene & caught enemy.
EE_FUNC(sub_002A8578) {
    using namespace gh_punish_fit;
    uint8_t* rdram = ctx.rdram;
    const uint32_t actor = ctx.gpr[4].u32[0] & kRamMask;
    const uint32_t motion = ctx.gpr[5].u32[0] & kRamMask;
    if (inRam(actor, 0x700u) && inRam(motion, 8u)) {
        const uint32_t gene = playerOf(rdram);
        if (inRam(gene, 0x700u)) {
            const bool isGene = (actor == gene);
            const uint32_t enemy = isGene ? (rd32(rdram, gene + kCaught) & kRamMask) : actor;
            if (inRam(enemy, 0x700u) && (isGene || (rd32(rdram, gene + kCaught) & kRamMask) == actor)) {
                bool done = false;
                for (int p = 0; p < kPunishCount && !done; ++p) {
                    const uint16_t* list = isGene ? kMotions[p].gene : kMotions[p].victim;
                    for (int i = 0; i < 4 && list[i]; ++i) {
                        if (motionEntry(rdram, enemy, list[i]) != motion) continue;
                        done = true;
                        if (!pairOn(enemy, p, i == 0)) break;
                        const uint32_t body = pairBody(rdram, enemy, p);
                        int sizeKey = 100;
                        const Fit* fit = fitNow(rdram, enemy, p, sizeKey);
                        const Track* track = fit ? fit->find(list[i], isGene) : nullptr;
                        uint32_t started = motion;
                        if (track) {
                            if (const uint32_t copy = rewriteMotion(rdram, motion, *track, *fit, body, p, sizeKey)) {
                                started = copy;
                                ctx.gpr[5].s64[0] = static_cast<int32_t>(copy);
                            }
                        }
                        if (isGene && g_pair.live && g_pair.enemy == enemy && g_pair.punish == p) {
                            g_pair.geneTrack = track;
                            g_pair.geneMotionPtr = started;
                        }
                        break;
                    }
                }
            }
        }
    }
    gh_npc_poses_mod::onStartMotion(ctx);
    __imp__sub_002A8578(ctx);
}

void gh_call_start_motion_orig(ps2::CpuContext& ctx) { __imp__sub_002A8578(ctx); }

// cModel::calcParts (0x00149EB8): apply float-precision posed bones before matrix evaluation.
EE_FUNC(sub_00149EB8) {
    using namespace gh_punish_fit;
    if (!g_floatPoses.empty()) {
        uint8_t* rdram = ctx.rdram;
        const uint32_t model = ctx.gpr[4].u32[0] & kRamMask;
        if (inRam(model, 0x700u)) {
            const auto it = g_floatPoses.find(rd32(rdram, model + kMotionPlaying) & kRamMask);
            const auto at = g_sampledAt.find(model);
            if (it != g_floatPoses.end() && at != g_sampledAt.end()) {
                uint32_t parts[64];
                const int n = readParts(rdram, model, parts);
                const float t = at->second;
                for (const FloatChannel& c : it->second.channels) {
                    if (c.bone >= n || c.values.empty() || !(t >= 0.0f)) continue;
                    const float x = 2.0f * t;
                    const int last = static_cast<int>(c.values.size()) - 1;
                    const int i = std::min(static_cast<int>(x), last);
                    const int j = std::min(i + 1, last);
                    const float v = c.values[static_cast<size_t>(i)] +
                                    (c.values[static_cast<size_t>(j)] - c.values[static_cast<size_t>(i)]) *
                                        (x - static_cast<float>(static_cast<int>(x)));
                    if (c.component >= 3) {
                        const uint32_t a = parts[c.bone] + kPartRotation + 4u * static_cast<uint32_t>(c.component - 3);
                        wrF(rdram, a, gh_mot::nearAngle(v, rdF(rdram, a)));
                    } else if (const uint32_t anchor = rd32(rdram, parts[c.bone] + kPartAnchor) & kRamMask;
                               inRam(anchor, 16u)) {
                        wrF(rdram, anchor + 4u * static_cast<uint32_t>(c.component), v);
                    }
                }
                for (const FloatPose& p : it->second.poses) {
                    const auto& k = p.keys;
                    if (p.bone >= n || !(t >= k.front().first) || t > k.back().first) continue;
                    size_t i = 0u;
                    while (i + 1u < k.size() && k[i + 1u].first <= t) ++i;
                    const float span = (i + 1u < k.size()) ? (k[i + 1u].first - k[i].first) : 0.0f;
                    const float u = span > 0.0f ? (t - k[i].first) / span : 0.0f;
                    const gh_mot::Mat r = u > 0.0f ? slerpMat(k[i].second, k[i + 1u].second, u) : k[i].second;
                    float e[3];
                    gh_mot::toEuler(r, e[0], e[1], e[2]);
                    const uint32_t rotAt = parts[p.bone] + kPartRotation;
                    for (int c = 0; c < 3; ++c)
                        wrF(rdram, rotAt + 4u * static_cast<uint32_t>(c),
                            gh_mot::nearAngle(e[c], rdF(rdram, rotAt + 4u * static_cast<uint32_t>(c))));
                }
            }
        }
    }
    __imp__sub_00149EB8(ctx);
}
