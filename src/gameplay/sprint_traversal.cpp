// God Hand: Rearmed's "Busta-Chan Jive" (src/kamite/sprint_traversal.cpp, GPL-3):
// During Gene's sprint attacks (phase 12: dive motion 523, flying kick 390, slide 525), lets Gene vault or slide
// through marked stage collision groups & wall windows defined in resources/sprint_traversal.txt, lifts Gene's drawn
// model smoothly over high window sills, and triggers linked room jumps (e.g. r503 -> r509) through RoomJmpTbl.dat.
#include "game_options.h"

#include "../common/guest_call.h"
#include "app/app.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#endif

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

bool gh_sprint_traversal = false;

namespace {
constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

constexpr uint32_t kScroll = 0x5CAE50u;
constexpr uint32_t kScrHeader = 0x00u, kScrGroups = 0x04u, kScrPolys = 0x14u;
constexpr uint32_t kHdrGroupCount = 0x20u, kHdrPolyCount = 0x28u;
constexpr uint32_t kGroupStride = 0x14u, kGroupFirst = 0x08u, kGroupCount = 0x0Au, kGroupName = 0x0Cu;
constexpr uint32_t kPolyStride = 0x14u, kPolyFlags = 0x10u, kPolyOff = 2u;

constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kRoom = kGameWork + 0x5B0u;
constexpr uint32_t kVblankDivider = kGameWork + 0x569u;
constexpr uint32_t kFlags5D8 = kGameWork + 0x5D8u;
constexpr uint32_t kFlags5E4 = kGameWork + 0x5E4u;
constexpr uint32_t kRoomJumpTable = kGameWork + 0x5A4u;
constexpr uint32_t kPlayerObj = kGameWork + 0x5F4u;
constexpr uint32_t kSubScrPtr = 0x3BD930u;

constexpr uint32_t kPos = 0xF0u, kRot = 0x100u, kPhase = 0x2F5u, kMotionPack = 0x304u;
constexpr uint32_t kMotionFrame = 0x41Cu, kMotion = 0x428u;
constexpr uint8_t kSprintAttackPhase = 12u;

constexpr int kJump = 1;
constexpr int kSlide = 2;
constexpr int kDiveMotion = 523;
constexpr int kJumpMotions[] = {kDiveMotion, 390};
constexpr int kSlideMotions[] = {525};

constexpr float kWindowMargin = 1.0f;
constexpr float kWindowFloor = 0.6f;
constexpr float kDiveClears = 0.95f;
constexpr float kLiftStep = 0.125f;
constexpr float kDiveBottom[] = {0.15f, 0.15f, 0.15f, 0.15f, 0.15f, 0.17f, 0.21f, 0.27f,
                                 0.40f, 0.62f, 0.75f, 0.84f, 0.92f, 0.97f, 1.00f};

constexpr uint32_t kForcedDoorJump = 0x001FFF30u;
constexpr uint32_t kDoor = 0x00583EC0u;
constexpr uint32_t kLanding = 0x000FFF00u;
constexpr uint32_t kFadeBlack = 2u;
constexpr float kPi = 3.1415927f;

struct Window {
    float x = 0.0f, y = 0.0f, z = 0.0f, dx = 1.0f, dz = 0.0f;
    float offset = 0.0f, sill = 0.4f, width = 1.2f, height = 1.4f, depth = 0.0f;
    int passes = kJump;
    bool twoWay = true;
    int side = 1;
    int toRoom = -1, toPoint = 0;
    bool linked() const { return toRoom >= 0; }
};

int windowSide(const Window& w, float fx, float fz) { return (fx * -w.dz + fz * w.dx >= 0.0f) ? 1 : -1; }

using Key = std::pair<uint16_t, std::string>;
using Windows = std::vector<Window>;

std::mutex g_mutex;
std::map<Key, int> g_marks;
std::map<Key, Windows> g_windows;
bool g_loaded = false;

int g_latchKind = 0;
bool g_latchOn = false;
std::vector<uint32_t> g_switched;
uint16_t g_cacheRoom = 0xFFFFu;
uint32_t g_cacheGroups = 0u;
std::vector<std::pair<uint32_t, int>> g_cache;
uint16_t g_winRoom = 0xFFFFu;
Windows g_winCache;

uint32_t g_liftPos = 0u;
float g_liftWas = 0.0f;
float g_liftNow = 0.0f;

struct PendingJump {
    uint16_t room = 0xFFFFu;
    int toRoom = -1, toPoint = 0;
    int wait = 0;
} g_pending;
std::vector<float> g_lastAcross;

bool inRam(uint32_t a, uint32_t size) {
    a &= 0x1FFFFFFFu;
    return a >= 0x100000u && a + size <= kRamSize;
}
uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v = 0u;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
uint16_t rd16(const uint8_t* ram, uint32_t a) {
    uint16_t v = 0u;
    std::memcpy(&v, ram + (a & kRamMask), 2);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
float rdF(const uint8_t* ram, uint32_t a) {
    float v = 0.0f;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* ram, uint32_t a, float v) { std::memcpy(ram + (a & kRamMask), &v, 4); }

std::string oneWord(std::string s) {
    std::replace(s.begin(), s.end(), ' ', '_');
    return s;
}

void parseStream(std::istream& in) {
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string room, group, word;
        if (!(words >> room >> group) || room.empty() || room[0] == '#' || (room[0] != 'r' && room[0] != 'R'))
            continue;
        const unsigned long id = std::strtoul(room.c_str() + 1, nullptr, 16);
        const Key key{static_cast<uint16_t>(id), oneWord(group)};
        const std::streampos rest = words.tellg();
        if (words >> word && word == "window") {
            Windows& list = g_windows[key];
            Window w;
            if (words >> w.x >> w.y >> w.z >> w.dx >> w.dz >> w.offset >> w.sill >> w.width >> w.height) {
                int passes = 0;
                bool named = false;
                while (words >> word) {
                    std::string a, b;
                    if (word == "door") {
                        words >> a >> b;
                    } else if (word == "to" && words >> a) {
                        w.toRoom = static_cast<int>(std::strtoul(a.c_str(), nullptr, 16) & 0xFFFu);
                        const std::streampos at = words.tellg();
                        if (words >> b && b.find('.') == std::string::npos &&
                            b.find_first_not_of("0123456789") == std::string::npos)
                            w.toPoint = std::atoi(b.c_str());
                        else {
                            words.clear();
                            words.seekg(at);
                        }
                    } else if (word == "oneway" || word == "oneway_back") {
                        w.twoWay = false;
                        w.side = (word == "oneway") ? 1 : -1;
                    } else if (word == "jump" || word == "slide" || word == "none") {
                        named = true;
                        passes |= (word == "jump") ? kJump : (word == "slide") ? kSlide : 0;
                    } else {
                        w.depth = static_cast<float>(std::atof(word.c_str()));
                    }
                }
                w.passes = named ? passes : kJump;
                if (w.linked()) w.twoWay = false;
                if (w.twoWay && w.depth != 0.0f) w.side = (w.depth > 0.0f) ? 1 : -1;
                const float len = std::sqrt(w.dx * w.dx + w.dz * w.dz);
                if (len > 0.0f) {
                    w.dx /= len;
                    w.dz /= len;
                    list.push_back(w);
                }
            }
            continue;
        }
        words.clear();
        words.seekg(rest);
        int bits = 0;
        while (words >> word) bits |= (word == "jump") ? kJump : (word == "slide") ? kSlide : 0;
        g_marks[key] = bits;
    }
}

void ensureLoaded() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_loaded) return;
    g_loaded = true;
