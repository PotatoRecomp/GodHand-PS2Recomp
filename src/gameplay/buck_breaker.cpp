// Buck Breaker (SLUS_215.03): per-style stun punish selector, Techniques screen 6th slot,
// disc em/em00.dat motion extraction via our SDK's Iso9660Reader, and BOOBPLEX prompt.
// Game-side addresses & behavior ported from God Hand: Rearmed (GPL-3) onto our own SDK.
#include "buck_breaker.h"

#include "punish_fit.h"
#include "style_presets.h"

#include "../common/guest_call.h"
#include "core/log.h"
#include "cpu/ee_abi.h"
#include "elf/iso9660.h"
#include "kernel/runtime.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

bool gh_buck_breaker = false;

namespace {

constexpr uint32_t kRamSize = 0x2000000u;
constexpr uint32_t kRamMask = kRamSize - 1u;

enum Pick : uint8_t {
    Normal = 0,
    Pummel = 1,
    Spanking = 2,
    Suplex = 3,
    Stinger = 4,
    CobraTwist = 5,
    kPickCount = 6,
};
const char* const kPickNames[kPickCount] = {"Normal", "Pummel", "Spanking", "Suplex", "Stinger", "Cobra Twist"};

constexpr uint32_t kCaseTable = 0x44D430u;
constexpr uint32_t kCases = 0x7Au;
constexpr uint32_t kSuplexCase = 0x2DD050u;
constexpr uint32_t kPickCase[kPickCount] = {0u, 0x2DD168u, 0x2DD148u, kSuplexCase, 0x2DD090u, 0x2DD22Cu};
constexpr uint32_t kPickIndex[kPickCount] = {0u, 0x209u - 0x205u, 0x21Au - 0x205u, kCases, 0x20Au - 0x205u, 0u};
constexpr uint32_t kGenericCases[] = {
    kSuplexCase, 0x2DD090u, 0x2DD0B0u, 0x2DD118u, 0x2DD148u, 0x2DD168u, 0x2DD17Cu, 0x2DD22Cu,
};

constexpr uint32_t kEm00Entries = 3998u;
constexpr int kGorillaSet = kPickCount;
constexpr int kSets = kPickCount + 1;
const char* const kSetNames[kSets] = {"Normal", "Pummel", "Spanking", "Suplex", "Stinger", "Cobra Twist", "Gorilla Suplex"};

struct MotionSet {
    std::vector<uint16_t> entries;
    uint32_t area = 0u;
    uint32_t room = 0u;
    std::vector<uint32_t> at;
    std::vector<uint8_t> bytes;
};

MotionSet g_sets[kSets];
bool g_motionsLoaded = false;
bool g_motionsTried = false;
uint32_t g_filledPack[kSets] = {};
int g_tableOk = 0;
std::atomic<int> g_pick{Normal};

// Save storage in cCoreSaveData +0x1480 (16 bytes, magic "KMBB" v1 + FNV-1a checksum).
constexpr uint32_t kCoreSave = 0x569B70u;
constexpr uint32_t kCheckpointPointer = 0x3C264Cu;
constexpr uint32_t kSaveSize = 0x14A0u;
constexpr uint32_t kSkills = 0x12Cu;
constexpr uint32_t kBlockOffset = 0x1480u;
constexpr uint32_t kBlockMagic = 0x42424D4Bu;  // "KMBB"
constexpr uint8_t kBlockVersion = 1u;
constexpr int kPositions = 5;

struct Block {
    uint32_t magic;
    uint8_t version;
    uint8_t pick[kPositions];
    uint8_t reserved[2];
    uint32_t checksum;
};
static_assert(sizeof(Block) == 16u, "Buck Breaker save block must be 16 bytes");
static_assert(kBlockOffset + sizeof(Block) <= kSaveSize, "Block fits in cCoreSaveData");

uint32_t checksumOf(const Block& block) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&block);
    uint32_t sum = 0x9E3779B9u;
    for (size_t i = 0; i < offsetof(Block, checksum); ++i) sum = (sum ^ bytes[i]) * 0x01000193u;
    return sum;
}

// Techniques screen & cIDBase offsets.
constexpr uint32_t kSubScrPointer = 0x3BD930u;
constexpr uint32_t kSubScrKind = 0x48u;
constexpr int32_t kTechniquesKind = 1;
constexpr uint32_t kWazaOffset = 0x310u;
constexpr uint32_t kWazaState = 0x5Au;
constexpr uint32_t kWazaCursor = 0x25Cu;
constexpr uint32_t kWazaColumn = 0x284u;
constexpr uint32_t kSlotsLayout = 0x290u;
constexpr int kNameRow0 = 0x13;
constexpr int kNameRow3 = 0x16;
constexpr int kNameRow4 = 0x17;
constexpr int kButtonRow4 = 0x1E;
constexpr int kCursorFrame = 0x01;
constexpr int kReturnFrame = 0x18;
constexpr int8_t kRow0 = 0;
constexpr uint32_t kColumn1Places = 0x420000u + 0x30u;
constexpr uint32_t kInfoRecord = 53u;
constexpr float kInfoX = 395.0f;
constexpr float kInfoY = 353.0f;

