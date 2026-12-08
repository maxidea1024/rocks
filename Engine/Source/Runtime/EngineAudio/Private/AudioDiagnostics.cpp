#include "AudioDeviceContext.h"
#include "AudioEngineSettingsInternal.h"
#include "ControlBatch.h"

#include <Audio/Decibels.h>
#include <AudioAssets/AudioObjectKey.h>
#include <Base/Endian.h>
#include <Config/CVarCommand.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

// 오디오 진단(Docs/Design/AudioSystem 3.49절 AU8a): 콘솔 명령 audio.stats·playbacks·playback·
// buses·capture, 출력 WAV 캡처, 버스 meter 묶음 채우기다(UE au.Debug·stat Sounds·
// StartRecordingOutput 대응).
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioDiagnostics{"AudioDiagnostics"};

// meter가 0일 때 쓰는 dBFS 바닥이다.
constexpr float MeterFloorDb = -144.0f;

float MeterDb(float linear) noexcept {
    constexpr float FloorLinear = 1.0e-7f;
    return math::Max(audio::LinearToDecibels(linear, FloorLinear), MeterFloorDb);
}

// convolution 출력 방식 이름이다(audio::ConvolutionOutputMode 번호 — audio.buses).
const char* ConvolutionOutputName(uint8 mode) noexcept {
    switch (static_cast<audio::ConvolutionOutputMode>(mode)) {
    case audio::ConvolutionOutputMode::Direct:
        return "direct";
    case audio::ConvolutionOutputMode::Downmix:
        return "downmix";
    case audio::ConvolutionOutputMode::Upmix:
        return "upmix";
    case audio::ConvolutionOutputMode::Route:
        return "route";
    }

    return "unknown";
}

const char* StatusName(PlaybackStatus status) noexcept {
    switch (status) {
    case PlaybackStatus::Pending:
        return "Pending";
    case PlaybackStatus::Playing:
        return "Playing";
    case PlaybackStatus::Ignored:
        return "Ignored";
    case PlaybackStatus::Finished:
        return "Finished";
    }

    return "Unknown";
}