#ifdef PS2RECOMP_ANDROID
    std::vector<uint8_t> bytes;
    if (ps2::android_host::ReadAssetBytes("sprint_traversal.txt", bytes) && !bytes.empty()) {
        std::istringstream ss(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        parseStream(ss);
    }
#else
    const std::filesystem::path p = app::ExeDir() / "resources" / "sprint_traversal.txt";
    std::ifstream in(p);
    if (in) parseStream(in);
#endif
    size_t winCount = 0;
    for (const auto& [k, v] : g_windows) winCount += v.size();
    LOGR("sprint traversal: loaded %zu groups, %zu windows", g_marks.size(), winCount);
}

int motionIndex(const uint8_t* rdram, uint32_t gene) {
    const uint32_t pack = rd32(rdram, gene + kMotionPack);
    const uint32_t motion = rd32(rdram, gene + kMotion);
    if (pack < 0x100000u || pack >= kRamSize || motion <= pack) return -1;
    const uint32_t count = rd32(rdram, pack);
    if (count == 0u || count > 4096u || pack + 4u + count * 4u >= kRamSize) return -1;
    const uint32_t offset = motion - pack;
    for (uint32_t i = 0; i < count; ++i)
        if (rd32(rdram, pack + 4u + i * 4u) == offset) return static_cast<int>(i);
    return -1;
}