constexpr uint32_t kIdEnt = 0x04u;
constexpr uint32_t kIdEntNum = 0x0Cu;
constexpr uint32_t kEntSize = 0xACu;
constexpr uint32_t kEntSrc = 0x1Cu;
constexpr uint32_t kEntParent = 0x20u;
constexpr uint32_t kEntId = 0x2Au;
constexpr uint32_t kEntFlags = 0x2Cu;
constexpr uint32_t kEntPosX = 0x38u;
constexpr uint32_t kEntPosY = 0x3Cu;
constexpr uint32_t kEntDrawX = 0x50u;
constexpr uint32_t kEntDrawY = 0x54u;
constexpr uint32_t kEntUv = 0x70u;
constexpr uint32_t kEntKind = 0x88u;
constexpr uint32_t kEntColourSet = 0x8Bu;
constexpr uint32_t kEntMsg = 0x90u;
constexpr uint32_t kNoDraw = 0x08000000u;
constexpr uint8_t kIdentKindText = 2u;
constexpr float kCircleUv[4] = {0.0f, 0.0f, 0.25f, 0.25f};
constexpr uint8_t kBright = 2u;
constexpr uint8_t kDim = 3u;

constexpr uint16_t kSlotMessage = 0x3044u;
constexpr uint32_t kSlotText = 0x000FFC00u;
constexpr uint32_t kSlotTextRoom = 0x100u;
constexpr uint16_t kBoobplexMessage = 0x3045u;
constexpr uint32_t kBoobplexText = 0x000FFD00u;
constexpr uint32_t kMessageBankPointer = 0x3C23A4u;
constexpr uint16_t kSpace = 0x10u;
constexpr uint16_t kEnd = 0x8001u;

constexpr uint32_t kGameWork = 0x7474A0u;
constexpr uint32_t kCmdTrgAddr = kGameWork + 0x1A0u;
constexpr uint32_t kCmdRepAddr = kGameWork + 0x1B0u;
constexpr uint64_t kCmdDown = ((0x8000ull << 24) | 0x8000ull) << 10;
constexpr uint64_t kCmdUp = ((0x8000ull << 24) | 0x8000ull) << 9;
constexpr uint64_t kCmdSide = ((0xC000ull << 24) | 0xC000ull) << 12;
constexpr uint64_t kCmdOk = 0x10000000ull;
constexpr uint64_t kCmdCancel = 0x20000000ull;
constexpr uint32_t kSeCall = 0x2CB8A0u;
constexpr uint32_t kCursorSound = 0x15Fu;
constexpr uint32_t kTrans = 0x2AAC28u;
constexpr uint32_t kObjMotionData = 0x304u;

bool g_gorillaPrompt = false;
uint32_t g_boobplexEnemies[8] = {};
uint32_t g_boobplexNext = 0u;
bool g_onSlot = false;
uint32_t g_faked = 0u;
uint32_t g_hidInfo = 0u;

bool validPointer(uint32_t p, uint32_t room = 0x100u) {
    p &= 0x1FFFFFFFu;
    return p >= 0x100000u && room < kRamSize && p < kRamSize - room;
}

