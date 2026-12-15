#include "cpu/ee_abi.h"
#include "core/log.h"
#include "kernel/runtime.h"
#include "kernel/scheduler.h"
#include "audio/audio.h"
#include "core/input.h"
#include "video/libav.h"
extern "C" {
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <chrono>
#include <memory>

namespace {
using Audio = ps2::host::AudioEngine;
using Clock = std::chrono::steady_clock;
constexpr uint32_t movie_handle = 0x53464401;

struct Sofdec {
    ps2::Runtime& rt;
    ps2::host::IsoFileEntry archive;
    uint32_t offset = 0, remaining = 0;
    AVIOContext* io = nullptr;
    AVFormatContext* demux = nullptr;
    AVCodecContext* decoder = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwsContext* scaler = nullptr;
    Audio::AdxStreamState adx;
    std::vector<int16_t> pcm;
    std::vector<uint32_t> pixels;
    Clock::time_point previous;
    double elapsed = 0;
    unsigned pictures = 0;
    bool draining = false;
    bool finished = false;
    bool start_down = false;
    int width = 0, height = 0;

    explicit Sofdec(ps2::Runtime& runtime) : rt(runtime) {}
    ~Sofdec() {
        sws_freeContext(scaler);
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&decoder);
        avformat_close_input(&demux);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
    }

    static int read(void* opaque, uint8_t* dst, int size) {
        auto& s = *static_cast<Sofdec*>(opaque);
        if (!s.remaining) return AVERROR_EOF;
        const auto n = s.rt.iso->read_file_bytes(s.archive, s.offset, dst,
                                                std::min<unsigned>(size, s.remaining));
        if (!n) return AVERROR(EIO);
        s.offset += n;
        s.remaining -= n;
        return static_cast<int>(n);
    }

    bool open(unsigned id) {
        // US cMovie slots: Clover, credits, gallery credits, Public, Order, E3.
        static constexpr uint32_t files[] = {1439, 1443, 1443, 1442, 1441, 1440};
        if (id >= std::size(files) || !rt.iso || !packet || !frame) return false;
        const auto afs = rt.iso->find_file("_DATA.AFS");
        if (!afs) return false;
        archive = *afs;
        const uint32_t fid = (id == 1 || id == 2) && ps2::mem::read32(rt.cpu, 0x747a0c)
                             ? 1444 : files[id];
        uint32_t entry[2];
        if (rt.iso->read_file_bytes(archive, 8 + fid * 8, reinterpret_cast<uint8_t*>(entry),
                                    sizeof(entry)) != sizeof(entry)) return false;
        offset = entry[0];
        remaining = entry[1];
        if (!remaining || offset > archive.size || remaining > archive.size - offset) return false;

        constexpr int block = 65536;
        auto* buffer = static_cast<uint8_t*>(av_malloc(block));
        if (!buffer) return false;
        io = avio_alloc_context(buffer, block, 0, this, read, nullptr, nullptr);
        if (!io) { av_free(buffer); return false; }
        demux = avformat_alloc_context();
        if (!demux) return false;
        demux->pb = io;
        demux->flags |= AVFMT_FLAG_CUSTOM_IO;
        if (avformat_open_input(&demux, nullptr, av_find_input_format("mpeg"), nullptr) < 0)
            return false;
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
        decoder = avcodec_alloc_context3(codec);
        if (!decoder || !codec || avcodec_open2(decoder, codec, nullptr) < 0) return false;
        start_down = !(rt.pad_buttons & input::ds2::kStart);
        previous = Clock::now();
        LOGD("Sofdec: movie=%u AFS=%u", id, fid);
        return true;
    }

    bool next() {
        while (true) {
            const int rc = avcodec_receive_frame(decoder, frame);
            if (!rc) return true;
            if (rc != AVERROR(EAGAIN) || draining) return false;
            if (av_read_frame(demux, packet) < 0) {
                draining = true;
                avcodec_send_packet(decoder, nullptr);
                continue;
            }
            const int stream = demux->streams[packet->stream_index]->id;
            if (stream == 0x1e0) {
                if (avcodec_send_packet(decoder, packet) < 0) {
                    av_packet_unref(packet);
                    return false;
                }
            } else if (stream == 0x1c0 && rt.audio && (!adx.valid || adx.decoded_samples < adx.total_samples)) {
                const uint8_t* data = packet->data;
                size_t len = packet->size;
                if (!adx.valid && Audio::parse_adx_header(data, len, adx)) {
                    data += adx.data_offset;
                    len -= adx.data_offset;
                }
                bool eof = false;
                if (adx.valid) Audio::decode_adx_chunk(adx, data, len, pcm, eof);
            }
            av_packet_unref(packet);
        }
    }

    const uint32_t* present() {
        if (finished) return nullptr;
        const auto now = Clock::now();
        // All six streams are 30000/1001. Don't advance through a paused window.
        elapsed += std::min(0.1, std::chrono::duration<double>(now - previous).count());
        previous = now;
        const bool down = !(rt.pad_buttons & input::ds2::kStart);
        if (down && !start_down) finished = true;
        start_down = down;
        const unsigned due = 1 + static_cast<unsigned>(elapsed * 30000 / 1001);
        if (!finished && pictures >= due) return pixels.data();
        while (!finished && pictures < due) {
            if (!next()) finished = true;
            else ++pictures;
        }
        if (!pcm.empty()) {
            rt.audio->push_stream_pcm16(movie_handle, pcm.data(), pcm.size() / 2, adx.sample_rate);
            pcm.clear();
        }
        if (finished) {
            LOGD("Sofdec: frames=%u ADX samples=%u", pictures, adx.decoded_samples);
            return nullptr;
        }
        width = frame->width;
        height = frame->height;
        scaler = sws_getCachedContext(scaler, width, height, static_cast<AVPixelFormat>(frame->format),
                                     width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!scaler) { finished = true; return nullptr; }
        pixels.resize(static_cast<size_t>(width) * height);
        uint8_t* dst[4] = {reinterpret_cast<uint8_t*>(pixels.data())};
        const int stride[4] = {width * 4};
        sws_scale(scaler, frame->data, frame->linesize, 0, height, dst, stride);
        return pixels.data();
    }
};
std::unique_ptr<Sofdec> movie;
}