int moveKind(const uint8_t* rdram, uint32_t gene) {
    if (rdram[(gene + kPhase) & kRamMask] != kSprintAttackPhase) return 0;
    const int motion = motionIndex(rdram, gene);
    for (int m : kJumpMotions)
        if (m == motion) return kJump;
    for (int m : kSlideMotions)
        if (m == motion) return kSlide;
    return 0;
}

int liveKind(const uint8_t* rdram, uint32_t gene) {
    const int kind = moveKind(rdram, gene);
    if (kind != g_latchKind) {
        g_latchKind = kind;
        g_latchOn = gh_sprint_traversal;
    }
    return (kind && g_latchOn) ? kind : 0;
}

bool facesThrough(const Window& w, const uint8_t* rdram, uint32_t gene) {
    if (w.twoWay) return true;
    const float heading = rdF(rdram, gene + kRot + 4u);
    return windowSide(w, std::sin(heading), std::cos(heading)) == w.side;
}

float diveClears(const uint8_t* rdram, uint32_t gene) {
    if (motionIndex(rdram, gene) != kDiveMotion) return kDiveClears;
    const float frame = rdF(rdram, gene + kMotionFrame);
    constexpr int last = static_cast<int>(sizeof(kDiveBottom) / sizeof(kDiveBottom[0])) - 1;
    if (!(frame >= 0.0f) || frame >= static_cast<float>(last)) return kDiveClears;
    const int i = static_cast<int>(frame);
    const float t = frame - static_cast<float>(i);
    const float bottom = kDiveBottom[i] + (kDiveBottom[i + 1] - kDiveBottom[i]) * t;
    return bottom - (kDiveBottom[last] - kDiveClears);
}