uint16_t rd16(const uint8_t* ram, uint32_t a) {
    uint16_t v = 0;
    std::memcpy(&v, ram + (a & kRamMask), 2);
    return v;
}
void wr16(uint8_t* ram, uint32_t a, uint16_t v) { std::memcpy(ram + (a & kRamMask), &v, 2); }
uint32_t rd32(const uint8_t* ram, uint32_t a) {
    uint32_t v = 0;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wr32(uint8_t* ram, uint32_t a, uint32_t v) { std::memcpy(ram + (a & kRamMask), &v, 4); }
uint64_t rd64(const uint8_t* ram, uint32_t a) {
    uint64_t v = 0;
    std::memcpy(&v, ram + (a & kRamMask), 8);
    return v;
}
void wr64(uint8_t* ram, uint32_t a, uint64_t v) { std::memcpy(ram + (a & kRamMask), &v, 8); }
float rdF(const uint8_t* ram, uint32_t a) {
    float v = 0.0f;
    std::memcpy(&v, ram + (a & kRamMask), 4);
    return v;
}
void wrF(uint8_t* ram, uint32_t a, float v) { std::memcpy(ram + (a & kRamMask), &v, 4); }

uint32_t dataPointer(const uint8_t* ram) {
    const uint32_t data = rd32(ram, kCoreSave);
    return validPointer(data, kSaveSize) ? (data & kRamMask) : 0u;
}

bool genericCase(uint32_t target) {
    for (uint32_t c : kGenericCases)
        if (c == target) return true;
    return false;
}

bool tableOk(const uint8_t* rdram) {
    if (g_tableOk == 0) {
        g_tableOk = 1;
        for (int p = Pummel; p < kPickCount; ++p)
            if (kPickIndex[p] < kCases && rd32(rdram, kCaseTable + 4u * kPickIndex[p]) != kPickCase[p]) g_tableOk = -1;
        if (g_tableOk < 0) LOGR("buck breaker: punish table at 0x44D430 unexpected; leaving punishes vanilla");
    }
    return g_tableOk > 0;
}

std::vector<uint16_t> makeRange(uint16_t first, uint16_t last) {
    std::vector<uint16_t> out;
    for (uint32_t i = first; i <= last; ++i) out.push_back(static_cast<uint16_t>(i));
    return out;
}

// Parse GODHAND.FST directory tree + _DATA.AFS entry table using our SDK's Iso9660Reader.
bool readAfsFileFromIso(ps2::host::Iso9660Reader& iso, const char* targetPath, std::vector<uint8_t>& out) {
    const auto fstEntry = iso.find_file("GODHAND.FST");
    const auto afsEntry = iso.find_file("_DATA.AFS");
    if (!fstEntry || !afsEntry || fstEntry->size < 16u || fstEntry->size > (4u << 20)) return false;

    std::vector<uint8_t> fst(fstEntry->size);
    if (iso.read_file_bytes(*fstEntry, 0u, fst.data(), fst.size()) != fst.size()) return false;
    if (std::memcmp(fst.data(), "FST", 3) != 0) return false;

    auto le32 = [](const std::vector<uint8_t>& b, size_t o) -> uint32_t {
        if (o + 4u > b.size()) return 0u;
        uint32_t v = 0;
        std::memcpy(&v, b.data() + o, 4);
        return v;
    };
    const uint32_t stringsOff = le32(fst, 8u);
    const uint32_t entriesOff = le32(fst, 12u);
    if (stringsOff > fst.size() || entriesOff > fst.size() || stringsOff > entriesOff) return false;

    auto lowerStr = [](const std::string& s) {
        std::string r = s;
        for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    };
    auto nameAt = [&](uint32_t o) {
        std::string s;
        for (size_t i = static_cast<size_t>(stringsOff) + o; i < entriesOff && fst[i] != 0u; ++i)
            s.push_back(static_cast<char>(fst[i]));
        return s;
    };

    const std::string want = lowerStr(targetPath);
    uint32_t foundIndex = UINT32_MAX;
    std::function<void(uint32_t, const std::string&, int)> walk = [&](uint32_t o, const std::string& prefix, int depth) {
        if (depth > 16 || foundIndex != UINT32_MAX) return;
        for (;; o += 12u) {
            const size_t at = static_cast<size_t>(entriesOff) + o;
            if (at + 12u > fst.size()) return;
            const uint8_t type = fst[at];
            const uint32_t name = le32(fst, at + 4u);
            const uint32_t value = le32(fst, at + 8u);
            if (type == 3u) return;
            const std::string path = prefix.empty() ? nameAt(name) : (prefix + "/" + nameAt(name));
            if (type == 1u)
                walk(value, path, depth + 1);
            else if (type == 2u) {
                if (lowerStr(path) == want) {
                    foundIndex = value;
                    return;
                }
            } else {
                return;
            }
        }
    };
    walk(0u, {}, 0);
    if (foundIndex == UINT32_MAX) return false;

    uint8_t head[8]{};
    if (iso.read_file_bytes(*afsEntry, 0u, head, sizeof(head)) != sizeof(head) || std::memcmp(head, "AFS", 3) != 0)
        return false;
    uint32_t count = 0;
    std::memcpy(&count, head + 4u, 4);
    if (foundIndex >= count) return false;

    uint8_t toc[8]{};
    if (iso.read_file_bytes(*afsEntry, 8ull + 8ull * foundIndex, toc, sizeof(toc)) != sizeof(toc)) return false;
    uint32_t offset = 0, size = 0;
    std::memcpy(&offset, toc, 4);
    std::memcpy(&size, toc + 4u, 4);
    if (size == 0u || size > (64u << 20)) return false;

    out.resize(size);
    return iso.read_file_bytes(*afsEntry, offset, out.data(), size) == size;
}

void ensureMotionSetsLoaded(ps2::CpuContext& ctx) {
    if (g_motionsLoaded || g_motionsTried) return;
    if (!ctx.rt || !ctx.rt->iso || !ctx.rt->iso->is_open()) return;
    g_motionsTried = true;

    g_sets[Suplex].entries = makeRange(329, 334);
    g_sets[Stinger].entries = makeRange(805, 816);
    g_sets[CobraTwist].entries = makeRange(1543, 1558);
    g_sets[Spanking].entries = makeRange(1327, 1342);
    g_sets[kGorillaSet].entries = makeRange(3838, 3841);

    const uint32_t places[kPickCount][2] = {
        {}, {}, {0x21000u, 0x9000u}, {0x7000u, 0x8000u}, {0xF000u, 0x9000u}, {0x18000u, 0x9000u},
    };
    for (int p = Spanking; p < kPickCount; ++p) {
        g_sets[p].area = kGhBuckBreakerMotionArea + places[p][0];
        g_sets[p].room = places[p][1];
    }
    g_sets[kGorillaSet].area = kGhBuckBreakerMotionArea + 0x2A000u;
    g_sets[kGorillaSet].room = 0x6000u;
    static_assert(kGhBuckBreakerMotionArea + 0x2A000u + 0x6000u <= kGhBuckBreakerMotionAreaEnd, "Motion area fits");

    std::vector<uint8_t> dat;
    if (!readAfsFileFromIso(*ctx.rt->iso, "em/em00.dat", dat) || dat.size() < 4u + 8u * kEm00Entries) {
        LOGR("buck breaker: em/em00.dat not read from ISO; Spanking/Cobra Twist limited to rooms that load them");
        return;
    }
    auto u32 = [&](size_t o) {
        uint32_t v = 0;
        std::memcpy(&v, dat.data() + o, 4);
        return v;
    };
    if (u32(0) != kEm00Entries) {
        LOGR("buck breaker: em/em00.dat has %u entries (expected %u)", u32(0), kEm00Entries);
        return;
    }
    int okCount = 0;
    for (int p = Spanking; p < kSets; ++p) {
        MotionSet& set = g_sets[p];
        std::vector<uint8_t> bytes;
        std::vector<uint32_t> at;
        bool ok = true;
        for (uint16_t i : set.entries) {
            const uint32_t begin = u32(4u + 4u * i);
            uint32_t end = 0u;
            for (uint32_t j = i + 1u; j < kEm00Entries && !end; ++j) end = u32(4u + 4u * j);
            if (!end) end = static_cast<uint32_t>(dat.size());
            const uint32_t type = u32(4u + 4u * kEm00Entries + 4u * i);
            if (begin == 0u || end <= begin || end > dat.size() || (type != 0x00544F4Du && type != 0x00514553u)) {
                ok = false;
                break;
            }
            at.push_back(static_cast<uint32_t>(bytes.size()));
            bytes.insert(bytes.end(), dat.begin() + begin, dat.begin() + end);
            bytes.resize((bytes.size() + 0x3Fu) & ~size_t(0x3Fu), 0u);
        }
        if (!ok || bytes.size() > set.room) {
            LOGR("buck breaker: %s motions invalid/oversized in em00.dat", kSetNames[p]);
            continue;
        }
        set.at = std::move(at);
        set.bytes = std::move(bytes);
        ++okCount;
    }
    g_motionsLoaded = okCount > 0;
    LOGR("buck breaker: extracted %d punish motion sets from ISO em/em00.dat", okCount);
}

bool ensureMotions(uint8_t* rdram, uint32_t enemy, int pick) {
    if (pick == Pummel) return true;
    const uint32_t pack = rd32(rdram, enemy + kObjMotionData) & kRamMask;
    if (pack < 0x100000u || pack > kRamSize - 8u * kEm00Entries - 8u || rd32(rdram, pack) != kEm00Entries)
        return false;
    MotionSet& set = g_sets[pick];
    bool missing = false;
    for (uint16_t i : set.entries) missing = missing || (rd32(rdram, pack + 4u + 4u * i) == 0u);
    if (!missing) return true;
    if (set.bytes.empty() || set.at.size() != set.entries.size()) return false;
    if (std::memcmp(rdram + set.area, set.bytes.data(), set.bytes.size()) != 0)
        std::memcpy(rdram + set.area, set.bytes.data(), set.bytes.size());
    for (size_t k = 0; k < set.entries.size(); ++k) {
        const uint32_t slot = pack + 4u + 4u * set.entries[k];
        if (rd32(rdram, slot) == 0u) {
            const uint32_t offset = set.area + set.at[k] - pack;
            wr32(rdram, slot, offset);
        }
    }
    if (g_filledPack[pick] != pack) {
        g_filledPack[pick] = pack;
        LOGR("buck breaker: injected %s motions into enemy table 0x%08X", kSetNames[pick], pack);
    }
    return true;
}

int fitPunish(int pick) {
    switch (pick) {
        case Suplex: return gh_punish_fit::Suplex;
        case Stinger: return gh_punish_fit::Stinger;
        case CobraTwist: return gh_punish_fit::CobraTwist;
        case Spanking: return gh_punish_fit::Spanking;
        default: return -1;
    }
}

void markBoobplex(uint32_t enemy, bool on) {
    enemy &= kRamMask;
    for (uint32_t& e : g_boobplexEnemies) {
        if (e == enemy) {
            if (!on) e = 0u;
            return;
        }
    }
    if (!on) return;
    for (uint32_t& e : g_boobplexEnemies) {
        if (!e) {
            e = enemy;
            return;
        }
    }
    g_boobplexEnemies[g_boobplexNext] = enemy;
    g_boobplexNext = (g_boobplexNext + 1u) % std::size(g_boobplexEnemies);
}

bool pointMessage(uint8_t* ram, uint16_t id, uint32_t text) {
    const uint32_t holder = rd32(ram, kMessageBankPointer);
    if (!validPointer(holder)) return false;
    const uint32_t bank = rd32(ram, (holder & kRamMask) + 0xCu);
    if (!validPointer(bank, 0x1000u)) return false;
    const uint32_t word = bank + (static_cast<uint32_t>(id) - 0x3000u) * 8u + 4u;
    if (rd32(ram, word) != text - bank) wr32(ram, word, text - bank);
    return true;
}

void readBlock(const uint8_t* ram, uint32_t data, Block& block) {
    std::memcpy(&block, ram + data + kBlockOffset, sizeof(Block));
    if (block.magic == kBlockMagic && block.version == kBlockVersion && block.checksum == checksumOf(block)) {
        for (uint8_t& p : block.pick)
            if (p >= kPickCount) p = Normal;
        return;
    }
    block = Block{};
    block.magic = kBlockMagic;
    block.version = kBlockVersion;
}

void writeBlock(uint8_t* ram, uint32_t data, Block& block) {
    block.checksum = checksumOf(block);
    std::memcpy(ram + data + kBlockOffset, &block, sizeof(Block));
    const uint32_t cp = rd32(ram, kCheckpointPointer) & kRamMask;
    if (validPointer(cp, kSaveSize) && cp != data) {
        const int8_t* was = reinterpret_cast<const int8_t*>(ram + cp + kSkills);
        const int8_t* now = reinterpret_cast<const int8_t*>(ram + data + kSkills);
        bool sameGame = true;
        for (int id = 0; id < 0x80 && sameGame; ++id) sameGame = (was[id] < 0 || now[id] >= 0);
        if (sameGame) std::memcpy(ram + cp + kBlockOffset, &block, sizeof(Block));
    }
}

int activePosition(const uint8_t* ram) {
    const int at = gh_style_active_position(ram);
    return (at >= 0 && at < kPositions) ? at : 0;
}

uint32_t techniquesScreen(const uint8_t* ram) {
    const uint32_t subScr = rd32(ram, kSubScrPointer) & kRamMask;
    if (!validPointer(subScr, 0x1000u) || static_cast<int32_t>(rd32(ram, subScr + kSubScrKind)) != kTechniquesKind)
        return 0u;
    return subScr + kWazaOffset;
}

uint32_t partOf(const uint8_t* ram, uint32_t waza, int id) {
    return rd32(ram, waza + 0x80u + 4u * static_cast<uint32_t>(id)) & kRamMask;
}

int8_t cursorOf(const uint8_t* ram, uint32_t waza) { return static_cast<int8_t>(ram[(waza + kWazaCursor) & kRamMask]); }

uint32_t infoEntry(const uint8_t* ram, uint32_t waza) {
    const uint32_t entries = rd32(ram, waza + kIdEnt) & kRamMask;
    const uint32_t count = rd32(ram, waza + kIdEntNum);
    if (count <= kInfoRecord || count > 400u || !validPointer(entries, count * kEntSize)) return 0u;
    const uint32_t info = entries + kInfoRecord * kEntSize;
    const uint32_t src = rd32(ram, info + kEntSrc) & kRamMask;
    if (!validPointer(src, 0x10u) || rdF(ram, src + 0x08u) != kInfoX || rdF(ram, src + 0x0Cu) != kInfoY) return 0u;
    return info;
}

void showInfo(uint8_t* ram, uint32_t waza) {
    if (g_hidInfo && waza && infoEntry(ram, waza) == g_hidInfo)
        wr32(ram, g_hidInfo + kEntFlags, rd32(ram, g_hidInfo + kEntFlags) & ~kNoDraw);
    g_hidInfo = 0u;
}

void leaveSlot(uint8_t* ram, uint32_t waza) {
    g_onSlot = false;
    showInfo(ram, waza);
}

void unfake(uint8_t* ram) {
    if (!g_faked) return;
    if (cursorOf(ram, g_faked) == -1) ram[(g_faked + kWazaCursor) & kRamMask] = static_cast<uint8_t>(kRow0);
    g_faked = 0u;
}

uint16_t glyph(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<uint16_t>(0x40 + (c - 'A'));
    if (c >= 'a' && c <= 'z') return static_cast<uint16_t>(0x5A + (c - 'a'));
    if (c == ':') return 0x31u;
    return kSpace;
}

void cyclePunish(uint8_t* ram) {
    const uint32_t data = dataPointer(ram);
    if (!data) return;
    Block block;
    readBlock(ram, data, block);
    const int at = activePosition(ram);
    block.pick[at] = static_cast<uint8_t>((block.pick[at] + 1) % kPickCount);
    writeBlock(ram, data, block);
    g_pick.store(block.pick[at], std::memory_order_relaxed);
    LOGR("buck breaker: punish -> %s (slot %d)", kPickNames[block.pick[at]], at);
}

}  // namespace