const uint32_t* movie_frame(int& width, int& height) {
    if (!movie) return nullptr;
    const auto* pixels = movie->present();
    width = movie->width;
    height = movie->height;
    return pixels;
}

EE_MID_HOOK(gh_wait_frame_interrupt) {
    // Only the four counter waits in the main loop are idle without a movie.
    // The end-of-frame call must not advance the guest clock.
    switch (ctx.gpr[31].u32[0]) {
    case 0x30ada0: case 0x30ade0: case 0x30ae40: case 0x30ae80: break;
    default: return;
    }
    if (!ctx.irq_enabled || ctx.load_irq_pending() ||
        ps2::mem::read8(ctx, ctx.gpr[4].u32[0] + 0x14)) return;
    auto& scheduler = *ctx.rt->scheduler;
    const auto next = scheduler.next_event_cycle();
    if (next > ctx.rt->virtual_cycles)
        scheduler.advance_cycles(ctx, next - ctx.rt->virtual_cycles);
}

EE_FUNC(sub_002B4BE8) {
    const auto id = ctx.gpr[5].u32[0];
    auto stream = std::make_unique<Sofdec>(*ctx.rt);
    if (movie || !stream->open(id)) {
        LOGW("Sofdec: cannot open movie %u", id);
        ctx.gpr[2].u64[0] = 0;
        return;
    }
    movie = std::move(stream);
    ctx.gpr[2].u64[0] = movie_handle;
}

EE_FUNC(sub_002B4EC8) {
    if (ctx.gpr[5].u32[0] != movie_handle) return __imp__sub_002B4EC8(ctx);
    ctx.gpr[2].u64[0] = movie && !movie->finished ? 2 : 0;
}

EE_FUNC(sub_002B4D68) {
    if (ctx.gpr[5].u32[0] != movie_handle) return __imp__sub_002B4D68(ctx);
    if (ctx.rt->audio) ctx.rt->audio->stop_voice(movie_handle);
    movie.reset();
}