// 캡처 WAV 머리 칸이다(3.49.4·3.50.2절). 2채널 이하는 fmt 18 byte(type 3 IEEE float·cbSize 0),
// 그 위는 WAVE_FORMAT_EXTENSIBLE fmt 40 byte(subformat IEEE float·채널 마스크)이고, 둘 다
// fact(frame 수)와 data가 뒤따른다.
constexpr uint16 CaptureFloatFormat = 3;
constexpr uint16 CaptureExtensibleFormat = 0xFFFE;
constexpr uint16 CaptureBitsPerSample = 32;
constexpr uint32 CaptureFmtBytes = 18;
constexpr uint32 CaptureExtensibleFmtBytes = 40;
constexpr uint16 CaptureExtensibleExtraBytes = 22;
constexpr uint32 CaptureFactBytes = 4;
constexpr usize CaptureMaxHeaderBytes = 80;
constexpr uint32 CaptureMaxPlainChannels = 2;
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT {00000003-0000-0010-8000-00AA00389B71}의 data1 뒤 12 byte다.
constexpr uint8 CaptureFloatGuidTail[] = {0x00, 0x00, 0x10, 0x00, 0x80, 0x00,
                                          0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
// 채널 수별 표준 마스크다(Quad 0x33 FL FR BL BR — SL·SR 칸을 back에 둔다, 5.1 0x60F side, 7.1
// 0x63F — 내부 SL SR BL BR을 BL BR SL SR 순서로 바꿔 쓴다).
constexpr uint32 CaptureMaskQuad = 0x33;
constexpr uint32 CaptureMask51 = 0x60F;
constexpr uint32 CaptureMask71 = 0x63F;
constexpr uint32 CaptureQuadChannels = 4;
constexpr uint32 Capture51Channels = 6;
constexpr uint32 Capture71Channels = 8;
constexpr uint32 Capture71SideLeft = 4;
constexpr uint32 Capture71BackLeft = 6;

uint32 CaptureChannelMask(uint32 channels) noexcept {
    switch (channels) {
    case CaptureQuadChannels:
        return CaptureMaskQuad;
    case Capture51Channels:
        return CaptureMask51;
    case Capture71Channels:
        return CaptureMask71;
    default:
        return 0;
    }
}

// 7.1 캡처를 표준 순서로 바꾼다(내부 FL FR FC LFE SL SR BL BR → FL FR FC LFE BL BR SL SR).
void ReorderCapture71(Span<float> samples) noexcept {
    for (usize base = 0; base + Capture71Channels <= samples.Size(); base += Capture71Channels) {
        for (uint32 pair = 0; pair < 2; ++pair) {
            const usize side = base + Capture71SideLeft + pair;
            const usize back = base + Capture71BackLeft + pair;
            const float value = samples[side];
            samples[side] = samples[back];
            samples[back] = value;
        }
    }
}

// WAV(RIFF/WAVE IEEE float 32)로 쓴다. samples는 표준 채널 순서여야 한다.
Result<void> WriteWavFloat(const char* path, Span<const float> samples, uint32 channels,
                           uint32 sampleRate) noexcept {
    const bool extensible = channels > CaptureMaxPlainChannels;
    const uint32 fmtBytes = extensible ? CaptureExtensibleFmtBytes : CaptureFmtBytes;
    const usize headerBytes = 12 + 8 + fmtBytes + 8 + CaptureFactBytes + 8;
    const uint32 dataBytes = static_cast<uint32>(samples.Size() * sizeof(float));
    const uint32 frames = static_cast<uint32>(samples.Size() / channels);
    uint8 header[CaptureMaxHeaderBytes] = {};
    const auto tag = [&](usize at, const char* text) noexcept {
        for (usize index = 0; index < 4; ++index) {
            header[at + index] = static_cast<uint8>(text[index]);
        }
    };
    tag(0, "RIFF");
    StoreLittleEndian<uint32>(header + 4, static_cast<uint32>(headerBytes - 8) + dataBytes);
    tag(8, "WAVE");
    tag(12, "fmt ");
    StoreLittleEndian<uint32>(header + 16, fmtBytes);
    StoreLittleEndian<uint16>(header + 20,
                              extensible ? CaptureExtensibleFormat : CaptureFloatFormat);
    StoreLittleEndian<uint16>(header + 22, static_cast<uint16>(channels));
    StoreLittleEndian<uint32>(header + 24, sampleRate);
    StoreLittleEndian<uint32>(header + 28, sampleRate * channels * sizeof(float));
    StoreLittleEndian<uint16>(header + 32, static_cast<uint16>(channels * sizeof(float)));
    StoreLittleEndian<uint16>(header + 34, CaptureBitsPerSample);
    StoreLittleEndian<uint16>(header + 36, extensible ? CaptureExtensibleExtraBytes : 0);
    usize at = 38;
    if (extensible) {
        StoreLittleEndian<uint16>(header + at, CaptureBitsPerSample);
        StoreLittleEndian<uint32>(header + at + 2, CaptureChannelMask(channels));
        StoreLittleEndian<uint32>(header + at + 6, CaptureFloatFormat);
        for (usize index = 0; index < sizeof(CaptureFloatGuidTail); ++index) {
            header[at + 10 + index] = CaptureFloatGuidTail[index];
        }

        at += CaptureExtensibleExtraBytes;
    }

    tag(at, "fact");
    StoreLittleEndian<uint32>(header + at + 4, CaptureFactBytes);
    StoreLittleEndian<uint32>(header + at + 8, frames);
    at += 12;
    tag(at, "data");
    StoreLittleEndian<uint32>(header + at + 4, dataBytes);

    platform::File file;
    if (const platform::FileStatus opened = file.Open(path, platform::FileOpenMode::CreateAlways);
        !opened) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    const platform::FileTransfer head = file.WriteAll(header, headerBytes);
    const bool headWritten = static_cast<bool>(head.status);
    const bool bodyWritten =
        headWritten && static_cast<bool>(file.WriteAll(samples.Data(), dataBytes).status);
    const bool closed = static_cast<bool>(file.Close());
    if (!headWritten || !bodyWritten || !closed) {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    return Result<void>::Success();
}

Result<void> Report(cvar::CommandContext& context, const StringBuilderBase& text) noexcept {
    Log::Info(LogAudioDiagnostics, "{Dump}", text.View());
    return context.Write(text.View());
}

AudioEngineSubsystem* TargetOf(cvar::CommandContext& context) noexcept {
    return context.Target<AudioEngineSubsystem>();
}

Result<void> RunStats(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeStats(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunBeatClocks(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeBeatClocks(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunModulation(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeModulation(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunSignalBuses(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeSignalBuses(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunGraphs(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeGraphs(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunPlaybacks(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribePlaybacks(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunPlayback(cvar::CommandContext& context, int32 slot) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (slot < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto described = audio->DescribePlayback(static_cast<uint32>(slot), text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunBuses(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 처음 부르면 meter를 켠다(다음 프레임부터 값 — 기본 꺼짐).
    audio->SetBusMetering(true);

    StringBuilder<> text(context.GetAllocator());
    if (auto described = audio->DescribeBuses(text); !described) {
        return described;
    }

    return Report(context, text);
}

Result<void> RunCapture(cvar::CommandContext& context, float seconds, StringView path) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto started = audio->StartOutputCapture(seconds, path); !started) {
        return started;
    }

    StringBuilder<> text(context.GetAllocator());
    (void)text.TryAppendFormat("Capturing {} s of audio output to {}\n", seconds, path);
    return Report(context, text);
}

Result<void> RunStopCapture(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto stopped = audio->StopOutputCapture(); !stopped) {
        return stopped;
    }

    StringBuilder<> text(context.GetAllocator());
    (void)text.TryAppend("Stopping audio output capture\n");
    return Report(context, text);
}

// 장치 목록 줄 수 상한이다(콘솔 audio.devices).
constexpr usize ConsoleDeviceListLimit = 32;

Result<void> RunDevices(cvar::CommandContext& context) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    audio::AudioDeviceInfo devices[ConsoleDeviceListLimit];
    auto listed = audio->EnumerateOutputDevices(Span<audio::AudioDeviceInfo>(devices));
    if (!listed) {
        return Result<void>::Failure(listed.Error());
    }

    StringBuilder<> text(context.GetAllocator());
    const uint32 shown = listed.Value() < ConsoleDeviceListLimit
                             ? listed.Value()
                             : static_cast<uint32>(ConsoleDeviceListLimit);
    for (uint32 index = 0; index < shown; ++index) {
        (void)text.TryAppendFormat("device {} {}{}\n", index, StringView(devices[index].name),
                                   devices[index].isDefault ? " (default)" : "");
    }

    (void)text.TryAppendFormat("{} devices\n", listed.Value());
    return Report(context, text);
}

Result<void> RunDevice(cvar::CommandContext& context, int32 index) noexcept {
    AudioEngineSubsystem* audio = TargetOf(context);
    if (audio == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    audio::AudioDeviceId target;
    if (index >= 0) {
        audio::AudioDeviceInfo devices[ConsoleDeviceListLimit];
        auto listed = audio->EnumerateOutputDevices(Span<audio::AudioDeviceInfo>(devices));
        if (!listed) {
            return Result<void>::Failure(listed.Error());
        }

        if (static_cast<uint32>(index) >= listed.Value() ||
            static_cast<usize>(index) >= ConsoleDeviceListLimit) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        target = devices[index].id;
    }

    if (auto swapped = audio->SwapDevice(target); !swapped) {
        return swapped;
    }

    StringBuilder<> text(context.GetAllocator());
    (void)text.TryAppendFormat("Swapping audio output device to {}\n",
                               index < 0 ? StringView("the default device") : StringView("device"));
    return Report(context, text);
}

} // namespace

namespace engine_audio_detail {

constinit cvar::ConsoleCommand AudioStatsCommand =
    cvar::Command<&RunStats>("audio.stats").Help("Print audio control, mixer and output counters");
constinit cvar::ConsoleCommand AudioPlaybacksCommand =
    cvar::Command<&RunPlaybacks>("audio.playbacks").Help("Print the live playback table");
constinit cvar::ConsoleCommand AudioPlaybackCommand =
    cvar::Command<&RunPlayback>("audio.playback").Help("Print one playback slot: audio.playback 3");
constinit cvar::ConsoleCommand AudioBusesCommand =
    cvar::Command<&RunBuses>("audio.buses").Help("Print bus peak and RMS meters (dBFS)");
constinit cvar::ConsoleCommand AudioCaptureCommand =
    cvar::Command<&RunCapture>("audio.capture")
        .Help("Capture the final output to a float WAV file: audio.capture 5 out.wav")
        .Cheat();
constinit cvar::ConsoleCommand AudioStopCaptureCommand =
    cvar::Command<&RunStopCapture>("audio.stopcapture")
        .Help("Stop the running output capture early and write what was captured");

constinit cvar::ConsoleCommand AudioModulationCommand =
    cvar::Command<&RunModulation>("audio.modulation")
        .Help("Print modulators (control buses, generators, patches) with values and active "
              "control mixes");

constinit cvar::ConsoleCommand AudioSignalBusesCommand =
    cvar::Command<&RunSignalBuses>("audio.signalbuses")
        .Help("Print signal bus counts and the manually started signal buses");

constinit cvar::ConsoleCommand AudioGraphsCommand =
    cvar::Command<&RunGraphs>("audio.graphs")
        .Help("Print sound graph statistics and each graph playback with its node and input "
              "counts");

constinit cvar::ConsoleCommand AudioBeatClocksCommand =
    cvar::Command<&RunBeatClocks>("audio.beatclocks")
        .Help("Print beat clocks: tempo, time signature, transport and pending commands");

constinit cvar::ConsoleCommand AudioDevicesCommand =
    cvar::Command<&RunDevices>("audio.devices").Help("List the audio output devices");
constinit cvar::ConsoleCommand AudioDeviceCommand =
    cvar::Command<&RunDevice>("audio.device")
        .Help("Swap the audio output device: audio.device 2, or -1 for the default device");

Span<cvar::ConsoleCommand* const> AudioDiagnosticCommands() noexcept {
    static cvar::ConsoleCommand* const Commands[] = {
        &AudioStatsCommand,      &AudioPlaybacksCommand,   &AudioPlaybackCommand,
        &AudioBusesCommand,      &AudioCaptureCommand,     &AudioStopCaptureCommand,
        &AudioDevicesCommand,    &AudioDeviceCommand,      &AudioBeatClocksCommand,
        &AudioModulationCommand, &AudioSignalBusesCommand, &AudioGraphsCommand};
    return Span<cvar::ConsoleCommand* const>(Commands, sizeof(Commands) / sizeof(Commands[0]));
}

} // namespace engine_audio_detail

// --- 게임 쪽 ---

Result<void> AudioEngineSubsystem::DescribeStats(StringBuilderBase& out) const noexcept {
    const AudioControlStats& stats = lastControlStats_;
    (void)out.TryAppendFormat(
        "audio voices active={} limit={} stopping={} voiceless={} virtual={} releasing={} "
        "clips={}\n",
        stats.activeVoices, stats.effectiveVoiceLimit, stats.stoppingVoices,
        stats.voicelessPlaybacks, stats.virtualPlaybacks, stats.releasingVoices,
        stats.registeredClips);
    (void)out.TryAppendFormat(
        "audio streams={} wideStreams={} buses={} effects={} draining={} reverbSends={} "
        "reverbWet={} zone={}\n",
        stats.activeStreams, stats.activeWideStreams, stats.liveBuses, stats.liveEffects,
        stats.drainingBuses, stats.reverbSends, stats.reverbWet, stats.reverbZoneId);
    if (stats.convolutionEffects != 0 || stats.convolutionBuildMaxMicroseconds != 0) {
        (void)out.TryAppendFormat(
            "audio convolution effects={} partitions={} impulseBytes={} buildUs={} buildMaxUs={}\n",
            stats.convolutionEffects, stats.convolutionPartitions, stats.convolutionImpulseBytes,
            stats.convolutionBuildMicroseconds, stats.convolutionBuildMaxMicroseconds);
    }

    if (device_ == nullptr) {
        return out.TryAppend("audio device none\n");
    }

    const audio::AudioMixerCounters mixer = device_->Mixer().CountersSnapshot();
    const audio::AudioOutputRingCounters ring = device_->RingCountersSnapshot();
    (void)out.TryAppendFormat(
        "audio mixer clipped={} nonFinite={} starvedFrames={} lateCommands={} activeBuses={}\n",
        mixer.clippedSamples, mixer.nonFiniteSamples, mixer.streamStarvedFrames, mixer.lateCommands,
        mixer.activeBuses);
    const audio::AudioOutputDeviceInfo& device = device_->Info();
    (void)out.TryAppendFormat("audio device {} null={} swaps={} swapFailures={} lastSwap={}\n",
                              StringView(device.backendName != nullptr ? device.backendName : ""),
                              device.usingNull, device.swaps, device.swapFailures,
                              audio::AudioDeviceSwapReasonName(device.lastSwapReason));
    // 렌더 시간·깨움 지연(3.50.10절): 분위수는 칸 위 끝(%), 넘침 칸은 ">200"이다.
    const audio::AudioRenderTiming timing = device_->RenderTimingSnapshot();
    const auto percent = [&out](uint32 value) noexcept {
        (void)(value == audio::TimingOverflowPercent ? out.TryAppend(">200")
                                                     : out.TryAppendFormat("{}", value));
    };
    constexpr uint64 NanosecondsPerMicrosecond = 1000;
    constexpr double TimingQuantile = 0.999;
    (void)out.TryAppendFormat("audio render blocks={} p99.9<=", timing.render.samples);
    percent(audio::PercentileOfPeriod(timing.render, TimingQuantile));
    (void)out.TryAppendFormat("% maxUs={} over50={} over100={} wakes={} wakeP99.9<=",
                              timing.render.maxNanoseconds / NanosecondsPerMicrosecond,
                              timing.render.overHalfPeriod, timing.render.overPeriod,
                              timing.wake.samples);
    percent(audio::PercentileOfPeriod(timing.wake, TimingQuantile));
    (void)out.TryAppendFormat("% wakeMaxUs={}\n",
                              timing.wake.maxNanoseconds / NanosecondsPerMicrosecond);
    (void)out.TryAppendFormat(
        "audio beat clocks={} pending={} pendingPlays={} reschedules={} deferred={} dropped={}\n",
        stats.beatClocks, stats.beatCommandsPending, stats.beatPendingPlays, stats.beatReschedules,
        stats.beatEventsDeferred, stats.beatEventsDropped);
    (void)out.TryAppendFormat("audio modulation modulators={} mixes={} dropped={} nonFinite={}\n",
                              stats.controlModulators, stats.controlMixes, stats.modulationDropped,
                              stats.modulationNonFinite);
    (void)out.TryAppendFormat(
        "audio signalbus buses={} voices={} followers={} dropped={} channelMismatches={}\n",
        stats.signalBuses, stats.signalBusVoices, stats.signalBusFollowers, stats.signalBusDropped,
        stats.signalBusChannelMismatches);
    // 공간화(3.55.5절): plugin 이름(없으면 none)과 계수다.
    const StringView plugin = SpatializerName();
    (void)out.TryAppendFormat(
        "audio spatial plugin={} voices={} ambisonicVoices={} ambisonicBuses={} fallbacks={} "
        "ambisonicsIgnored={} staleParams={}\n",
        plugin.IsEmpty() ? StringView("none") : plugin, stats.spatializerVoices,
        stats.ambisonicVoices, stats.ambisonicBuses, stats.spatializerFallbacks,
        stats.ambisonicsIgnored, stats.spatialParamsStale);
    return out.TryAppendFormat("audio output underrunCallbacks={} underrunFrames={}\n",
                               ring.underrunCallbacks, ring.underrunFrames);
}

Result<void> AudioEngineSubsystem::DescribePlaybacks(StringBuilderBase& out) const noexcept {
    uint32 live = 0;
    for (uint32 slot = 0; slot < playbacks_.Size(); ++slot) {
        const GamePlayback& playback = playbacks_[slot];
        if (!playback.live) {
            continue;
        }

        ++live;
        (void)out.TryAppendFormat("playback {}:{} {} scene={} asset={} revision={}\n", slot,
                                  playback.generation, StatusName(playback.status), playback.scene,
                                  playback.asset, playback.revision);
    }

    return out.TryAppendFormat("{} live playbacks\n", live);
}

Result<void> AudioEngineSubsystem::DescribePlayback(uint32 slot,
                                                    StringBuilderBase& out) const noexcept {
    if (slot >= playbacks_.Size() || !playbacks_[slot].live) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const GamePlayback& playback = playbacks_[slot];
    (void)out.TryAppendFormat("playback {}:{} status={} scene={}:{} asset={} revision={}\n", slot,
                              playback.generation, StatusName(playback.status), playback.scene,
                              playback.sceneEpoch, playback.asset, playback.revision);
    if (!playback.hasEvent) {
        return out.TryAppend("last event none\n");
    }

    return out.TryAppendFormat("last event kind={} reason={} mixFrame={}\n",
                               static_cast<uint32>(playback.lastKind),
                               static_cast<uint32>(playback.lastReason), playback.lastMixFrame);
}

Result<void> AudioEngineSubsystem::DescribeSignalBuses(StringBuilderBase& out) const noexcept {
    const AudioControlStats& stats = lastControlStats_;
    (void)out.TryAppendFormat(
        "signal buses={} voices={} followers={} dropped={} channelMismatches={}\n",
        stats.signalBuses, stats.signalBusVoices, stats.signalBusFollowers, stats.signalBusDropped,
        stats.signalBusChannelMismatches);
    for (const uint64 key : manualSignalBuses_) {
        (void)out.TryAppendFormat("manual {}\n", key);
    }

    return out.TryAppendFormat("{} manual signal buses\n", manualSignalBuses_.Size());
}

Result<void> AudioEngineSubsystem::DescribeGraphs(StringBuilderBase& out) const noexcept {
    const AudioControlStats& stats = lastControlStats_;
    (void)out.TryAppendFormat(
        "graph voices={} instances={} instanceBytes={} blockUs={} blockMaxUs={} budgetStops={} "
        "parameterUnknown={} parameterDropped={} clipUnsupported={} logDropped={} "
        "transmitRejected={} busPatches={} busUnderruns={} busDropped={} busRejected={}\n",
        stats.graphVoices, stats.graphInstances, stats.graphInstanceBytes,
        stats.graphBlockMicroseconds, stats.graphBlockMaxMicroseconds, stats.graphBudgetStops,
        stats.graphParameterUnknown, stats.graphParameterDropped, stats.graphClipUnsupported,
        stats.graphLogDropped, stats.graphTransmitRejected, stats.graphBusPatches,
        stats.graphBusUnderruns, stats.graphBusDropped, stats.graphBusRejected);
    uint32 count = 0;
    for (usize slot = 0; slot < playbacks_.Size(); ++slot) {
        const GamePlayback& playback = playbacks_[slot];
        if (!playback.live || !playback.graph) {
            continue;
        }

        ++count;
        (void)out.TryAppendFormat("playback {}:{} asset={} nodes={} inputs={} channels={}\n", slot,
                                  playback.generation, playback.asset,
                                  playback.graph->Nodes().Size(), playback.graph->Inputs().Size(),
                                  playback.graph->OutputChannels());
    }

    return out.TryAppendFormat("{} graph playbacks\n", count);
}

Result<void> AudioEngineSubsystem::DescribeBuses(StringBuilderBase& out) const noexcept {
    for (const AudioBusMeterSample& meter : busMeters_) {
        const char* name =
            meter.key == 0 ? "Master" : (meter.key == ReverbReturnBusKey ? "ReverbReturn" : "");
        (void)out.TryAppendFormat("bus {} {} peak={} dBFS rms={} dBFS\n", meter.key, name,
                                  MeterDb(meter.peak), MeterDb(meter.rms));
        if (meter.convolution) {
            (void)out.TryAppendFormat("  convolution partitions={} latency={} output={}\n",
                                      meter.convolutionPartitions, meter.convolutionLatency,
                                      ConvolutionOutputName(meter.convolutionOutput));
        }
    }

    return out.TryAppendFormat("{} buses\n", busMeters_.Size());
}

Result<void> AudioEngineSubsystem::StartOutputCapture(float seconds, StringView path) noexcept {
    if (!math::IsFinite(seconds) || seconds <= 0.0f || seconds > MaxCaptureSeconds ||
        path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (device_ == nullptr || control_ == nullptr || current_ == nullptr || drained_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (capture_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const uint32 channels = device_->Mixer().OutputChannelCount();
    const uint32 rate = device_->Mixer().Config().sampleRate;
    const usize frames = static_cast<usize>(math::Ceil(static_cast<double>(seconds) * rate));
    // byte 상한(3.49.4절 — WAV 크기 칸과 메모리 보호)이다.
    if (static_cast<uint64>(frames) * channels * sizeof(float) > MaxCaptureBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // TryResize가 0으로 채워 RT의 첫 쓰기에 page fault가 나지 않는다(pre-touch).
    auto made = SharedPtr<AudioCaptureBuffer>::TryMake(allocator_, allocator_);
    if (!made || !made.Value()->samples.TryResize(frames * channels) ||
        !capturePath_.TryAssign(path)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ControlCommand command;
    command.type = ControlCommandType::StartCapture;
    command.capture = made.Value();
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    capture_ = made.Value();
    captureChannels_ = channels;
    captureRate_ = rate;
    return Result<void>::Success();
}

bool AudioEngineSubsystem::IsOutputCaptureActive() const noexcept {
    return static_cast<bool>(capture_);
}

Result<void> AudioEngineSubsystem::StopOutputCapture() noexcept {
    if (!capture_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (captureStopRequested_) {
        return Result<void>::Success();
    }

    if (current_ == nullptr || drained_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ControlCommand command;
    command.type = ControlCommandType::StopCapture;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    captureStopRequested_ = true;
    return Result<void>::Success();
}

void AudioEngineSubsystem::DiscardOutputCapture() noexcept {
    if (!capture_) {
        return;
    }

    Log::Warning(LogAudioDiagnostics,
                 "Audio output capture to {Path} was discarded because the device stopped",
                 capturePath_.View());
    capture_ = SharedPtr<AudioCaptureBuffer>{};
    captureStopRequested_ = false;
}

void AudioEngineSubsystem::CollectDiagnostics(const ControlBatch& batch) noexcept {
    // 버스 meter는 마지막 묶음 것을 둔다(3.49.3절).
    busMeters_.Clear();
    for (const AudioBusMeterSample& meter : batch.busMeters) {
        (void)busMeters_.TryPushBack(meter);
    }

    if (!capture_ || !(batch.captureCompleted || batch.captureRejected)) {
        return;
    }

    // 7.1은 표준 WAV 순서로 바꿔 쓴다(3.50.2절 — 버퍼는 이제 게임 쪽 것이다).
    if (!batch.captureRejected && captureChannels_ == Capture71Channels) {
        ReorderCapture71(
            Span<float>(capture_->samples.Data(), CapturedSamples(batch.captureSamples).Size()));
    }

    if (batch.captureRejected) {
        Log::Warning(LogAudioDiagnostics, "Audio output capture could not start ({Error})",
                     ErrorCodeName(batch.captureError));
    } else if (auto written =
                   WriteWavFloat(capturePath_.CStr(), CapturedSamples(batch.captureSamples),
                                 captureChannels_, captureRate_);
               written) {
        Log::Info(LogAudioDiagnostics, "Audio output capture written to {Path} ({Samples} samples)",
                  capturePath_.View(), CapturedSamples(batch.captureSamples).Size());
    } else {
        Log::Error(LogAudioDiagnostics,
                   "Audio output capture could not be written to {Path} ({Error})",
                   capturePath_.View(), ErrorCodeName(written.Error()));
    }

    capture_ = SharedPtr<AudioCaptureBuffer>{};
    captureStopRequested_ = false;
}

Span<const float> AudioEngineSubsystem::CapturedSamples(usize count) const noexcept {
    // 쓴 표본은 블록 단위라 채널의 배수다. 버퍼 크기와 frame 경계로 한 번 더 자른다.
    usize samples = count < capture_->samples.Size() ? count : capture_->samples.Size();
    samples -= captureChannels_ != 0 ? samples % captureChannels_ : 0;
    return Span<const float>(capture_->samples.Data(), samples);
}

// --- 제어 쪽 ---

void AudioDeviceContext::ApplyStartCapture(const ControlCommand& command,
                                           ControlBatch& batch) noexcept {
    if (captureBuffer_ || !command.capture) {
        batch.captureRejected = true;
        batch.captureError = ErrorCode::Busy;
        return;
    }

    Array<float>& samples = command.capture->samples;
    if (auto started = mixer_.StartCapture(samples.Data(), samples.Size()); !started) {
        batch.captureRejected = true;
        batch.captureError = started.Error();
        return;
    }

    captureBuffer_ = command.capture;
}

void AudioDeviceContext::ApplyStopCapture() noexcept {
    // 시작이 거부됐거나 이미 다 찬 캡처는 결과가 따로 간다(중단할 것이 없다).
    if (!captureBuffer_ || captureStopping_) {
        return;
    }

    if (auto stopped = mixer_.StopCapture(); stopped) {
        captureStopping_ = true;
        captureStopSamples_ = stopped.Value();
    }
}

void AudioDeviceContext::DescribeConvolutionOf(const BusEffectState& state,
                                               AudioBusMeterSample& sample) noexcept {
    for (uint32 chain = 0; chain < state.chainCount; ++chain) {
        const BusEffectChainState& effects = state.chains[chain];
        for (uint32 index = 0; index < effects.count; ++index) {
            const BusEffectSlot& slot = effects.slots[index];
            if (slot.kind == audio::AudioEffectKind::Convolution) {
                sample.convolution = true;
                sample.convolutionPartitions = slot.convolutionPartitions;
                sample.convolutionLatency = slot.convolutionLatency;
                sample.convolutionOutput = static_cast<uint8>(slot.convolutionOutput);
                return;
            }
        }
    }
}

void AudioDeviceContext::FillDiagnostics(ControlBatch& batch) noexcept {
    // 버스 meter(켰을 때만 — Master 먼저, 키 0, 그 뒤 plan에 든 버스). 읽은 뒤 누적을 새로
    // 시작한다.
    batch.busMeters.Clear();
    if (batch.busMetering) {
        const audio::AudioBusMeter master = mixer_.BusMeter(audio::AudioMixer::MasterBus());
        AudioBusMeterSample masterSample{0, master.peak, master.rms};
        DescribeConvolutionOf(masterEffects_, masterSample);
        (void)batch.busMeters.TryPushBack(masterSample);
        for (const BusEntry& entry : busEntries_) {
            if (entry.key == 0 || !entry.inPlan) {
                continue;
            }

            const audio::AudioBusMeter meter = mixer_.BusMeter(entry.handle);
            AudioBusMeterSample sample{entry.key, meter.peak, meter.rms};
            DescribeConvolutionOf(entry.effects, sample);
            (void)batch.busMeters.TryPushBack(sample);
        }

        mixer_.ResetBusMeters();
    }

    // 다 찬 캡처, RT가 중단을 채택한 캡처를 돌려준다(RT는 그 뒤 버퍼를 보지 않는다).
    if (!captureBuffer_) {
        return;
    }

    if (captureStopping_) {
        if (mixer_.IsCaptureReleased()) {
            batch.captureCompleted = true;
            batch.captureSamples = captureStopSamples_;
            captureBuffer_ = SharedPtr<AudioCaptureBuffer>{};
            captureStopping_ = false;
            captureStopSamples_ = 0;
        }
    } else if (mixer_.CaptureSamplesWritten() >= captureBuffer_->samples.Size()) {
        batch.captureCompleted = true;
        batch.captureSamples = captureBuffer_->samples.Size();
        captureBuffer_ = SharedPtr<AudioCaptureBuffer>{};
    }
}

// --- 장치 교체(3.50.8절 AU9b) ---

Result<void> AudioEngineSubsystem::SwapDevice(const audio::AudioDeviceId& device) noexcept {
    if (device_ == nullptr || drained_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return device_->RequestSwap(device, audio::AudioDeviceSwapReason::Requested);
}

Result<uint32>
AudioEngineSubsystem::EnumerateOutputDevices(Span<audio::AudioDeviceInfo> out) noexcept {
    if (device_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    return device_->EnumerateDevices(out);
}

const audio::AudioOutputDeviceInfo* AudioEngineSubsystem::OutputDeviceInfo() const noexcept {
    return device_ != nullptr ? &device_->Info() : nullptr;
}

void AudioEngineSubsystem::UpdateDeviceSwap(Engine& engine) noexcept {
    if (device_ == nullptr || drained_ || !device_->HasBackend()) {
        return;
    }

    // 끝난 교체를 거둔다(장치 정보 갱신 — 로그는 장치가 남겼다). Null 재시도가 실패하면 간격을
    // 두 배로(상한 1분), 실 장치로 돌아가면 처음 간격으로 되돌린다(장치 없는 기계에서 열기를
    // 되풀이하는 비용 — 3.50.8절).
    constexpr uint32 MaxDeviceRetryMs = 60000;
    const audio::AudioDeviceSwapStatus finished = device_->PollSwap();
    if (finished == audio::AudioDeviceSwapStatus::FellBackToNull &&
        device_->Info().lastSwapReason == audio::AudioDeviceSwapReason::Retry) {
        deviceRetryMs_ =
            deviceRetryMs_ * 2 < MaxDeviceRetryMs ? deviceRetryMs_ * 2 : MaxDeviceRetryMs;
    } else if (finished == audio::AudioDeviceSwapStatus::Succeeded) {
        deviceRetryMs_ = 0;
    }

    if (finished != audio::AudioDeviceSwapStatus::Idle || device_->IsSwapping()) {
        return;
    }

    const uint64 now = platform::MonotonicNanoseconds();
    int32 stallMs = 5000;
    int32 retryMs = 2000;
    if (engine.Settings() != nullptr) {
        stallMs = engine_audio_detail::DeviceStallMsVar.Get();
        retryMs = engine_audio_detail::DeviceRetryMsVar.Get();
    }

    constexpr uint64 NanosecondsPerMillisecondSwap = 1000000;
    audio::AudioDeviceSwapReason reason = audio::AudioDeviceSwapReason::None;
    if (device_->Info().usingNull) {
        // Null로 열렸거나 간 뒤에는 간격마다 실 장치를 다시 열어 본다(장치가 다시 생겼는지).
        if (deviceRetryNanoseconds_ == 0) {
            deviceRetryNanoseconds_ = now;
        }

        if (deviceRetryMs_ == 0) {
            deviceRetryMs_ = static_cast<uint32>(retryMs);
        }

        if (now - deviceRetryNanoseconds_ >=
            static_cast<uint64>(deviceRetryMs_) * NanosecondsPerMillisecondSwap) {
            deviceRetryNanoseconds_ = now;
            reason = audio::AudioDeviceSwapReason::Retry;
        }
    } else {
        deviceRetryNanoseconds_ = 0;
        const uint32 events = device_->PollDeviceEvents();
        if ((events & audio::AudioDeviceEventLost) != 0) {
            reason = audio::AudioDeviceSwapReason::DeviceLost;
        } else if ((events & audio::AudioDeviceEventDefaultChanged) != 0) {
            reason = audio::AudioDeviceSwapReason::DefaultChanged;
        } else if ((events & audio::AudioDeviceEventRerouted) != 0) {
            reason = audio::AudioDeviceSwapReason::Rerouted;
        } else if (device_->CheckStall(now, static_cast<uint64>(stallMs) *
                                                NanosecondsPerMillisecondSwap)) {
            reason = audio::AudioDeviceSwapReason::Stalled;
            Log::Warning(LogAudioDiagnostics,
                         "Audio output callbacks stopped for {Ms} ms; swapping the device",
                         stallMs);
        }
    }

    if (reason == audio::AudioDeviceSwapReason::None) {
        return;
    }

    // 잃은 특정 장치·기본 변경·멈춤·재시도는 기본 장치로 간다(UE와 같다 — 3.50.8절 정책).
    if (auto requested = device_->RequestSwap(audio::AudioDeviceId{}, reason); !requested) {
        Log::Warning(LogAudioDiagnostics, "Audio output swap ({Reason}) could not start ({Error})",
                     audio::AudioDeviceSwapReasonName(reason), ErrorCodeName(requested.Error()));
    }
}

} // namespace rocks