void gh_buck_breaker_style_created(uint8_t* rdram, int from, int to) {
    if (!rdram || from < 0 || from >= kPositions || to < 0 || to >= kPositions || from == to) return;
    const uint32_t data = dataPointer(rdram);
    if (!data) return;
    Block block;
    readBlock(rdram, data, block);
    if (block.pick[to] == block.pick[from]) return;
    block.pick[to] = block.pick[from];
    writeBlock(rdram, data, block);
}

void gh_buck_breaker_frame(ps2::CpuContext& ctx) {
    if (gh_buck_breaker) ensureMotionSetsLoaded(ctx);
    uint8_t* ram = ctx.rdram;
    const uint32_t data = dataPointer(ram);
    int pick = Normal;
    if (data && gh_buck_breaker) {
        Block block;
        readBlock(ram, data, block);
        pick = block.pick[activePosition(ram)];
    }
    g_pick.store(pick, std::memory_order_relaxed);

    if (g_onSlot || g_hidInfo) {
        const uint32_t waza = techniquesScreen(ram);
        if (!waza) {
            g_onSlot = false;
            g_hidInfo = 0u;
        } else if (!gh_buck_breaker || ram[(waza + kWazaState) & kRamMask] != 0u) {
            leaveSlot(ram, waza);
        }
    }
}