bool tryRoomJump(ps2::CpuContext& ctx, uint16_t toRoom, uint8_t toPoint) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t player = rd32(rdram, kPlayerObj);
    if (!inRam(player, 0x700u)) return false;
    const uint32_t sta = rd32(rdram, kFlags5E4);
    if ((sta & (0x20000000u | 0x02000000u | 0x10000000u | 0x00000040u | 0x08000000u)) != 0u) return false;
    if ((rd32(rdram, kFlags5D8) & 0x80000000u) != 0u) return false;
    const uint32_t subScr = rd32(rdram, kSubScrPtr);
    if (inRam(subScr, 0x60u) && static_cast<int32_t>(rd32(rdram, subScr + 0x48u)) != -1) return false;

    const uint32_t tbl = rd32(rdram, kRoomJumpTable);
    if (!inRam(tbl, 16u)) return false;
    const uint32_t groups = rd32(rdram, tbl);
    const uint32_t groupOff = rd32(rdram, tbl + 4u);
    const uint32_t recOff = rd32(rdram, tbl + 8u);
    if (groups == 0u || groups > 512u || !inRam(tbl + groupOff, groups * 4u)) return false;

    for (uint32_t g = 0; g < groups; ++g) {
        const uint32_t ge = tbl + groupOff + 4u * g;
        if (rd16(rdram, ge) != toRoom) continue;
        const uint8_t count = rdram[(ge + 2u) & kRamMask];
        const uint8_t first = rdram[(ge + 3u) & kRamMask];
        if (toPoint >= count) return false;
        const uint32_t rec = tbl + recOff + 0x30u * static_cast<uint32_t>(first + toPoint);
        if (!inRam(rec, 16u)) return false;
        float pos[3] = {rdF(rdram, rec), rdF(rdram, rec + 4u), rdF(rdram, rec + 8u)};
        float w = rdF(rdram, rec + 12u);
        const float heading = (w < -kPi || w > kPi) ? w * (kPi / 180.0f) : w;
        std::memcpy(rdram + kLanding, pos, 12);
        wr32(rdram, kLanding + 12u, 0u);
        callGuestF12(ctx, kForcedDoorJump, {kDoor, toRoom, kLanding, 0u, kFadeBlack, 0u}, heading);
        LOGI("busta-chan jive: window room jump to r%x #%u", toRoom, toPoint + 1u);
        return true;
    }
    return false;
}
}  // namespace

void gh_sprint_traversal_init() { ensureLoaded(); }

void gh_sprint_traversal_frame(ps2::CpuContext& ctx) {
    uint8_t* rdram = ctx.rdram;
    if (!gh_sprint_traversal && !g_latchOn && g_pending.room == 0xFFFFu) return;
    ensureLoaded();
    const uint16_t room = rd16(rdram, kRoom);
    if (g_pending.room != 0xFFFFu) {
        const PendingJump p = g_pending;
        g_pending.wait += std::max<uint8_t>(1u, rdram[kVblankDivider & kRamMask]);
        if (p.room != room || tryRoomJump(ctx, static_cast<uint16_t>(p.toRoom), static_cast<uint8_t>(p.toPoint)) ||
            g_pending.wait >= 30)
            g_pending = PendingJump{};
        return;
    }
    const uint32_t gene = rd32(rdram, kPlayerObj);
    if (!inRam(gene, 0x600u)) return;
    const int kind = liveKind(rdram, gene);
    Windows linked;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& [key, list] : g_windows)
            if (key.first == room)
                for (const Window& w : list)
                    if (w.linked() && (w.passes & kJump)) linked.push_back(w);
    }
    g_lastAcross.resize(linked.size(), -1e9f);
    const uint32_t pos = rd32(rdram, gene + kPos);
    if (linked.empty() || !inRam(pos, 12u)) return;
    const float px = rdF(rdram, pos), py = rdF(rdram, pos + 4u), pz = rdF(rdram, pos + 8u);
    for (size_t i = 0; i < linked.size(); ++i) {
        const Window& w = linked[i];
        const float cx = w.x + w.dx * w.offset;
        const float cz = w.z + w.dz * w.offset;
        const float along = (px - cx) * w.dx + (pz - cz) * w.dz;
        const float across = ((px - cx) * -w.dz + (pz - cz) * w.dx) * static_cast<float>(w.side);
        const float far = std::max(0.0f, w.depth * static_cast<float>(w.side));
        const bool in = (kind == kJump) && std::fabs(along) <= 0.5f * w.width &&
                        std::fabs(w.y - py) <= kWindowFloor && across <= far + kWindowMargin;
        const float last = g_lastAcross[i];
        g_lastAcross[i] = in ? across : -1e9f;
        if (in && last > -1e8f && last < 0.0f && across >= 0.0f) {
            std::fill(g_lastAcross.begin(), g_lastAcross.end(), -1e9f);
            g_pending = PendingJump{room, w.toRoom, w.toPoint, 0};
            if (tryRoomJump(ctx, static_cast<uint16_t>(w.toRoom), static_cast<uint8_t>(w.toPoint)))
                g_pending = PendingJump{};
            break;
        }
    }
}

