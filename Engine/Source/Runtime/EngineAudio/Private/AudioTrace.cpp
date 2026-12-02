#include "AudioTrace.h"

#include <Base/Endian.h>
#include <TraceCapture/TraceCounter.h>
#include <TraceCapture/TraceSession.h>
#include <TraceCapture/TraceWrite.h>

// 오디오 trace(Docs/Design/AudioSystem 3.49.2절 AU8a — UE AudioChannel 대응)다.
namespace rocks {

namespace {

TraceChannel AudioTraceChannel{"audio", "Audio playback lifecycle"};

// Audio.Playback 고정부 배치(little-endian)다.
constexpr usize PlaybackSlotOffset = 0;
constexpr usize PlaybackGenerationOffset = 4;
constexpr usize PlaybackKindOffset = 8;
constexpr usize PlaybackReasonOffset = 9;
constexpr usize PlaybackMixFrameOffset = 10;
constexpr usize PlaybackFixedBytes = 18;

constexpr TraceField AudioPlaybackFields[] = {
    {"slot", TraceFieldType::UInt32, PlaybackSlotOffset},
    {"generation", TraceFieldType::UInt32, PlaybackGenerationOffset},
    {"kind", TraceFieldType::UInt8, PlaybackKindOffset},
    {"reason", TraceFieldType::UInt8, PlaybackReasonOffset},
    {"mixFrame", TraceFieldType::UInt64, PlaybackMixFrameOffset},
};

TraceEventType AudioPlaybackType{"Audio.Playback", AudioTraceChannel, PlaybackFixedBytes,
                                 AudioPlaybackFields};

// Audio.PlaybackRequested 고정부 배치다.
constexpr usize RequestSlotOffset = 0;
constexpr usize RequestGenerationOffset = 4;
constexpr usize RequestSceneOffset = 8;
constexpr usize RequestRevisionOffset = 12;
constexpr usize RequestAssetHighOffset = 20;
constexpr usize RequestAssetLowOffset = 28;
constexpr usize RequestFixedBytes = 36;

constexpr TraceField AudioRequestFields[] = {
    {"slot", TraceFieldType::UInt32, RequestSlotOffset},
    {"generation", TraceFieldType::UInt32, RequestGenerationOffset},
    {"scene", TraceFieldType::UInt32, RequestSceneOffset},
    {"revision", TraceFieldType::UInt64, RequestRevisionOffset},
    {"assetHigh", TraceFieldType::UInt64, RequestAssetHighOffset},
    {"assetLow", TraceFieldType::UInt64, RequestAssetLowOffset},
};

TraceEventType AudioRequestType{"Audio.PlaybackRequested", AudioTraceChannel, RequestFixedBytes,
                                AudioRequestFields};

struct RequestRecord {
    uint8 bytes[RequestFixedBytes] = {};
};

struct PlaybackRecord {
    uint8 bytes[PlaybackFixedBytes] = {};
};

// 카운터(3.49.2절)다.
TraceCounter ActiveVoicesCounter{"audio.voices.active", TraceCounterKind::Integer};
TraceCounter StoppingVoicesCounter{"audio.voices.stopping", TraceCounterKind::Integer};
TraceCounter VoicelessCounter{"audio.playbacks.voiceless", TraceCounterKind::Integer};
TraceCounter VirtualCounter{"audio.playbacks.virtual", TraceCounterKind::Integer};
TraceCounter StreamsCounter{"audio.streams.active", TraceCounterKind::Integer};
TraceCounter WideStreamsCounter{"audio.streams.wide", TraceCounterKind::Integer};
TraceCounter DeviceSwapsCounter{"audio.device.swaps", TraceCounterKind::Integer};
TraceCounter BusesCounter{"audio.buses.live", TraceCounterKind::Integer};
TraceCounter EffectsCounter{"audio.effects.live", TraceCounterKind::Integer};
TraceCounter ReverbWetCounter{"audio.reverb.wet", TraceCounterKind::Float};
TraceCounter ClippedCounter{"audio.mixer.clipped", TraceCounterKind::Integer};
TraceCounter NonFiniteCounter{"audio.mixer.nonfinite", TraceCounterKind::Integer};
TraceCounter StarvedCounter{"audio.mixer.starvedframes", TraceCounterKind::Integer};
TraceCounter UnderrunCounter{"audio.output.underruns", TraceCounterKind::Integer};
// 지난 프레임 이후 블록 렌더 시간의 구간 최대(블록 기간 %, 칸 위 끝 — 넘침은 201)다(3.50.10절).
// 대기 박자 명령 수다(3.52.5절).
TraceCounter BeatPendingCounter{"audio.beat.pending", TraceCounterKind::Integer};
// 살아 있는 제어 버스 믹스 수다(3.53.7절).
TraceCounter ModulationMixesCounter{"audio.modulation.mixes", TraceCounterKind::Integer};
TraceCounter RenderMaxPercentCounter{"audio.render.maxpercent", TraceCounterKind::Integer};

} // namespace

Result<void> RegisterAudioTraceTypes(TraceSession& session) noexcept {
    if (auto channel = session.RegisterChannel(AudioTraceChannel, false); !channel) {
        return channel;
    }

    if (auto registered = session.RegisterEventType(AudioPlaybackType); !registered) {
        (void)session.UnregisterChannel(AudioTraceChannel);
        return registered;
    }

    if (auto registered = session.RegisterEventType(AudioRequestType); !registered) {
        (void)session.UnregisterEventType(AudioPlaybackType);
        (void)session.UnregisterChannel(AudioTraceChannel);
        return registered;
    }

    return Result<void>::Success();
}

Result<void> UnregisterAudioTraceTypes(TraceSession& session) noexcept {
    if (auto type = session.UnregisterEventType(AudioRequestType); !type) {
        return type;
    }

    if (auto type = session.UnregisterEventType(AudioPlaybackType); !type) {
        return type;
    }

    return session.UnregisterChannel(AudioTraceChannel);
}

void TraceAudioPlaybackRequested(PlaybackHandle handle, uint32 scene, const AssetId& asset,
                                 uint64 revision) noexcept {
    if (!AudioTraceChannel.IsEnabled()) {
        return;
    }

    RequestRecord record;
    StoreLittleEndian<uint32>(record.bytes + RequestSlotOffset, handle.slot);
    StoreLittleEndian<uint32>(record.bytes + RequestGenerationOffset, handle.generation);
    StoreLittleEndian<uint32>(record.bytes + RequestSceneOffset, scene);
    StoreLittleEndian<uint64>(record.bytes + RequestRevisionOffset, revision);
    StoreLittleEndian<uint64>(record.bytes + RequestAssetHighOffset, asset.value.high);
    StoreLittleEndian<uint64>(record.bytes + RequestAssetLowOffset, asset.value.low);
    (void)TraceWrite(AudioRequestType, record);
}

void TraceAudioPlaybackEvent(const PlaybackEvent& event) noexcept {
    if (!AudioTraceChannel.IsEnabled()) {
        return;
    }

    PlaybackRecord record;
    StoreLittleEndian<uint32>(record.bytes + PlaybackSlotOffset, event.handle.slot);
    StoreLittleEndian<uint32>(record.bytes + PlaybackGenerationOffset, event.handle.generation);
    record.bytes[PlaybackKindOffset] = static_cast<uint8>(event.kind);
    record.bytes[PlaybackReasonOffset] = static_cast<uint8>(event.reason);
    StoreLittleEndian<uint64>(record.bytes + PlaybackMixFrameOffset, event.mixFrame);
    (void)TraceWrite(AudioPlaybackType, record);
}

void UpdateAudioTraceCounters(const AudioControlStats& stats,
                              const audio::AudioMixerCounters& mixer,
                              const audio::AudioOutputRingCounters& ring, uint32 deviceSwaps,
                              uint32 renderMaxPercent) noexcept {
    ActiveVoicesCounter.Set(static_cast<int64>(stats.activeVoices));
    StoppingVoicesCounter.Set(static_cast<int64>(stats.stoppingVoices));
    VoicelessCounter.Set(static_cast<int64>(stats.voicelessPlaybacks));
    VirtualCounter.Set(static_cast<int64>(stats.virtualPlaybacks));
    StreamsCounter.Set(static_cast<int64>(stats.activeStreams));
    WideStreamsCounter.Set(static_cast<int64>(stats.activeWideStreams));
    DeviceSwapsCounter.Set(static_cast<int64>(deviceSwaps));
    BusesCounter.Set(static_cast<int64>(stats.liveBuses));
    EffectsCounter.Set(static_cast<int64>(stats.liveEffects));
    ReverbWetCounter.SetFloat(static_cast<double>(stats.reverbWet));
    ClippedCounter.Set(static_cast<int64>(mixer.clippedSamples));
    NonFiniteCounter.Set(static_cast<int64>(mixer.nonFiniteSamples));
    StarvedCounter.Set(static_cast<int64>(mixer.streamStarvedFrames));
    UnderrunCounter.Set(static_cast<int64>(ring.underrunCallbacks));
    RenderMaxPercentCounter.Set(static_cast<int64>(renderMaxPercent));
    BeatPendingCounter.Set(static_cast<int64>(stats.beatCommandsPending));
    ModulationMixesCounter.Set(static_cast<int64>(stats.controlMixes));
}

} // namespace rocks