void gh_buck_breaker_on_layout_move(ps2::CpuContext& ctx) {
    if (!g_faked) return;
    uint8_t* ram = ctx.rdram;
    const uint32_t layout = ctx.gpr[4].u32[0] & kRamMask;
    if (layout == ((g_faked + kSlotsLayout) & kRamMask)) {
        unfake(ram);
        return;
    }
    if (layout != g_faked) return;
    const uint32_t waza = layout;
    const uint32_t frame = partOf(ram, waza, kCursorFrame);
    const uint32_t back = partOf(ram, waza, kReturnFrame);
    if (validPointer(frame, kEntSize)) {
        const float x0 = rdF(ram, kColumn1Places);
        const float y0 = rdF(ram, kColumn1Places + 4u);
        const float y1 = rdF(ram, kColumn1Places + 12u);
        wr32(ram, frame + kEntFlags, rd32(ram, frame + kEntFlags) & ~kNoDraw);
        wrF(ram, frame + kEntPosX, x0);
        wrF(ram, frame + kEntPosY, y0 - (y1 - y0));
    }
    if (validPointer(back, kEntSize)) wr32(ram, back + kEntFlags, rd32(ram, back + kEntFlags) | kNoDraw);
    if (!g_hidInfo) {
        if (const uint32_t info = infoEntry(ram, waza); info && (rd32(ram, info + kEntFlags) & kNoDraw) == 0u) {
            wr32(ram, info + kEntFlags, rd32(ram, info + kEntFlags) | kNoDraw);
            g_hidInfo = info;
        }
    }
}