// 0x001094A8: before ChkCollScrWall in Gene's update.
EE_MID_HOOK(gh_trav_off) {
    g_switched.clear();
    if (!gh_sprint_traversal && !g_latchOn) return;
    ensureLoaded();
    uint8_t* rdram = ctx.rdram;
    const uint32_t gene = rd32(rdram, kPlayerObj);
    if (!inRam(gene, 0x600u)) return;
    const int kind = liveKind(rdram, gene);
    if (!kind) return;
    const uint32_t header = rd32(rdram, kScroll + kScrHeader);
    const uint32_t groups = rd32(rdram, kScroll + kScrGroups);
    const uint32_t polys = rd32(rdram, kScroll + kScrPolys);
    if (!inRam(header, 0x30u)) return;
    const uint32_t groupCount = rd16(rdram, header + kHdrGroupCount);
    const uint32_t polyCount = rd16(rdram, header + kHdrPolyCount);
    if (!inRam(groups, groupCount * kGroupStride) || !inRam(polys, polyCount * kPolyStride)) return;
    const uint16_t room = rd16(rdram, kRoom);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (room != g_cacheRoom || groups != g_cacheGroups) {
            g_cacheRoom = room;
            g_cacheGroups = groups;
            g_cache.clear();
            for (uint32_t i = 0; i < groupCount; ++i) {
                char name[9] = {};
                std::memcpy(name, rdram + ((groups + i * kGroupStride + kGroupName) & kRamMask), 8);
                const auto it = g_marks.find({room, oneWord(name)});
                if (it != g_marks.end() && it->second) g_cache.emplace_back(i, it->second);
            }
        }
    }
    for (const auto& [index, bits] : g_cache) {
        if (!(bits & kind) || index >= groupCount) continue;
        const uint32_t g = groups + index * kGroupStride;
        const uint32_t first = rd16(rdram, g + kGroupFirst);
        const uint32_t count = rd16(rdram, g + kGroupCount);
        for (uint32_t p = first; p < first + count && p < polyCount; ++p) {
            const uint32_t f = polys + p * kPolyStride + kPolyFlags;
            const uint32_t flags = rd32(rdram, f);
            if (flags & kPolyOff) continue;
            wr32(rdram, f, flags | kPolyOff);
            g_switched.push_back(f);
        }
    }
}

// 0x001094E0: after ChkCollScrWall (re-enables switched groups on all paths).
EE_MID_HOOK(gh_trav_on) {
    if (g_switched.empty()) return;
    uint8_t* rdram = ctx.rdram;
    for (uint32_t f : g_switched) wr32(rdram, f, rd32(rdram, f) & ~kPolyOff);
    g_switched.clear();
}

// 0x001094C8: ChkCollScrWall hit path ($s1 = Gene, $f0 = pushed x, sp+0x28 = pushed z).
EE_MID_HOOK(gh_trav_window) {
    if (!gh_sprint_traversal && !g_latchOn) return;
    ensureLoaded();
    uint8_t* rdram = ctx.rdram;
    const uint32_t gene = ctx.gpr[17].u32[0];
    const int kind = inRam(gene, 0x600u) ? liveKind(rdram, gene) : 0;
    if (!kind) return;
    const uint32_t pos = rd32(rdram, gene + kPos);
    if (!inRam(pos, 12u)) return;
    const float px = rdF(rdram, pos), py = rdF(rdram, pos + 4u), pz = rdF(rdram, pos + 8u);
    const uint16_t room = rd16(rdram, kRoom);
    const Window* inside = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (room != g_winRoom) {
            g_winRoom = room;
            g_winCache.clear();
            for (const auto& [key, list] : g_windows)
                if (key.first == room) g_winCache.insert(g_winCache.end(), list.begin(), list.end());
        }
        for (const Window& w : g_winCache) {
            if (!(w.passes & kind) || std::fabs(w.y - py) > kWindowFloor || !facesThrough(w, rdram, gene)) continue;
            const float cx = w.x + w.dx * w.offset;
            const float cz = w.z + w.dz * w.offset;
            const float along = (px - cx) * w.dx + (pz - cz) * w.dz;
            const float across = (px - cx) * -w.dz + (pz - cz) * w.dx;
            if (std::fabs(along) <= 0.5f * w.width && across >= std::min(0.0f, w.depth) - kWindowMargin &&
                across <= std::max(0.0f, w.depth) + kWindowMargin) {
                inside = &w;
                break;
            }
        }
    }
    if (!inside) return;
    const uint32_t zAt = ctx.gpr[29].u32[0] + 0x28u;
    const float qx = std::bit_cast<float>(ctx.fpr[0]);
    const float qz = rdF(rdram, zAt);
    const float nx = -inside->dz, nz = inside->dx;
    const float k = (qx - px) * nx + (qz - pz) * nz;
    ctx.fpr[0] = std::bit_cast<uint32_t>(qx - k * nx);
    wrF(rdram, zAt, qz - k * nz);
}

