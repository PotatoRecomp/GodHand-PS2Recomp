#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gh_audio {

struct WavPcm16 {
    uint32_t sampleRate = 0;
    uint16_t channels = 0;
    std::vector<int16_t> stereo;  // interleaved L/R 16-bit PCM frames
};

// Pure parser for uncompressed RIFF/WAVE 16-bit PCM (mono or stereo -> interleaved stereo).
inline bool parseWavPcm16(const uint8_t* data, size_t size, WavPcm16& out) {
    out = WavPcm16{};
    if (!data || size < 44u) return false;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8u, "WAVE", 4) != 0) return false;

    auto rd16 = [data](size_t off) {
        uint16_t v = 0;
        std::memcpy(&v, data + off, 2);
        return v;
    };
    auto rd32 = [data](size_t off) {
        uint32_t v = 0;
        std::memcpy(&v, data + off, 4);
        return v;
    };

    bool haveFmt = false;
    uint16_t format = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    const uint8_t* pcmPtr = nullptr;
    uint32_t pcmBytes = 0;

    size_t pos = 12u;
    while (pos + 8u <= size) {
        const uint32_t chunkSize = rd32(pos + 4u);
        const size_t body = pos + 8u;
        if (body > size || chunkSize > size - body) break;
        if (std::memcmp(data + pos, "fmt ", 4) == 0 && chunkSize >= 16u) {
            format = rd16(body);
            channels = rd16(body + 2u);
            sampleRate = rd32(body + 4u);
            bitsPerSample = rd16(body + 14u);
            haveFmt = true;
        } else if (std::memcmp(data + pos, "data", 4) == 0) {
            pcmPtr = data + body;
            pcmBytes = chunkSize;
            break;
        }
        pos = body + static_cast<size_t>(chunkSize) + (chunkSize & 1u);
    }

    if (!haveFmt || !pcmPtr || pcmBytes < 2u) return false;
    if (format != 1u || bitsPerSample != 16u || (channels != 1u && channels != 2u)) return false;
    if (sampleRate < 8000u || sampleRate > 192000u) return false;

    const size_t frameBytes = static_cast<size_t>(channels) * 2u;
    const size_t frames = static_cast<size_t>(pcmBytes) / frameBytes;
    if (frames == 0u) return false;

    out.sampleRate = sampleRate;
    out.channels = channels;
    out.stereo.resize(frames * 2u);
    if (channels == 2u) {
        std::memcpy(out.stereo.data(), pcmPtr, frames * 4u);
    } else {
        for (size_t i = 0; i < frames; ++i) {
            int16_t s = 0;
            std::memcpy(&s, pcmPtr + i * 2u, 2);
            out.stereo[i * 2u] = s;
            out.stereo[i * 2u + 1u] = s;
        }
    }
    return true;
}

}  // namespace gh_audio