// ---- Hooks & EE_FUNC overrides ----------------------------------------------------------------------------------

// Replaces sltiu v1, a0, 0x7A at 0x002DD02C (func_002DCD50): redirect generic stun punishes to active pick.
EE_MID_HOOK_BOOL(gh_buck_breaker_case) {
    uint8_t* rdram = ctx.rdram;
    g_gorillaPrompt = false;
    uint32_t index = ctx.gpr[4].u32[0];
    const int pick = gh_buck_breaker ? g_pick.load(std::memory_order_relaxed) : Normal;
    if (pick > Normal && pick < kPickCount && tableOk(rdram)) {
        const uint32_t was = index < kCases ? rd32(rdram, kCaseTable + 4u * index) : kSuplexCase;
        const uint32_t enemy = ctx.gpr[17].u32[0];
        const int fit = fitPunish(pick);
        const bool gorilla = (pick == Suplex) && gh_punish_fit::suplexAsGorilla(rdram, enemy);
        if (genericCase(was) && !(fit >= 0 && !gorilla && gh_punish_fit::doesntFit(rdram, enemy, fit))) {
            if (gorilla && ensureMotions(rdram, enemy, kGorillaSet)) {
                index = 0x278u - 0x205u;
                g_gorillaPrompt = true;
            } else if (ensureMotions(rdram, enemy, pick)) {
                index = kPickIndex[pick];
            }
        }
    }
    if (gh_buck_breaker && tableOk(rdram)) {
        const uint32_t own = ctx.gpr[4].u32[0] < kCases ? rd32(rdram, kCaseTable + 4u * ctx.gpr[4].u32[0]) : kSuplexCase;
        const uint32_t now = index < kCases ? rd32(rdram, kCaseTable + 4u * index) : kSuplexCase;
        gh_punish_fit::setChanged(ctx.gpr[17].u32[0], now != own);
        markBoobplex(ctx.gpr[17].u32[0],
                     now != own && now == kSuplexCase && !g_gorillaPrompt &&
                         gh_punish_fit::suplexIsChestGrab(rdram, ctx.gpr[17].u32[0]));
    } else {
        gh_punish_fit::setChanged(ctx.gpr[17].u32[0], false);
        markBoobplex(ctx.gpr[17].u32[0], false);
    }
    ctx.gpr[4].s64[0] = static_cast<int32_t>(index);
    ctx.gpr[3].u64[0] = (index < kCases) ? 1ull : 0ull;
    return true;
}