// 0x001097D0: before `jal cModel::calcWorldParts` (NOT a delay slot) — lifts drawn body over high sills.
EE_MID_HOOK(gh_trav_lift) {
    g_liftPos = 0u;
    if (!gh_sprint_traversal && !g_latchOn) {
        g_liftNow = 0.0f;
        return;
    }
    ensureLoaded();
    uint8_t* rdram = ctx.rdram;
    const uint32_t gene = ctx.gpr[17].u32[0];
    const bool jumping = inRam(gene, 0x600u) && liveKind(rdram, gene) == kJump;
    const uint32_t pos = jumping ? rd32(rdram, gene + kPos) : 0u;
    if (!jumping || !inRam(pos, 12u)) {
        g_liftNow = 0.0f;
        return;
    }
    const float px = rdF(rdram, pos), py = rdF(rdram, pos + 4u), pz = rdF(rdram, pos + 8u);
    const uint16_t room = rd16(rdram, kRoom);
    const float clears = diveClears(rdram, gene);
    float target = 0.0f;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& [key, list] : g_windows) {
            if (key.first != room) continue;
            for (const Window& w : list) {
                if (!(w.passes & kJump) || std::fabs(w.y - py) > kWindowFloor || !facesThrough(w, rdram, gene))
                    continue;
                const float cx = w.x + w.dx * w.offset;
                const float cz = w.z + w.dz * w.offset;
                const float along = (px - cx) * w.dx + (pz - cz) * w.dz;
                const float across = (px - cx) * -w.dz + (pz - cz) * w.dx;
                const float near = std::min(0.0f, w.depth), far = std::max(0.0f, w.depth);
                const float out = (across < near) ? (near - across) : (across > far) ? (across - far) : 0.0f;
                if (std::fabs(along) > 0.5f * w.width || out > kWindowMargin) continue;
                float t = 1.0f - out / kWindowMargin;
                t = t * t * (3.0f - 2.0f * t);
                target = std::max(target, (w.y + w.sill - py - clears) * t);
            }
        }
    }
    const float vblanks = static_cast<float>(std::max<uint8_t>(1u, rdram[kVblankDivider & kRamMask]));
    const float step = kLiftStep * vblanks;
    g_liftNow += std::clamp(target - g_liftNow, -step, step);
    if (g_liftNow <= 0.0f) {
        g_liftNow = 0.0f;
        return;
    }
    g_liftPos = pos;
    g_liftWas = py;
    wrF(rdram, pos + 4u, py + g_liftNow);
}

// 0x001097D8: right after `jal cModel::calcWorldParts` (before `jal sub_00123160`, NOT a delay slot).
EE_MID_HOOK(gh_trav_lift_end) {
    if (g_liftPos) wrF(ctx.rdram, g_liftPos + 4u, g_liftWas);
    g_liftPos = 0u;
}
