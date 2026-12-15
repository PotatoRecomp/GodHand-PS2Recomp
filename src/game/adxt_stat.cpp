// The sound library frees an ADX channel slot only when ADXT's status (byte +1 of the ADXT object,
// read here) reaches PLAYEND. The port plays every ADX stream on the host, while the guest ADXT
// decoder is not fed by an IOP driver, so its status can end too early or never: a stuck slot
// rejects later scene voices. Report the host voice's real progress instead.
#include "cpu/ee_abi.h"
#include "cpu/ee_ops.h"
#include "kernel/runtime.h"
#include "audio/audio.h"

namespace {
constexpr int32_t kStatPlaying = 3;
constexpr int32_t kStatPlayEnd = 5;
constexpr int32_t kStatError = 6;

int32_t host_stat(ps2::CpuContext& ctx, uint32_t adxt, int32_t stat, int32_t ended) {
    if (!ctx.rt || !ctx.rt->audio || adxt == 0) return stat;
    switch (ctx.rt->audio->voice_state(adxt)) {
        case ps2::host::AudioEngine::VoiceState::Ended:
            return (stat >= 1 && stat < kStatPlayEnd) ? ended : stat;
        case ps2::host::AudioEngine::VoiceState::Active:
            return stat >= kStatPlayEnd ? kStatPlaying : stat;
        case ps2::host::AudioEngine::VoiceState::None:
            break;
    }
    return stat;
}
} // namespace

// ADXT_GetStat is also called inside CRI, so only the sound library's mono channel poll
// (0x374170) is answered from the host. That poll frees the slot on 0 or 6, never on 5.
EE_FUNC(sub_00329F98) {
    const uint32_t adxt = ctx.gpr[4].u32[0], ra = ctx.gpr[31].u32[0];
    __imp__sub_00329F98(ctx);
    if (ra == 0x0037418c) ctx.gpr[2].s64[0] = host_stat(ctx, adxt, ctx.gpr[2].s32[0], kStatError);
}
// Stereo channel status (0x3748a8 maps 5 and above to "finished").
EE_FUNC(sub_0032DC58) {
    const uint32_t adxt = ctx.gpr[4].u32[0], ra = ctx.gpr[31].u32[0];
    __imp__sub_0032DC58(ctx);
    if (ra == 0x003748cc) ctx.gpr[2].s64[0] = host_stat(ctx, adxt, ctx.gpr[2].s32[0], kStatPlayEnd);
}