// Replaces addiu v0, v0, 0x3011 at 0x001F778C (func_001F7680): show "BOOBPLEX" prompt on women chest-grab Suplex.
EE_MID_HOOK_BOOL(gh_buck_breaker_prompt_text) {
    uint8_t* rdram = ctx.rdram;
    const uint32_t word = ctx.gpr[2].u32[0];
    uint32_t message = word + 0x3011u;
    const uint32_t entry = ctx.gpr[5].u32[0] & kRamMask;
    if (gh_buck_breaker && word == 0xDu && entry >= 0x100000u && entry < kRamSize - 0x44u &&
        rd32(rdram, entry + 0x18u) == 0xAu) {
        const uint32_t enemy = rd32(rdram, entry + 0x14u) & kRamMask;
        if (enemy && std::find(std::begin(g_boobplexEnemies), std::end(g_boobplexEnemies), enemy) !=
                         std::end(g_boobplexEnemies)) {
            static constexpr uint16_t kText[] = {0x41, 0x4E, 0x4E, 0x41, 0x4F, 0x4B, 0x44, 0x57, 0x8001};
            std::memcpy(rdram + kBoobplexText, kText, sizeof(kText));
            if (pointMessage(rdram, kBoobplexMessage, kBoobplexText)) message = kBoobplexMessage;
        }
    }
    ctx.gpr[2].s64[0] = static_cast<int32_t>(message);
    return true;
}

// 0x0016DD78 (cSubScrWaza::draw): draw the 6th right-column "Punish: <Pick>" slot above row 0.
EE_MID_HOOK(gh_buck_breaker_slot) {
    if (!gh_buck_breaker) return;
    uint8_t* ram = ctx.rdram;
    const uint32_t waza = ctx.gpr[20].u32[0] & kRamMask;
    if (waza != techniquesScreen(ram)) return;
    unfake(ram);
    const uint32_t data = dataPointer(ram);
    const uint32_t entries = rd32(ram, waza + kIdEnt) & kRamMask;
    const uint32_t count = rd32(ram, waza + kIdEntNum);
    if (!data || count == 0u || count > 400u || !validPointer(entries, count * kEntSize)) return;

    auto inLayout = [&](uint32_t e) {
        return e >= entries && e < entries + count * kEntSize && (e - entries) % kEntSize == 0u;
    };
    const uint32_t name = partOf(ram, waza, kNameRow4);
    const uint32_t above = partOf(ram, waza, kNameRow3);
    const uint32_t button = partOf(ram, waza, kButtonRow4);
    const uint32_t top = partOf(ram, waza, kNameRow0);
    if (!inLayout(name) || !inLayout(above) || !inLayout(button) || !inLayout(top) ||
        ram[(name + kEntKind) & kRamMask] != kIdentKindText)
        return;

    uint32_t box = 0u;
    for (uint32_t i = 0; i < count && !box; ++i) {
        const uint32_t e = entries + i * kEntSize;
        if (e != button && ((rd32(ram, e + kEntParent) & kRamMask) == (name & kRamMask)) &&
            static_cast<int8_t>(ram[(e + kEntId) & kRamMask]) == -1 && ram[(e + kEntKind) & kRamMask] != kIdentKindText)
            box = e;
    }
    if (!box) return;

    const float stepX = rdF(ram, name + kEntDrawX) - rdF(ram, above + kEntDrawX);
    const float stepY = rdF(ram, name + kEntDrawY) - rdF(ram, above + kEntDrawY);
    if (!(stepX > -2.0f && stepX < 2.0f && stepY > 10.0f && stepY < 100.0f)) return;
    const float dx = rdF(ram, top + kEntDrawX) - rdF(ram, name + kEntDrawX) - stepX;
    const float dy = rdF(ram, top + kEntDrawY) - rdF(ram, name + kEntDrawY) - stepY;

    Block block;
    readBlock(ram, data, block);
    const int pick = block.pick[activePosition(ram)];
    std::vector<uint16_t> text;
    for (const char* c = "Punish: "; *c; ++c) text.push_back(glyph(*c));
    for (const char* c = kPickNames[pick]; *c; ++c) text.push_back(glyph(*c));
    text.push_back(kEnd);
    if (text.size() * sizeof(uint16_t) > kSlotTextRoom) return;
    std::memcpy(ram + kSlotText, text.data(), text.size() * sizeof(uint16_t));
    if (!pointMessage(ram, kSlotMessage, kSlotText)) return;

    std::vector<uint32_t> keep{name, box, button};
    for (uint32_t p = rd32(ram, name + kEntParent) & kRamMask; p && inLayout(p) && keep.size() < 24u;
         p = rd32(ram, p + kEntParent) & kRamMask)
        keep.push_back(p);
    std::vector<uint32_t> flags(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = entries + i * kEntSize;
        flags[i] = rd32(ram, e + kEntFlags);
        bool kept = false;
        for (uint32_t k : keep) kept = kept || (k == e);
        if (!kept) wr32(ram, e + kEntFlags, flags[i] | kNoDraw);
    }

    struct Was {
        uint32_t entry;
        float x, y;
    };
    const Was places[3] = {
        {name, rdF(ram, name + kEntDrawX), rdF(ram, name + kEntDrawY)},
        {box, rdF(ram, box + kEntDrawX), rdF(ram, box + kEntDrawY)},
        {button, rdF(ram, button + kEntDrawX), rdF(ram, button + kEntDrawY)},
    };
    const uint16_t msg = rd16(ram, name + kEntMsg);
    const uint8_t colourSet = ram[(name + kEntColourSet) & kRamMask];
    float uv[4];
    for (int i = 0; i < 4; ++i) uv[i] = rdF(ram, button + kEntUv + 4u * static_cast<uint32_t>(i));

    for (const Was& w : places) {
        wrF(ram, w.entry + kEntDrawX, w.x + dx);
        wrF(ram, w.entry + kEntDrawY, w.y + dy);
    }
    wr16(ram, name + kEntMsg, kSlotMessage);
    ram[(name + kEntColourSet) & kRamMask] = g_onSlot ? kBright : kDim;
    for (int i = 0; i < 4; ++i) wrF(ram, button + kEntUv + 4u * static_cast<uint32_t>(i), kCircleUv[i]);

    callGuest(ctx, kTrans, {waza});

    for (const Was& w : places) {
        wrF(ram, w.entry + kEntDrawX, w.x);
        wrF(ram, w.entry + kEntDrawY, w.y);
    }
    wr16(ram, name + kEntMsg, msg);
    ram[(name + kEntColourSet) & kRamMask] = colourSet;
    for (int i = 0; i < 4; ++i) wrF(ram, button + kEntUv + 4u * static_cast<uint32_t>(i), uv[i]);
    for (uint32_t i = 0; i < count; ++i) wr32(ram, entries + i * kEntSize + kEntFlags, flags[i]);
}

