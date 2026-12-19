// Modern roulette hint bar layout (SLUS_215.03), ported from God Hand: Rearmed's roulette_bar.cpp (GPL-3).
#include "roulette_bar.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

// Defined in src/gameplay/menu_buttons.cpp (0 = Classic, 1 = Western, 2 = Japanese).
extern uint32_t gh_menu_buttons;

namespace gh_roulette_bar {
namespace {

constexpr uint32_t kRamMask = 0x1FFFFFFu;
constexpr uint16_t kBarMessage = 0x30F2u;
constexpr uint32_t kEntryKind = 0x88u;
constexpr uint32_t kEntryMsg = 0x90u;
constexpr uint32_t kEntryDrawX = 0x50u;
constexpr uint32_t kEntryDrawSclX = 0x58u;
constexpr uint32_t kEntryDrawSclY = 0x5Cu;
constexpr uint8_t kKindText = 2u;
constexpr float kPad = 14.0f;

bool modernButtons() { return gh_menu_buttons == 1u || gh_menu_buttons == 2u; }

struct Extent {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    bool valid() const { return x0 <= x1; }
    void add(float a, float b, float c, float d) {
        x0 = std::min(x0, a);
        x1 = std::max(x1, b);
        y0 = std::min(y0, c);
        y1 = std::max(y1, d);
    }
};

struct Entry {
    Extent now, last;
    float usedSclX = 0.0f, usedDrawX = 0.0f, pendSclX = 0.0f, pendDrawX = 0.0f;
    bool used = false, pend = false, glyphs = false, lastGlyphs = false;
};

uint32_t g_layout = 0u, g_text = 0u;
float g_placedX0 = 1e9f, g_placedX1 = -1e9f;
std::unordered_map<uint32_t, Entry> g_entries;
float g_barRight = 0.0f, g_barWidth = 0.0f;
bool g_barKnown = false;

float rdF(const uint8_t* rdram, uint32_t address) {
    float v = 0.0f;
    std::memcpy(&v, rdram + (address & kRamMask), sizeof(v));
    return v;
}
void wrF(uint8_t* rdram, uint32_t address, float v) { std::memcpy(rdram + (address & kRamMask), &v, sizeof(v)); }
uint16_t rd16(const uint8_t* rdram, uint32_t address) {
    uint16_t v = 0u;
    std::memcpy(&v, rdram + (address & kRamMask), sizeof(v));
    return v;
}

bool textMetrics(float& perScale, float& centreOff) {
    const auto it = g_entries.find(g_text);
    if (it == g_entries.end() || !it->second.used || !it->second.last.valid() || it->second.usedSclX <= 0.0f) return false;
    const Entry& t = it->second;
    perScale = (t.last.x1 - t.last.x0) / t.usedSclX;
    centreOff = (0.5f * (t.last.x0 + t.last.x1) - t.usedDrawX) / t.usedSclX;
    return perScale > 1.0f && std::isfinite(perScale);
}

bool overlapsText(const Extent& e) {
    const auto it = g_entries.find(g_text);
    if (it == g_entries.end() || !it->second.last.valid()) return false;
    const Extent& t = it->second.last;
    const float centre = 0.5f * (t.y0 + t.y1);
    return e.valid() && e.y0 <= centre && e.y1 >= centre;
}

}  // namespace

void onEntry(uint8_t* rdram, uint32_t layout, uint32_t entry) {
    if (!modernButtons() || !rdram || entry == 0u) return;
    const bool isText = rdram[(entry + kEntryKind) & kRamMask] == kKindText && rd16(rdram, entry + kEntryMsg) == kBarMessage;
    if (isText && (entry != g_text || layout != g_layout)) {
        g_text = entry;
        g_layout = layout;
        g_entries.clear();
        g_barKnown = false;
    }
    if (g_layout == 0u || layout != g_layout) return;
    Entry& e = g_entries[entry];
    float sclX = rdF(rdram, entry + kEntryDrawSclX);
    float drawX = rdF(rdram, entry + kEntryDrawX);
    float perScale = 0.0f, centreOff = 0.0f;
    const float textSclY = rdF(rdram, g_text + kEntryDrawSclY);
    if (g_barKnown && std::isfinite(textSclY) && textSclY > 0.0f && textMetrics(perScale, centreOff)) {
        const float textSclX = std::min(textSclY, (g_barWidth - 2.0f * kPad) / perScale);
        const float width = perScale * textSclX;
        if (isText) {
            sclX = textSclX;
            drawX = g_barRight - kPad - 0.5f * width - centreOff * sclX;
            wrF(rdram, entry + kEntryDrawSclX, sclX);
            wrF(rdram, entry + kEntryDrawX, drawX);
        }
    }
    e.pendSclX = sclX;
    e.pendDrawX = drawX;
    e.pend = true;
}

void onDraw(uint32_t layout, uint32_t entry, float x0, float x1, float y0, float y1, bool glyph) {
    if (g_layout == 0u || layout != g_layout) return;
    const auto it = g_entries.find(entry);
    if (it == g_entries.end()) return;
    it->second.now.add(x0, x1, y0, y1);
    it->second.glyphs = it->second.glyphs || glyph;
}

void onPlaced(uint32_t layout, uint32_t entry, float x0, float x1) {
    if (g_layout == 0u || layout != g_layout || entry != g_text) return;
    g_placedX0 = std::min(g_placedX0, x0);
    g_placedX1 = std::max(g_placedX1, x1);
}

bool cutBar(uint32_t layout, uint32_t entry, float x0, float x1, float y0, float y1, float& newX0) {
    if (!modernButtons() || g_layout == 0u || layout != g_layout || entry == g_text || g_placedX0 > g_placedX1) return false;
    const auto it = g_entries.find(g_text);
    if (it == g_entries.end() || !it->second.last.valid()) return false;
    const float middle = 0.5f * (it->second.last.y0 + it->second.last.y1);
    if (y0 > middle || y1 < middle || x1 <= g_placedX1 || x0 >= g_placedX0) return false;
    newX0 = g_placedX0 - (x1 - g_placedX1);
    return newX0 > x0 && newX0 < x1;
}

void onFrame() {
    g_placedX0 = 1e9f;
    g_placedX1 = -1e9f;
    Extent bar;
    bool any = false;
    for (auto& [entry, e] : g_entries) {
        if (e.now.valid() && e.pend) {
            e.last = e.now;
            e.lastGlyphs = e.glyphs;
            e.usedSclX = e.pendSclX;
            e.usedDrawX = e.pendDrawX;
            e.used = true;
        }
        e.pend = false;
        e.glyphs = false;
        e.now = Extent{};
    }
    for (auto& [entry, e] : g_entries) {
        if (entry == g_text || e.lastGlyphs || !e.used || !overlapsText(e.last)) continue;
        bar.add(e.last.x0, e.last.x1, e.last.y0, e.last.y1);
        any = true;
    }
    if (!any) return;
    if (!g_barKnown) {
        g_barRight = bar.x1;
        g_barWidth = bar.x1 - bar.x0;
        g_barKnown = g_barWidth > 8.0f;
    }
}

void resetForTest() {
    g_layout = 0u;
    g_text = 0u;
    g_placedX0 = 1e9f;
    g_placedX1 = -1e9f;
    g_entries.clear();
    g_barRight = 0.0f;
    g_barWidth = 0.0f;
    g_barKnown = false;
}

}  // namespace gh_roulette_bar