// cSubScrWaza::update (0x0016C730): fake cursor -1 when cursor is on the Punish slot.
EE_FUNC(sub_0016C730) {
    uint8_t* ram = ctx.rdram;
    const uint32_t waza = ctx.gpr[4].u32[0] & kRamMask;
    if (waza == techniquesScreen(ram)) {
        unfake(ram);
        if (g_onSlot) {
            if (!gh_buck_breaker || ram[(waza + kWazaState) & kRamMask] != 0u ||
                ram[(waza + kWazaColumn) & kRamMask] != 1u || cursorOf(ram, waza) != kRow0) {
                leaveSlot(ram, waza);
            } else {
                ram[(waza + kWazaCursor) & kRamMask] = 0xFFu;
                g_faked = waza;
            }
        }
    }
    __imp__sub_0016C730(ctx);
}

// cSubScrWaza::input (0x0016DF38): handle Up/Down/OK navigation on the Punish slot.
EE_FUNC(sub_0016DF38) {
    uint8_t* ram = ctx.rdram;
    if (gh_buck_breaker) {
        const uint32_t waza = ctx.gpr[4].u32[0] & kRamMask;
        if (waza == techniquesScreen(ram)) {
            unfake(ram);
            if (ram[(waza + kWazaState) & kRamMask] != 0u) {
                if (g_onSlot) leaveSlot(ram, waza);
            } else {
                uint64_t trg = rd64(ram, kCmdTrgAddr);
                uint64_t rep = rd64(ram, kCmdRepAddr);
                const uint8_t column = ram[(waza + kWazaColumn) & kRamMask];
                const int8_t row = cursorOf(ram, waza);
                const bool onRow0 = (column == 1u && row == kRow0);
                bool sound = false;
                if (!g_onSlot) {
                    if (onRow0 && (rep & kCmdUp)) {
                        g_onSlot = true;
                        rep &= ~kCmdUp;
                        sound = true;
                    } else if (column == 1u && row == -1 && (rep & kCmdDown)) {
                        g_onSlot = true;
                    }
                } else if (!onRow0) {
                    leaveSlot(ram, waza);
                } else if (trg & kCmdOk) {
                    cyclePunish(ram);
                    trg &= ~kCmdOk;
                    sound = true;
                } else if (rep & kCmdDown) {
                    leaveSlot(ram, waza);
                    rep &= ~kCmdDown;
                    sound = true;
                } else if ((rep & kCmdUp) || (trg & (kCmdSide | kCmdCancel))) {
                    leaveSlot(ram, waza);
                }
                wr64(ram, kCmdTrgAddr, trg);
                wr64(ram, kCmdRepAddr, rep);
                if (sound) callGuest(ctx, kSeCall, {0x5FEE00u, 0u, kCursorSound, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u});
            }
        }
    }
    __imp__sub_0016DF38(ctx);
}

// cActionButton::set (0x001F7858): show "SUPLEX" instead of "GORILLA SUPLEX" when Suplex pick uses Gorilla Suplex.
EE_FUNC(sub_001F7858) {
    const bool gorilla = g_gorillaPrompt;
    g_gorillaPrompt = false;
    if (ctx.gpr[5].u32[0] == 0xAu && gorilla && ctx.gpr[6].u32[0] == 0x26u) ctx.gpr[6].s64[0] = 0xD;
    __imp__sub_001F7858(ctx);
}
