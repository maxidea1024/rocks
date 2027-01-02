#include "AudioBeatState.h"
#include "AudioModulationState.h"
#include "AudioChunkCache.h"
#include "AudioDeviceContext.h"
#include "AudioEngineSettingsInternal.h"
#include "GraphParameterValues.h"
#include "AudioTrace.h"
#include "ControlBatch.h"
#include "PlaybackStart.h"
#include "StreamedBulkPayload.h"
#include "ValueRange.h"

#include <AssetRuntime/AssetManager.h>
#include <AudioAssets/WaveTableBank.h>
#include <Config/ConfigContext.h>
#include <Object/ObjectAccessContext.h>
#include <AssetRuntime/Package.h>
#include <AudioAssets/AudioObjectKey.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <ModuleLoader/HostServices.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <Task/DedicatedLane.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AudioEngineSubsystem)
ROCKS_DEFINE_HOST_SERVICE(rocks::AudioEngineHostOptions)

namespace rocks {

namespace {

// 게임 ↔ 제어 순환 묶음 수다(3.35.5절). 하나는 게임이 채우고, 나머지가 제어 쪽·반환 큐에 있다.
constexpr usize ControlBatchCount = 3;
// 반환 큐 용량이다(2의 거듭제곱, 묶음 수보다 커야 Push가 실패하지 않는다).
constexpr usize ReturnQueueCapacity = 4;
static_assert(ReturnQueueCapacity > ControlBatchCount);

// 명령 링 포화는 구조상 생기지 않는다: Play 하나가 명령 하나이고 voice 상한까지만 살아 있으며, 그
// 밖에는 묶음마다 마스터 gain 하나뿐이다. Deferred는 방어 경로다(3.35.6절).
static_assert(MaxActiveVoicesSetting < audio::AudioRtCommandCapacity);

// 묶음 하나에 올 수 있는 결과 수의 상한이다. 재생 하나는 셋 이하다(Started, FadedIn과, Ended나
// 가상 전환 하나).
constexpr usize EventsPerBatch = 3 * MaxPlaybacks;
// 묶음마다 미리 잡는 차폐 요청 칸이다(넘치면 제어 쪽이 다음 묶음에 다시 낸다).
constexpr usize OcclusionRequestsPerBatch = 256;
// 전달 목록 상한이다: 한 프레임에 돌아올 수 있는 묶음의 결과 전체 + Ignored 끝.
constexpr usize DeliveringCapacity = (ControlBatchCount - 1) * EventsPerBatch + MaxPlaybacks;

// 종료 꼬리 대기의 상한(ms)과 확인 간격(ms)이다(3.35.9절 — 꼬리 click 방지일 뿐 수명 장벽이
// 아니다).
constexpr uint64 ShutdownDrainTimeoutMs = 500;
constexpr uint32 ShutdownDrainPollMs = 1;
constexpr uint64 NanosecondsPerMillisecond = 1000 * 1000;
// 로딩 동작(Retain·Prime)이 다루는 청크다(3.46.5절 — 청크 0 다음, UE 청크 1).
constexpr uint32 LoadingBehaviorChunk = 1;

// 믹서 블록 크기 허용값이다(3.22.2절).
constexpr uint32 AllowedBlockFrames[] = {64, 128, 256, 512, 1024};

uint32 NearestBlockFrames(int32 requested) noexcept {
    uint32 best = AllowedBlockFrames[0];
    uint32 bestDistance = NumericLimits<uint32>::Max();
    for (const uint32 allowed : AllowedBlockFrames) {
        const int64 delta = static_cast<int64>(requested) - static_cast<int64>(allowed);
        const uint32 distance = static_cast<uint32>(delta < 0 ? -delta : delta);
        if (distance < bestDistance) {
            best = allowed;
            bestDistance = distance;
        }
    }

    return best;
}

} // namespace

struct AudioEngineSubsystem::Control {
    explicit Control(Allocator& allocator) noexcept
        : lane(allocator),
          batches{ControlBatch(allocator), ControlBatch(allocator), ControlBatch(allocator)} {
    }

    DedicatedLane lane;
    ControlBatch batches[ControlBatchCount];
    bool laneStarted = false;
};

AudioEngineSubsystem::AudioEngineSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), preparedAssets_(allocator), graphWatches_(allocator),
      playbacks_(allocator), freeSlots_(allocator), ignored_(allocator), delivering_(allocator),
      scenes_(allocator), sceneEpochs_(allocator), emitters_(allocator), readyTickets_(allocator),
      freeReadyTickets_(allocator), busModifiers_(allocator), manualSignalBuses_(allocator),
      reverbZones_(allocator), busMeters_(allocator), signalBusMeters_(allocator),
      playbackSnapshots_(allocator), listenerSnapshots_(allocator), controlMixSnapshots_(allocator),
      playbackEnds_(allocator), capturePath_(allocator), activeReverbs_(allocator),
      deferredOcclusionAnswers_(allocator), freeEmitters_(allocator),
      pendingSceneRemovals_(allocator), freeBatches_(allocator), captures_(allocator) {
}

AudioEngineSubsystem::~AudioEngineSubsystem() {
    // Engine은 늘 Deinitialize를 부른다. 초기화 도중 실패도 Initialize가 스스로 되돌린다.
    Drain();
}

Result<void> AudioEngineSubsystem::Initialize(Engine& engine) noexcept {
    options_ = AudioEngineHostOptions{};
    hasSettings_ = engine.Settings() != nullptr;
    RefreshSubtitlesEnabled();
    decoders_ = audio::AudioDecoderTable{};
    if (auto builtIn = audio::RegisterBuiltInAudioDecoders(decoders_); !builtIn) {
        return builtIn;
    }

    if (ModuleLoader* modules = engine.Modules()) {
        if (const auto* hostOptions = modules->Services().Find<AudioEngineHostOptions>()) {
            options_ = *hostOptions;
        }

        if (const auto* registry = modules->Services().Find<audio::AudioDecoderRegistry>()) {
            registry->Fill(decoders_);
        }
    }

    // 마이크 입력 registry(3.57.45.6절): 시험 호스트 옵션이 먼저다.
    captureRegistry_ = options_.captureRegistry;
    if (captureRegistry_ == nullptr && engine.Modules() != nullptr) {
        captureRegistry_ = engine.Modules()->Services().Find<audio::AudioCaptureBackendRegistry>();
    }

    focus_ = options_.focus;
    if (!focus_ && options_.useBackend && engine.Modules() != nullptr) {
        if (const auto* registry =
                engine.Modules()->Services().Find<audio::AudioOutputBackendRegistry>()) {
            focus_ = registry->Focus();
        }
    }

    traits_ = options_.traits.HasValue() ? options_.traits.Value() : CurrentAudioRunTraits();
    if (!playbacks_.TryResize(MaxPlaybacks) || !freeSlots_.TryReserve(MaxPlaybacks) ||
        !ignored_.TryReserve(MaxPlaybacks) || !delivering_.TryReserve(DeliveringCapacity) ||
        !freeBatches_.TryReserve(ControlBatchCount) || !scenes_.TryResize(MaxAudioScenes) ||
        !deferredOcclusionAnswers_.TryReserve(OcclusionRequestsPerBatch * ControlBatchCount) ||
        !sceneEpochs_.TryResize(MaxAudioScenes) || !emitters_.TryResize(MaxAudioEmitters) ||
        !freeEmitters_.TryReserve(MaxAudioEmitters) ||
        !pendingSceneRemovals_.TryReserve(MaxAudioScenes) ||
        !readyTickets_.TryResize(MaxReadyTickets) ||
        !freeReadyTickets_.TryReserve(MaxReadyTickets)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& epoch : sceneEpochs_) {
        epoch = 0;
    }

    // 엔진 scene은 종료까지 산다(엔진 소유 재생).
    scenes_[EngineSceneIndex].epoch = EngineSceneEpoch;
    sceneEpochs_[EngineSceneIndex] = EngineSceneEpoch;
    for (uint32 slot = MaxAudioEmitters; slot > 0; --slot) {
        (void)freeEmitters_.TryPushBack(slot - 1);
    }

    // 낮은 슬롯부터 쓴다(시험 재현성).
    for (uint32 slot = MaxPlaybacks; slot > 0; --slot) {
        (void)freeSlots_.TryPushBack(slot - 1);
    }

    for (uint32 slot = MaxReadyTickets; slot > 0; --slot) {
        (void)freeReadyTickets_.TryPushBack(slot - 1);
    }

    drained_ = false;
    // 앞 실행의 테이블은 새 제어 쪽과 맞지 않는다.
    modulation_.Reset();
    if (traits_.audioOutput) {
        if (auto opened = OpenDevice(engine); !opened) {
            Drain();
            return opened;
        }

        if (auto started = StartControl(); !started) {
            Drain();
            return started;
        }
    } else {
        Log::Info(LogEngineAudio, "Audio output is disabled for this run; play requests are "
                                  "ignored");
    }

    // 진단 명령(3.49.5절)을 이 서브시스템에 묶는다(설정 문맥이 있을 때만).
    if (config::ConfigContext* settings = engine.Settings()) {
        boundSettings_ = settings;
        BindConsoleCommands();
    }

    assets_ = engine.GetSubsystem<EngineAssetsSubsystem>();
    accepting_ = true;
    return Result<void>::Success();
}

void AudioEngineSubsystem::BindConsoleCommands() noexcept {
    if (boundSettings_ == nullptr) {
        return;
    }

    for (const cvar::ConsoleCommand* command : engine_audio_detail::AudioDiagnosticCommands()) {
        if (auto bound = boundSettings_->BindCommand(*command, *this); !bound) {
            Log::Warning(LogEngineAudio, "Audio console command could not be bound ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }
}

void AudioEngineSubsystem::SetSoundPathResolver(SoundPathResolver resolver) noexcept {
    soundPathResolver_ = Move(resolver);
}

UniquePtr<audio::AudioOutputBackend> AudioEngineSubsystem::CreateBackend(Engine& engine) noexcept {
    UniquePtr<audio::AudioOutputBackend> backend;
    if (options_.useBackend && options_.backendFactory != nullptr) {
        auto made = options_.backendFactory(allocator_);
        if (made) {
            backend = Move(made.Value());
        }
    } else if (options_.useBackend && engine.Modules() != nullptr) {
        const auto* registry =
            engine.Modules()->Services().Find<audio::AudioOutputBackendRegistry>();
        if (registry != nullptr && registry->Factory() != nullptr) {
            auto made = registry->Factory()(allocator_);
            if (made) {
                backend = Move(made.Value());
            } else {
                Log::Warning(LogEngineAudio,
                             "Audio backend creation failed ({Error}); using Null "
                             "output",
                             ErrorCodeName(made.Error()));
            }
        }
    }

    return backend;
}

Result<void> AudioEngineSubsystem::CreateSpatializer(Engine& engine) noexcept {
    spatializer_.Reset();
    spatializerName_[0] = '\0';
    if (engine.Settings() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const StringView name = engine_audio_detail::SpatializationPluginVar.Get();
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (name.ByteCount() > MaxSpatializerNameBytes) {
        Log::Warning(LogEngineAudio,
                     "audio.spatialization.plugin name is longer than {Limit} bytes; opening "
                     "without a spatialization plugin",
                     MaxSpatializerNameBytes);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const audio::AudioSpatializerRegistry* registry =
        engine.Modules() != nullptr
            ? engine.Modules()->Services().Find<audio::AudioSpatializerRegistry>()
            : nullptr;
    const audio::AudioSpatializerFactory factory =
        registry != nullptr ? registry->Find(name) : nullptr;
    if (factory == nullptr) {
        Log::Warning(LogEngineAudio,
                     "Spatialization plugin {Name} is not registered; opening without a "
                     "spatialization plugin",
                     name);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto made = factory(allocator_);
    if (!made || !made.Value()) {
        Log::Warning(LogEngineAudio,
                     "Spatialization plugin {Name} creation failed ({Error}); opening without a "
                     "spatialization plugin",
                     name, ErrorCodeName(made ? ErrorCode::InvalidArgument : made.Error()));
        return Result<void>::Failure(made ? ErrorCode::InvalidArgument : made.Error());
    }

    spatializer_ = Move(made.Value());
    for (usize index = 0; index < name.ByteCount(); ++index) {
        spatializerName_[index] = name.Data()[index];
    }

    spatializerName_[name.ByteCount()] = '\0';
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::OpenDevice(Engine& engine) noexcept {
    using namespace engine_audio_detail;
    int32 blockSetting = int32{audio::DefaultMixBlockFrames};
    int32 bufferSetting = 0;
    int32 rateSetting = 0;
    int32 voicesSetting = int32{DefaultMaxActiveVoices};
    int32 busesSetting = int32{audio::DefaultMaxBuses};
    int32 effectsSetting = int32{audio::DefaultMaxEffects};
    int32 voiceEffectsSetting = int32{audio::DefaultMaxVoiceEffects};
    int32 tailSetting = DefaultVoiceMaxTailMs;
    int32 reverbQuadSetting = static_cast<int32>(audio::ReverbQuadBehavior::QuadMatched);
    int32 channelsSetting = 0;
    if (engine.Settings() != nullptr) {
        channelsSetting = OutputChannelsVar.Get();
        effectsSetting = MixerMaxEffectsVar.Get();
        voiceEffectsSetting = MixerMaxVoiceEffectsVar.Get();
        tailSetting = VoiceMaxTailMsVar.Get();
        reverbQuadSetting = ReverbQuadVar.Get();
        blockSetting = MixerBlockFramesVar.Get();
        bufferSetting = MixerBufferCountVar.Get();
        rateSetting = MixerSampleRateVar.Get();
        voicesSetting = MaxVoicesVar.Get();
        busesSetting = MixerMaxBusesVar.Get();
    }

    const uint32 blockFrames = NearestBlockFrames(blockSetting);
    if (static_cast<int32>(blockFrames) != blockSetting) {
        Log::Warning(LogEngineAudio,
                     "audio.mixer.blockframes {Requested} is not 64, 128, 256, 512 or 1024; using "
                     "{Used}",
                     blockSetting, blockFrames);
    }

    uint32 sampleRate = static_cast<uint32>(rateSetting < 0 ? 0 : rateSetting);
    if (sampleRate != 0 &&
        (sampleRate < MinMixerSampleRateSetting || sampleRate > MaxMixerSampleRateSetting)) {
        Log::Warning(LogEngineAudio,
                     "audio.mixer.samplerate {Requested} is outside 8000-192000; using the device "
                     "default",
                     sampleRate);
        sampleRate = 0;
    }

    const uint32 maxVoices = static_cast<uint32>(voicesSetting < 1 ? 1 : voicesSetting);
    maxVoices_ = maxVoices;
    audio::AudioMixerConfig mixerConfig;
    mixerConfig.sampleRate = sampleRate != 0 ? sampleRate : audio::DefaultMixSampleRate;
    mixerConfig.blockFrames = blockFrames;
    mixerConfig.maxVoices = maxVoices * MixerVoiceHeadroomFactor;
    // 버스 칸(Master 포함 — 3.45.3절)이다. CVar 범위가 [1, MaxMixerBuses]다.
    mixerConfig.maxBuses = static_cast<uint32>(busesSetting < 1 ? 1 : busesSetting);
    // 버스 효과 칸이다(3.47.6절 — CVar 범위가 [1, MaxMixerEffects − 1]). 버스·효과 칸은 엔진 리버브
    // 버스 몫으로 하나씩 더 잡는다(3.48.3절).
    mixerConfig.maxEffects = static_cast<uint32>(effectsSetting < 1 ? 1 : effectsSetting) + 1;
    mixerConfig.maxBuses += 1;
    // 소리마다 거는 효과의 칸과 꼬리 상한이다(3.72.2절). 장치가 rate를 정하면 길이를 그 rate로
    // 옮긴다.
    mixerConfig.maxVoiceEffects = static_cast<uint32>(voiceEffectsSetting);
    mixerConfig.maxTailFrames = static_cast<uint32>(
        static_cast<uint64>(tailSetting) * mixerConfig.sampleRate / TailMillisecondsPerSecond);
    reverbQuad_ = static_cast<audio::ReverbQuadBehavior>(reverbQuadSetting);
    // 출력 채널(3.50.3절): 0이면 장치 기본 채널·위치로 장치가 레이아웃을 고르고(Null이면 Stereo),
    // 1·2·4·6·8이면 그 레이아웃으로 강제한다.
    audio::ChannelLayout forcedLayout = audio::ChannelLayout::Stereo;
    bool deviceChannels = channelsSetting == 0;
    if (!deviceChannels &&
        !audio::ClipLayoutForChannels(static_cast<uint32>(channelsSetting), forcedLayout)) {
        Log::Warning(LogEngineAudio,
                     "audio.output.channels {Requested} is not 0, 1, 2, 4, 6 or 8; using the "
                     "device default",
                     channelsSetting);
        deviceChannels = true;
    }

    mixerConfig.layout = deviceChannels ? audio::ChannelLayout::Stereo : forcedLayout;

    // 스트림 디코드 서비스(3.40.2절): 제어가 Inline이면 서비스도 Inline이다(제어 묶음이 펌프한다).
    int32 ringSetting = int32{audio::StreamRingMinFrames};
    int32 streamsSetting = 0;
    int32 wideSetting = int32{audio::DefaultWideStreams};
    if (engine.Settings() != nullptr) {
        ringSetting = StreamRingFramesVar.Get();
        streamsSetting = StreamMaxStreamsVar.Get();
        wideSetting = StreamWideStreamsVar.Get();
    }

    audio::AudioStreamServiceConfig streamConfig;
    streamConfig.ringFrames = static_cast<uint32>(ringSetting);
    const uint32 defaultStreams = maxVoices * MixerVoiceHeadroomFactor;
    const uint32 cappedStreams =
        defaultStreams < audio::MaxStreamSlots ? defaultStreams : audio::MaxStreamSlots;
    streamConfig.maxStreams =
        streamsSetting > 0 ? static_cast<uint32>(streamsSetting) : cappedStreams;
    if (options_.streamSlots != 0) {
        streamConfig.maxStreams = options_.streamSlots;
    }

    // 넓은 풀(3.50.7절)은 두 풀의 합이 MaxStreamSlots를 넘지 않게 줄인다.
    streamConfig.wideStreams = static_cast<uint32>(wideSetting < 0 ? 0 : wideSetting);
    if (streamConfig.wideStreams > audio::MaxStreamSlots - streamConfig.maxStreams) {
        Log::Warning(LogEngineAudio,
                     "audio.stream.widestreams {Requested} exceeds the slot limit; using {Used}",
                     streamConfig.wideStreams, audio::MaxStreamSlots - streamConfig.maxStreams);
        streamConfig.wideStreams = audio::MaxStreamSlots - streamConfig.maxStreams;
    }

    streamConfig.mode = options_.controlMode == AudioControlMode::Inline
                            ? audio::AudioStreamServiceMode::Inline
                            : audio::AudioStreamServiceMode::Thread;
    auto streams = audio::AudioStreamService::TryCreate(allocator_, streamConfig);
    if (!streams) {
        Log::Error(LogEngineAudio, "Audio stream service creation failed ({Error})",
                   ErrorCodeName(streams.Error()));
        return Result<void>::Failure(streams.Error());
    }

    streams_ = Move(streams.Value());
    mixerConfig.streamRefillSignal = &streams_->WakeSignal();
    if (auto cache = CreateChunkCache(engine, streamConfig.maxStreams); !cache) {
        return cache;
    }

    // 공간화 plugin(3.55.2절): 이름이 있으면 등록부에서 만든다. 등록부·이름·생성 실패는 Warning 뒤
    // plugin 없이 연다.
    if (auto spatializer = CreateSpatializer(engine); spatializer) {
        mixerConfig.spatializer = spatializer_.Get();
    }

    UniquePtr<audio::AudioOutputBackend> backend = CreateBackend(engine);
    audio::AudioOutputRequest request;
    request.sampleRate = sampleRate;
    request.callbackFrames = blockFrames;
    request.layout = mixerConfig.layout;
    request.deviceChannels = deviceChannels;
    audio::AudioOutputDeviceOptions deviceOptions;
    deviceOptions.nullDeviceChannels = options_.nullDeviceChannels;
    for (uint32 index = 0; index < audio::MaxDeviceChannels; ++index) {
        deviceOptions.nullDevicePositions[index] = options_.nullDevicePositions[index];
    }

    deviceOptions.renderMode = options_.renderMode;
    deviceOptions.nullMode = options_.nullMode;
    deviceOptions.requestedBufferCount = static_cast<uint32>(bufferSetting < 0 ? 0 : bufferSetting);
    if (options_.commandCapacity != 0) {
        deviceOptions.commandCapacity = options_.commandCapacity;
    }
    auto opened = audio::AudioOutputDevice::TryOpen(mixerConfig, Move(backend), request,
                                                    deviceOptions, allocator_);
    if (!opened && spatializer_) {
        // plugin Initialize 실패도 믹서 생성 실패다: backend를 다시 만들어 plugin 없이 한 번 더
        // 연다.
        Log::Warning(LogEngineAudio,
                     "Audio device open with spatialization plugin {Name} failed ({Error}); "
                     "opening without the plugin",
                     StringView(spatializerName_), ErrorCodeName(opened.Error()));
        mixerConfig.spatializer = nullptr;
        spatializer_.Reset();
        opened = audio::AudioOutputDevice::TryOpen(mixerConfig, CreateBackend(engine), request,
                                                   deviceOptions, allocator_);
    }

    if (!opened) {
        Log::Error(LogEngineAudio, "Audio device open failed ({Error})",
                   ErrorCodeName(opened.Error()));
        return Result<void>::Failure(opened.Error());
    }

    device_ = Move(opened.Value());
    if (auto started = streams_->Start(); !started) {
        Log::Error(LogEngineAudio, "Audio decode thread start failed ({Error})",
                   ErrorCodeName(started.Error()));
        return started;
    }

    const audio::AudioOutputDeviceInfo& info = device_->Info();
    Log::Info(LogEngineAudio,
              "Audio device: {Backend}, {Rate} Hz, callback {Callback} frames, block {Block} "
              "frames, {Buffers} buffers, voices {Voices}",
              info.backendName, info.format.sampleRate, info.format.callbackFrames, blockFrames,
              info.bufferCount, maxVoices);
    if (info.usingNull && info.backendError != ErrorCode::None) {
        Log::Warning(
            LogEngineAudio,
            "Audio output device unavailable ({Error}, native {Native}); using Null output",
            ErrorCodeName(info.backendError), info.backendNativeError);
    }

    auto context = UniquePtr<AudioDeviceContext>::TryMake(allocator_, allocator_, *device_,
                                                          streams_.Get(), &decoders_, chunkCache_);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    context_ = Move(context.Value());
    if (auto waves = context_->InitializeGraphWaveWriters(options_.graphCaptureDirectory); !waves) {
        return waves;
    }

    return context_->Initialize(maxVoices, reverbQuad_);
}

Result<void> AudioEngineSubsystem::StartControl() noexcept {
    auto control = UniquePtr<Control>::TryMake(allocator_, allocator_);
    if (!control) {
        return Result<void>::Failure(control.Error());
    }

    control_ = Move(control.Value());
    for (ControlBatch& batch : control_->batches) {
        if (!batch.events.TryReserve(EventsPerBatch) ||
            !batch.beatEvents.TryReserve(MaxBeatEventsPerBatch + MaxBeatCommands * 4) ||
            !batch.beatCommands.TryReserve(MaxBeatCommands) ||
            !batch.modulationCommands.TryReserve(
                engine_audio_detail::MaxModulationCommandsPerBatch) ||
            !batch.modulationValues.TryReserve(engine_audio_detail::MaxControlModulators) ||
            !batch.modulationNames.TryReserve(engine_audio_detail::MaxControlModulators) ||
            !batch.modulationMixEnded.TryReserve(engine_audio_detail::MaxControlMixes +
                                                 engine_audio_detail::MaxGlobalBusValues) ||
            !batch.modulationMixCaptures.TryReserve(engine_audio_detail::MaxMixCaptures) ||
            !batch.busMeters.TryReserve(audio::MaxMixerBuses) ||
            !batch.signalBusMeters.TryReserve(audio::MaxSignalBuses) ||
            !batch.graphWatches.TryReserve(MaxGraphOutputWatches) ||
            !batch.graphReplaced.TryReserve(MaxPlaybacks) ||
            !batch.subtitleStarts.TryReserve(MaxPlaybacks) ||
            !batch.occlusionRequests.TryReserve(OcclusionRequestsPerBatch)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto queue = returned_.Initialize(allocator_, ReturnQueueCapacity); !queue) {
        return queue;
    }

    DedicatedLaneConfig config;
    config.mode = options_.controlMode == AudioControlMode::Inline ? DedicatedLaneMode::Inline
                                                                   : DedicatedLaneMode::Thread;
    config.lane = TaskLane::Audio;
    config.thread.name = "AudioControl";
    if (auto started = control_->lane.Start(config); !started) {
        return started;
    }

    control_->laneStarted = true;
    current_ = &control_->batches[0];
    for (usize index = 1; index < ControlBatchCount; ++index) {
        (void)freeBatches_.TryPushBack(&control_->batches[index]);
    }

    // 제어가 서기 전에 건 기본 base 믹스를 첫 묶음에 싣는다(3.43.5절).
    if (defaultBaseMix_) {
        (void)SetBaseMix(defaultBaseMix_);
    }

    // 리버브 목표·영역 테이블은 상태라 첫 묶음에 늘 싣는다(3.48.3·3.48.5절).
    reverbDirty_ = true;
    zonesFullSync_ = true;

    // 제어가 서기 전에 건 버스 실행 배수도 첫 묶음에 싣는다(3.45.8절 — 버스가 없어도 남는다).
    for (const GameBusModifier& modifier : busModifiers_) {
        if (!current_->busModifiers.TryPushBack(
                BusModifierUpdate{modifier.key, modifier.volume, modifier.wet, modifier.dry})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

void AudioEngineSubsystem::OnFrameBegin(Engine& engine) noexcept {
    delivering_.Clear();
    RefreshSubtitlesEnabled();
    UpdateDeviceSwap(engine);
    UpdateCaptures();
    ResetGraphWatchTriggers();
    if (control_ != nullptr && !drained_) {
        ControlBatch* batch = nullptr;
        while (returned_.TryPop(batch)) {
            // 소리 없이 진행하는 재생의 자막은 같은 묶음의 끝보다 먼저 띄운다(3.59.3절).
            for (const PlaybackHandle handle : batch->subtitleStarts) {
                NotifySubtitlesStarted(handle);
            }

            for (const PlaybackEvent& event : batch->events) {
                // 자리는 묶음의 알림 상한으로 잡아 두었다. 모자라면 끝 알림을 잃는다.
                const bool queued = delivering_.TryPushBack(event).IsOk();
                ROCKS_ASSERT(queued);
                (void)queued;
            }

            for (const OcclusionRequest& request : batch->occlusionRequests) {
                AnswerOcclusion(request);
            }

            CollectBeatEvents(*batch);
            CollectModulation(*batch);
            CollectGraphWatches(*batch);
            for (GraphReplaceRecord& replaced : batch->graphReplaced) {
                if (GamePlayback* playback = FindLive(replaced.handle)) {
                    playback->graphReplacing = false;
                    playback->graphReplaceFailed = replaced.failed;
                    if (replaced.failed) {
                        // 실패했다. 파라미터의 입력 번호도 도는 프로그램에서 찾는다.
                        playback->graph = Move(replaced.kept);
                    }
                }
            }

            lastControlStats_ = batch->stats;
            CollectDiagnostics(*batch);
            CollectInspection(*batch);

            batch->Recycle();
            (void)freeBatches_.TryPushBack(batch);
            ++stats_.returnedBatches;
        }
    }

    // 장치 없는 재생은 다음 프레임에 Ended(Ignored)다. 이번 전달 중 콜백이 더한 것은 다음
    // 프레임이다.
    const usize ignoredCount = ignored_.Size();
    for (usize index = 0; index < ignoredCount; ++index) {
        PlaybackEvent event;
        event.handle = ignored_[index];
        event.kind = PlaybackEventKind::Ended;
        event.reason = PlaybackEndReason::Ignored;
        const bool queued = delivering_.TryPushBack(event).IsOk();
        ROCKS_ASSERT(queued);
        (void)queued;
    }

    if (ignoredCount != 0) {
        (void)ignored_.TryRemoveAt(0, ignoredCount);
    }

    // 지역 목록을 전달한다(콜백이 Play·Stop을 불러도 전달 중인 목록은 흔들리지 않는다).
    for (const PlaybackEvent& event : delivering_) {
        Deliver(event);
    }

    delivering_.Clear();
    // 박자 시계 결과·메트로놈(3.52절)은 재생 결과 다음이다.
    DeliverBeatEvents();
    FinishControlMixProfileSaves(false);
}

void AudioEngineSubsystem::OnFrameEnd(Engine& engine) noexcept {
    // 준비 티켓을 갱신한다(읽기 실패 pin 놓기·기한 판정 — 3.46.11절).
    RefreshReadyTickets();

    if (control_ == nullptr || drained_) {
        return;
    }

    // 박자 재생의 내부 준비 티켓이 실패했으면 확정 전 재생을 Failed로 끝낸다(기다려도 오지 않는
    // 청크로 끝없이 미루지 않게 — 3.52.4절).
    for (uint32 slot = 0; beatTickets_ != 0 && slot < playbacks_.Size(); ++slot) {
        GamePlayback& playback = playbacks_[slot];
        if (!playback.live || !playback.beatTicket.IsValid()) {
            continue;
        }

        const AudioReadyState state = Query(playback.beatTicket);
        if (state != AudioReadyState::Failed && state != AudioReadyState::Unavailable) {
            continue;
        }

        ReleaseReadyTicket(playback.beatTicket);
        playback.beatTicket = AudioReadyTicket{};
        --beatTickets_;
        ControlCommand command;
        command.type = ControlCommandType::Stop;
        command.handle = PlaybackHandle{slot, playback.generation};
        command.beatTicketFailed = true;
        (void)current_->commands.TryPushBack(Move(command));
    }

    UpdateAudioFocus(engine);
    current_->masterGain = MasterGainTarget(engine);
    LogUnfocusedVolume(engine);
    current_->busMetering = IsBusMetering();
    PrepareInspection(*current_);
    // 실효 voice 상한(3.50.9절): 설정 문맥이 없으면 audio.voices.max 그대로다.
    current_->voiceLimit =
        engine.Settings() != nullptr
            ? ComputeEffectiveVoiceLimit(maxVoices_, engine_audio_detail::VoicesCountVar.Get(),
                                         engine_audio_detail::VoicesScaleVar.Get())
            : maxVoices_;
    if (device_ != nullptr) {
        // 렌더 시간의 프레임 사이 구간 최대다(누계 최댓값은 차이로 구할 수 없다 — 3.50.10절).
        const audio::AudioTimingHistogram render = device_->RenderTimingSnapshot().render;
        const uint32 renderMaxPercent =
            audio::IntervalMaxPercent(audio::Subtract(render, lastRenderTiming_));
        lastRenderTiming_ = render;
        UpdateAudioTraceCounters(lastControlStats_, device_->Mixer().CountersSnapshot(),
                                 device_->RingCountersSnapshot(), device_->Info().swaps,
                                 renderMaxPercent);
    }

    // 리버브 입력·영역 테이블(3.48.3·3.48.5절 — 바뀐 묶음과 제어 첫 묶음에 지금 값 전체).
    FillReverbBatch(*current_);

    current_->reverbMultichannel =
        engine.Settings() == nullptr || engine_audio_detail::ReverbMultichannelVar.Get() != 0;
    if (busSettingsDirty_) {
        current_->busSettingsChanged = true;
        current_->masterBus = masterBus_;
        current_->baseDefaultBus = baseDefaultBus_;
        busSettingsDirty_ = false;
    }

    current_->concurrencyMinDistanceDelta =
        engine.Settings() != nullptr ? engine_audio_detail::ConcurrencyMinDistanceDeltaVar.Get()
                                     : 0.0f;
    current_->virtualization = engine.Settings() != nullptr
                                   ? engine_audio_detail::VirtualizationFromSettings()
                                   : VirtualizationSettings{};
    current_->graph =
        engine.Settings() != nullptr ? engine_audio_detail::GraphFromSettings() : GraphSettings{};
    current_->focus = focusSettings_;
    if (engine.Settings() != nullptr) {
        using namespace engine_audio_detail;
        current_->userVolume.values[static_cast<uint32>(SoundUserVolume::Music)] =
            MusicVolumeVar.Get();
        current_->userVolume.values[static_cast<uint32>(SoundUserVolume::Effects)] =
            EffectsVolumeVar.Get();
        current_->userVolume.values[static_cast<uint32>(SoundUserVolume::Dialogue)] =
            DialogueVolumeVar.Get();
        current_->userVolume.values[static_cast<uint32>(SoundUserVolume::Interface)] =
            InterfaceVolumeVar.Get();
    }

    current_->modulation.enabled =
        engine.Settings() == nullptr || engine_audio_detail::ModulationEnabledVar.Get() != 0;
    current_->modulation.forceClamp =
        engine.Settings() != nullptr && engine_audio_detail::ModulationForceClampVar.Get() != 0;
    current_->modulation.includeVolumeInConcurrency =
        engine.Settings() != nullptr
            ? static_cast<uint8>(engine_audio_detail::ConcurrencyIncludeVolumeModulationVar.Get())
            : uint8{0};
    current_->occlusion.disabled = OcclusionDisabled(engine);
    current_->occlusion.muted = traits_.audioMuted;
    occlusionEnabled_ = !current_->occlusion.disabled && !current_->occlusion.muted;
    FlushDeferredOcclusionAnswers();
    current_->occlusion.checkIntervalSeconds =
        engine.Settings() != nullptr ? engine_audio_detail::OcclusionCheckIntervalVar.Get()
                                     : OcclusionSettings{}.checkIntervalSeconds;
    current_->occlusion.filterScale =
        engine.Settings() != nullptr && engine_audio_detail::OcclusionFilterScaleVar.Get() != 0;
    current_->voiceEffects =
        engine.Settings() == nullptr || engine_audio_detail::VoiceEffectsVar.Get() != 0;
    current_->focusInitializeOnFirstUpdate =
        engine.Settings() == nullptr ||
        engine_audio_detail::FocusInitializeOnFirstUpdateVar.Get() != 0;
    SnapshotScenes();
    SubmitCurrent();
}

void AudioEngineSubsystem::BeginShutdown(Engine& engine) noexcept {
    (void)engine;
    accepting_ = false;
}

Result<void> AudioEngineSubsystem::CompleteInFlightWork(Engine& engine) noexcept {
    (void)engine;
    Drain();
    return Result<void>::Success();
}

void AudioEngineSubsystem::Deinitialize(Engine& engine) noexcept {
    (void)engine;
    if (boundSettings_ != nullptr) {
        for (const cvar::ConsoleCommand* command : engine_audio_detail::AudioDiagnosticCommands()) {
            (void)boundSettings_->UnbindCommand(*command, *this);
        }

        boundSettings_ = nullptr;
    }

    assets_ = nullptr;
    preparedAssets_.Clear();
    // 게임이 쥔 stream이 backend 모듈보다 오래 살아도 backend를 부르지 않게 먼저 닫는다.
    ShutdownCaptures();
    captureRegistry_ = nullptr;
    Drain();
    context_.Reset();
    device_.Reset();
    spatializer_.Reset();
    control_.Reset();
    returned_.Shutdown();
    current_ = nullptr;
    freeBatches_.Clear();
}

Result<PlaybackHandle> AudioEngineSubsystem::Play2D(const SoundSourceRef& sound,
                                                    PlayOptions options) noexcept {
    return Accept(sound, options, AudioSceneId{EngineSceneIndex, EngineSceneEpoch}, Placement{});
}

Result<PlaybackHandle> AudioEngineSubsystem::Play2DInScene(AudioSceneId scene,
                                                           const SoundSourceRef& sound,
                                                           PlayOptions options) noexcept {
    return Accept(sound, options, scene, Placement{});
}

Result<PlaybackHandle> AudioEngineSubsystem::PlayAtInScene(AudioSceneId scene,
                                                           const SoundSourceRef& sound,
                                                           const Vec3d& position,
                                                           PlayOptions options) noexcept {
    return PlayAtInScene(scene, sound, position, Quatd::Identity(), Move(options));
}

Result<PlaybackHandle> AudioEngineSubsystem::PlayAtInScene(AudioSceneId scene,
                                                           const SoundSourceRef& sound,
                                                           const Vec3d& position,
                                                           const Quatd& rotation,
                                                           PlayOptions options) noexcept {
    auto normalized = rotation.TryNormalize();
    if (!position.IsFinite() || !normalized) {
        return Result<PlaybackHandle>::Failure(ErrorCode::InvalidArgument);
    }

    Placement placement;
    placement.kind = PlayPlacement::Fixed;
    placement.position = position;
    placement.rotation = normalized.Value();
    return Accept(sound, options, scene, placement);
}

Result<PlaybackHandle> AudioEngineSubsystem::PlayAttachedInScene(AudioSceneId scene,
                                                                 AudioEmitterId emitter,
                                                                 const SoundSourceRef& sound,
                                                                 PlayOptions options) noexcept {
    if (!emitter.IsValid()) {
        return Result<PlaybackHandle>::Failure(ErrorCode::InvalidArgument);
    }

    Placement placement;
    placement.kind = PlayPlacement::Emitter;
    placement.emitter = emitter;
    return Accept(sound, options, scene, placement);
}

AudioSceneId AudioEngineSubsystem::RegisterScene() noexcept {
    if (scenes_.IsEmpty()) {
        return {};
    }

    for (uint32 index = 0; index < MaxAudioScenes; ++index) {
        if (index == EngineSceneIndex || scenes_[index].epoch != 0) {
            continue;
        }

        uint32 epoch = sceneEpochs_[index] + 1;
        if (epoch == 0) {
            epoch = 1;
        }

        sceneEpochs_[index] = epoch;
        GameScene& scene = scenes_[index];
        scene.epoch = epoch;
        scene.listener = AudioListenerPlace{};
        scene.listenerSet = false;
        scene.worldPaused = false;
        scene.codePaused = false;
        scene.sentPaused = false;
        // 제어 쪽에 새 epoch를 알린다(다음 묶음 스냅숏).
        scene.listenerDirty = true;
        return AudioSceneId{index, epoch};
    }

    return {};
}

void AudioEngineSubsystem::UnregisterScene(AudioSceneId scene) noexcept {
    // 그 scene의 영역은 게임 쪽 표에서 뺀다(제어 쪽은 RemoveScene이 뺀다 — 3.48.5절).
    RemoveReverbZonesOf(scene);
    if (!IsLiveScene(scene) || scene.index == EngineSceneIndex) {
        return;
    }

    // 그 scene의 준비 티켓을 해제한다(Query는 Cancelled — 3.46.11절).
    ReleaseReadyTickets(&scene);
    // 그 scene의 박자 시계를 지운다(콜백은 이 자리에서 끊는다 — 3.52.3절).
    RemoveBeatClocksOf(scene);
    // 제어 쪽이 가진 기본값도 놓게 한다.
    reverbDirty_ =
        reverbDirty_ || scenes_[scene.index].defaultReverb || scenes_[scene.index].defaultInterior;
    scenes_[scene.index] = GameScene{};
    // 콜백을 이 자리에서 끊는다. 슬롯은 제어 쪽 Ended(또는 Ignored 끝)가 온 뒤 놓는다.
    for (GamePlayback& playback : playbacks_) {
        if (playback.live && playback.scene == scene.index && playback.sceneEpoch == scene.epoch) {
            playback.onEvent = PlaybackEventCallback{};
            playback.subtitles = SoundSubtitlesRef{};
            playback.subtitlesStarted = false;
            playback.status = PlaybackStatus::Finished;
        }
    }

    if (control_ != nullptr && !drained_) {
        // 명령은 프레임 끝(SnapshotScenes)에 넣는다. 할당이 실패하면 다음 프레임에 다시 보낸다(남은
        // 재생은 Status가 Finished라 게임이 멈출 수 없으므로 해제를 잃으면 안 된다). 칸은 scene
        // 수만큼 미리 잡았다.
        (void)pendingSceneRemovals_.TryPushBack(scene);
    }

    for (uint32 slot = 0; slot < emitters_.Size(); ++slot) {
        const GameEmitter& emitter = emitters_[slot];
        if (emitter.live && emitter.scene == scene.index && emitter.sceneEpoch == scene.epoch) {
            UnregisterEmitter(AudioEmitterId{slot, emitter.generation});
        }
    }
}

void AudioEngineSubsystem::SetSceneListener(AudioSceneId scene, const Vec3d& position,
                                            const Quatd& rotation) noexcept {
    auto normalized = rotation.TryNormalize();
    if (!IsLiveScene(scene) || !position.IsFinite() || !normalized) {
        return;
    }

    GameScene& target = scenes_[scene.index];
    target.listener.position = position;
    target.listener.rotation = normalized.Value();
    target.listenerDirty = true;
    target.listenerSet = true;
}

void AudioEngineSubsystem::SetSceneListenerAttenuation(AudioSceneId scene,
                                                       const Optional<Vec3d>& position) noexcept {
    if (!IsLiveScene(scene) || (position && !position->IsFinite())) {
        return;
    }

    GameScene& target = scenes_[scene.index];
    if (!position && !target.listener.attenuationPosition) {
        return;
    }

    target.listener.attenuationPosition = position;
    target.listenerDirty = true;
}

AudioListenerPlace AudioEngineSubsystem::SceneListener(AudioSceneId scene) const noexcept {
    return IsLiveScene(scene) ? scenes_[scene.index].listener : AudioListenerPlace{};
}

Result<AudioEmitterId> AudioEngineSubsystem::RegisterEmitter(AudioSceneId scene,
                                                             const Vec3d& position,
                                                             const Quatd& rotation) noexcept {
    using Registered = Result<AudioEmitterId>;
    auto normalized = rotation.TryNormalize();
    if (!IsLiveScene(scene) || !position.IsFinite() || !normalized) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    if (freeEmitters_.IsEmpty()) {
        if (!emitterFullWarned_) {
            emitterFullWarned_ = true;
            Log::Warning(LogEngineAudio,
                         "Audio emitter table is full ({Capacity}); new audio components play at a "
                         "fixed location",
                         MaxAudioEmitters);
        }

        return Registered::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 slot = freeEmitters_[freeEmitters_.Size() - 1];
    (void)freeEmitters_.TryPopBack();
    GameEmitter& emitter = emitters_[slot];
    emitter.live = true;
    emitter.scene = scene.index;
    emitter.sceneEpoch = scene.epoch;
    emitter.position = position;
    emitter.rotation = normalized.Value();
    emitter.updateBatch = 0;
    PushEmitterUpdate(slot);
    return Registered::Success(AudioEmitterId{slot, emitter.generation});
}

void AudioEngineSubsystem::UpdateEmitter(AudioEmitterId id, const Vec3d& position,
                                         const Quatd& rotation) noexcept {
    auto normalized = rotation.TryNormalize();
    if (id.slot >= emitters_.Size() || !position.IsFinite() || !normalized) {
        return;
    }

    GameEmitter& emitter = emitters_[id.slot];
    if (!emitter.live || emitter.generation != id.generation) {
        return;
    }

    emitter.position = position;
    emitter.rotation = normalized.Value();
    PushEmitterUpdate(id.slot);
}

Result<void> AudioEngineSubsystem::SetScenePaused(AudioSceneId scene, bool paused) noexcept {
    if (!IsLiveScene(scene) || scene.index == EngineSceneIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scenes_[scene.index].codePaused = paused;
    return Result<void>::Success();
}

void AudioEngineSubsystem::SetSceneWorldPaused(AudioSceneId scene, bool paused) noexcept {
    if (IsLiveScene(scene) && scene.index != EngineSceneIndex) {
        scenes_[scene.index].worldPaused = paused;
    }
}

void AudioEngineSubsystem::SetSceneOcclusionQuery(AudioSceneId scene,
                                                  AudioOcclusionQuery* query) noexcept {
    if (IsLiveScene(scene)) {
        scenes_[scene.index].occlusionQuery = query;
    }
}

bool AudioEngineSubsystem::OcclusionDisabled(Engine& engine) const noexcept {
    // audio.occlusion.disable(UE au.DisableOcclusion)다.
    return engine.Settings() != nullptr && engine_audio_detail::OcclusionDisableVar.Get() != 0;
}

void AudioEngineSubsystem::FlushDeferredOcclusionAnswers() noexcept {
    usize sent = 0;
    for (; sent < deferredOcclusionAnswers_.Size(); ++sent) {
        const DeferredOcclusionAnswer& answer = deferredOcclusionAnswers_[sent];
        ControlCommand command;
        command.type = ControlCommandType::SetOcclusion;
        command.handle = answer.handle;
        command.occluded = answer.occluded;
        command.occlusionSequence = answer.sequence;
        if (!current_->commands.TryPushBack(Move(command))) {
            break;
        }
    }

    if (sent != 0) {
        (void)deferredOcclusionAnswers_.TryRemoveAt(0, sent);
    }
}

void AudioEngineSubsystem::FirstOcclusionCheck(const SoundSourceRef& sound, AudioSceneId scene,
                                               const Placement& placement, uint64 owner,
                                               ControlCommand& command) const noexcept {
    const SoundAttenuation* attenuation = EffectiveAttenuation(command.attenuation, *sound.Get());
    if (placement.kind == PlayPlacement::NonSpatial || attenuation == nullptr ||
        !attenuation->enableOcclusion || !IsLiveScene(scene) || !occlusionEnabled_) {
        return;
    }

    const GameScene& target = scenes_[scene.index];
    if (target.occlusionQuery == nullptr) {
        return;
    }

    Vec3d source = placement.position;
    if (placement.kind == PlayPlacement::Emitter) {
        if (placement.emitter.slot >= emitters_.Size() ||
            emitters_[placement.emitter.slot].generation != placement.emitter.generation) {
            return;
        }

        source = emitters_[placement.emitter.slot].position;
    }

    command.occlusionChecked = true;
    command.occluded = target.occlusionQuery->IsOccluded(source, target.listener.position, owner);
}

void AudioEngineSubsystem::AnswerOcclusion(const OcclusionRequest& request) noexcept {
    if (current_ == nullptr || drained_) {
        return;
    }

    // 공급자가 없거나 scene이 끝났으면 차폐되지 않은 것으로 답한다(대기를 풀어 다음 간격에 다시
    // 본다).
    bool occluded = false;
    if (request.scene < scenes_.Size()) {
        const GameScene& scene = scenes_[request.scene];
        if (scene.epoch == request.sceneEpoch && scene.occlusionQuery != nullptr &&
            occlusionEnabled_) {
            occluded =
                scene.occlusionQuery->IsOccluded(request.source, request.listener, request.owner);
        }
    }

    ControlCommand command;
    command.type = ControlCommandType::SetOcclusion;
    command.handle = request.handle;
    command.occluded = occluded;
    command.occlusionSequence = request.sequence;
    if (!current_->commands.TryPushBack(Move(command))) {
        // 넣지 못하면(할당 실패) 다음 프레임 끝에 다시 넣는다(제어 쪽 대기가 남지 않게).
        (void)deferredOcclusionAnswers_.TryPushBack(
            DeferredOcclusionAnswer{request.handle, request.sequence, occluded});
    }
}

Result<void> AudioEngineSubsystem::PushMixCommand(ControlCommand& command) noexcept {
    if (control_ == nullptr || drained_ || current_ == nullptr) {
        return Result<void>::Success();
    }

    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

namespace {

Result<void> CheckMix(const MixSnapshotRef& mix) noexcept {
    if (!mix) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ValidateMixSnapshotData(*mix.Get());
}

} // namespace

Result<void> AudioEngineSubsystem::SetMasterBus(MixBusRef bus) noexcept {
    if (bus) {
        if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
            return valid;
        }

        // Master는 루트다(UE Main submix에는 부모가 없다).
        if (bus.Get()->depth != 1) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    masterBus_ = Move(bus);
    busSettingsDirty_ = true;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetBaseDefaultBus(MixBusRef bus) noexcept {
    if (bus) {
        if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
            return valid;
        }
    }

    baseDefaultBus_ = Move(bus);
    busSettingsDirty_ = true;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetBusModifier(const MixBusRef& bus, BusModifierKind kind,
                                                  float value) noexcept {
    if (!bus || !engine_audio_detail::IsFiniteInRange(value, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
        return valid;
    }

    const uint64 key = bus.Get()->Key();
    GameBusModifier* found = nullptr;
    for (GameBusModifier& modifier : busModifiers_) {
        if (modifier.key == key) {
            found = &modifier;
            break;
        }
    }

    if (found == nullptr) {
        if (busModifiers_.Size() >= AudioBusModifierCapacity) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (!busModifiers_.TryPushBack(GameBusModifier{key})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        found = &busModifiers_[busModifiers_.Size() - 1];
    }

    switch (kind) {
    case BusModifierKind::Volume:
        found->volume = value;
        break;
    case BusModifierKind::Wet:
        found->wet = value;
        break;
    case BusModifierKind::Dry:
        found->dry = value;
        break;
    }

    // 장치가 없거나 아직 열리지 않았으면 표에만 둔다(OpenDevice가 첫 묶음에 모두 싣는다).
    if (current_ == nullptr || drained_) {
        return Result<void>::Success();
    }

    // 같은 묶음 안의 같은 버스는 최신값 하나로 합친다.
    BusModifierUpdate update{found->key, found->volume, found->wet, found->dry};
    for (BusModifierUpdate& pending : current_->busModifiers) {
        if (pending.key == key) {
            pending = update;
            return Result<void>::Success();
        }
    }

    if (!current_->busModifiers.TryPushBack(update)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetBusOutputVolume(const MixBusRef& bus, float volume) noexcept {
    return SetBusModifier(bus, BusModifierKind::Volume, volume);
}

Result<void> AudioEngineSubsystem::SetBusWetLevel(const MixBusRef& bus, float level) noexcept {
    return SetBusModifier(bus, BusModifierKind::Wet, level);
}

Result<void> AudioEngineSubsystem::SetBusDryLevel(const MixBusRef& bus, float level) noexcept {
    return SetBusModifier(bus, BusModifierKind::Dry, level);
}

Result<void> AudioEngineSubsystem::SetBusSend(PlaybackHandle handle, const MixBusRef& bus,
                                              float level) noexcept {
    if (!handle.IsValid() || !bus ||
        !engine_audio_detail::IsFiniteInRange(level, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
        return valid;
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::SetBusSend;
    command.handle = handle;
    command.busSendCount = 1;
    command.busSends[0] = PlayBusSend{bus, level};
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SendGraphParameter(
    PlaybackHandle handle, StringView name, soundgraph::SoundPinType type,
    const soundgraph::SoundValue& value,
    SharedPtr<const soundgraph::SoundGraphParameterValue> holder) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    // 사용자 입력만 받는다(OnPlay·StartTime은 엔진이 낸다). 이름이 없거나 타입이 다르면 무시한다.
    uint32 input = soundgraph::NoSoundSlot;
    if (playback->graph) {
        const uint32 found = playback->graph->FindInput(name);
        input = found != soundgraph::NoSoundSlot && found >= soundgraph::SoundGraphBuiltinInputs &&
                        playback->graph->Inputs()[found].type == type
                    ? found
                    : soundgraph::NoSoundSlot;
    }

    if (input == soundgraph::NoSoundSlot && !playback->graphWarned) {
        playback->graphWarned = true;
        Log::Warning(LogEngineAudio,
                     "Sound graph parameter '{Name}' is not an input of this playback's graph "
                     "(or has another type); it is ignored",
                     name);
    }

    ControlCommand command;
    command.type = ControlCommandType::SetGraphParameter;
    command.handle = handle;
    command.graphInput = input;
    command.graphValue = value;
    command.graphHolder = Move(holder);
    command.graphTrigger = type == soundgraph::SoundPinType::Trigger;
    command.graphProgram = playback->graph.Get();
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetFloatParameter(PlaybackHandle handle, StringView name,
                                                     float value) noexcept {
    if (!engine_audio_detail::IsFiniteInRange(value, -NumericLimits<float>::Max(),
                                              NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return SendGraphParameter(handle, name, soundgraph::SoundPinType::Float,
                              soundgraph::SoundValue::Float(value));
}

Result<void> AudioEngineSubsystem::SetIntParameter(PlaybackHandle handle, StringView name,
                                                   int32 value) noexcept {
    return SendGraphParameter(handle, name, soundgraph::SoundPinType::Int,
                              soundgraph::SoundValue::Int(value));
}

Result<void> AudioEngineSubsystem::SetBoolParameter(PlaybackHandle handle, StringView name,
                                                    bool value) noexcept {
    return SendGraphParameter(handle, name, soundgraph::SoundPinType::Bool,
                              soundgraph::SoundValue::Bool(value));
}

Result<void> AudioEngineSubsystem::SetTimeParameter(PlaybackHandle handle, StringView name,
                                                    double seconds) noexcept {
    if (!(seconds == seconds) || seconds > NumericLimits<double>::Max() ||
        seconds < -NumericLimits<double>::Max()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return SendGraphParameter(handle, name, soundgraph::SoundPinType::Time,
                              soundgraph::SoundValue::Time(seconds));
}

Result<void> AudioEngineSubsystem::TriggerParameter(PlaybackHandle handle,
                                                    StringView name) noexcept {
    return SendGraphParameter(handle, name, soundgraph::SoundPinType::Trigger,
                              soundgraph::SoundValue::Of(soundgraph::SoundPinType::Trigger));
}

Result<void> AudioEngineSubsystem::SendGraphHolder(
    PlaybackHandle handle, StringView name,
    Result<SharedPtr<const soundgraph::SoundGraphParameterValue>> made) noexcept {
    if (!made) {
        return Result<void>::Failure(made.Error() == ErrorCode::CapacityExceeded
                                         ? ErrorCode::InvalidArgument
                                         : made.Error());
    }

    const soundgraph::SoundValue value = made.Value()->Value();
    return SendGraphParameter(handle, name, value.type, value, Move(made.Value()));
}

Result<void> AudioEngineSubsystem::SetParameterValue(PlaybackHandle handle, StringView name,
                                                     const SoundGraphArgument& argument) noexcept {
    return SendGraphParameter(handle, name, argument.value.type, argument.value, argument.owner);
}

Result<void> AudioEngineSubsystem::SetClipParameter(PlaybackHandle handle, StringView name,
                                                    const SoundClip* clip) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphClip(allocator_, clip));
}

Result<void> AudioEngineSubsystem::SetStringParameter(PlaybackHandle handle, StringView name,
                                                      StringView text) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphString(allocator_, text));
}

Result<void> AudioEngineSubsystem::SetFloatArrayParameter(PlaybackHandle handle, StringView name,
                                                          Span<const float> values) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphFloats(allocator_, values));
}

Result<void> AudioEngineSubsystem::SetIntArrayParameter(PlaybackHandle handle, StringView name,
                                                        Span<const int32> values) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphInts(allocator_, values));
}

Result<void> AudioEngineSubsystem::SetBoolArrayParameter(PlaybackHandle handle, StringView name,
                                                         Span<const bool> values) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphBools(allocator_, values));
}

Result<void> AudioEngineSubsystem::SetTimeArrayParameter(PlaybackHandle handle, StringView name,
                                                         Span<const double> seconds) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphTimes(allocator_, seconds));
}

Result<void> AudioEngineSubsystem::SetStringArrayParameter(PlaybackHandle handle, StringView name,
                                                           Span<const StringView> texts) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphStrings(allocator_, texts));
}

Result<void>
AudioEngineSubsystem::SetClipArrayParameter(PlaybackHandle handle, StringView name,
                                            Span<const SoundClip* const> clips) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphClips(allocator_, clips));
}

Result<void> AudioEngineSubsystem::SetWaveTableParameter(PlaybackHandle handle, StringView name,
                                                         Span<const float> samples) noexcept {
    return SendGraphHolder(handle, name,
                           engine_audio_detail::MakeGraphWaveTable(allocator_, samples));
}

Result<void> AudioEngineSubsystem::SetWaveTableBankParameter(PlaybackHandle handle, StringView name,
                                                             const WaveTableBank* bank) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphBank(allocator_, bank));
}

Result<void> AudioEngineSubsystem::SetWaveTableBankArrayParameter(
    PlaybackHandle handle, StringView name, Span<const WaveTableBank* const> banks) noexcept {
    return SendGraphHolder(handle, name, engine_audio_detail::MakeGraphBanks(allocator_, banks));
}

Result<void> AudioEngineSubsystem::ReplaceGraph(PlaybackHandle handle, const SoundSourceRef& sound,
                                                float fadeSeconds,
                                                soundgraph::SoundGraphReplaceMode mode) noexcept {
    if (!handle.IsValid() || !sound.IsValid() ||
        !engine_audio_detail::IsFiniteInRange(fadeSeconds, 0.0f, MaxGraphReplaceFadeSeconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    soundgraph::SoundGraphGeneratorFactory* graph =
        sound.Get()->generator ? sound.Get()->generator.Get()->AsSoundGraph() : nullptr;
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    // voice 채널 수가 같아야 한다(같은 voice로 교차 페이드한다).
    if (!playback->graph ||
        playback->graph->OutputChannels() != graph->Program()->OutputChannels()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 상태를 이으려면 두 프로그램에 노드 키가 있어야 한다(편집용 컴파일 — 3.60b절).
    if (mode == soundgraph::SoundGraphReplaceMode::KeepState &&
        (!playback->graph->CanKeepState() || !graph->Program()->CanKeepState())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (playback->graphReplacing) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ControlCommand command;
    command.type = ControlCommandType::ReplaceGraph;
    command.replaceMode = mode;
    command.handle = handle;
    command.sound = sound;
    command.seconds = fadeSeconds;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    playback->graph = graph->Program();
    playback->graphWarned = false;
    playback->graphReplacing = true;
    playback->graphReplaceFailed = false;
    return Result<void>::Success();
}

bool AudioEngineSubsystem::IsReplacingGraph(PlaybackHandle handle) const noexcept {
    const GamePlayback* playback = FindLive(handle);
    return playback != nullptr && playback->status != PlaybackStatus::Finished &&
           playback->graphReplacing;
}

bool AudioEngineSubsystem::HasGraphReplaceFailed(PlaybackHandle handle) const noexcept {
    const GamePlayback* playback = FindLive(handle);
    return playback != nullptr && playback->graphReplaceFailed;
}

Result<void>
AudioEngineSubsystem::SetGraphProbes(PlaybackHandle handle,
                                     SharedPtr<soundgraph::SoundGraphProbeSet> probes) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    if (!playback->graph || (probes && probes->Program() != playback->graph.Get())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ControlCommand command;
    command.type = ControlCommandType::SetGraphProbes;
    command.handle = handle;
    command.graphProbes = Move(probes);
    return current_->commands.TryPushBack(Move(command));
}

namespace {

bool IsValidSignalBusTarget(const SignalBusTarget& bus) noexcept {
    return bus.IsValid() && IsSignalBusChannelCount(bus.channels);
}

} // namespace

Result<void> AudioEngineSubsystem::StartSignalBus(const SignalBusTarget& bus) noexcept {
    if (!IsValidSignalBusTarget(bus)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsSignalBusActive(bus)) {
        return Result<void>::Success();
    }

    if (manualSignalBuses_.Size() >= audio::MaxSignalBuses) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!manualSignalBuses_.TryPushBack(bus.key)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ControlCommand command;
    command.type = ControlCommandType::StartSignalBus;
    command.signalBus = bus;
    if (auto pushed = PushMixCommand(command); !pushed) {
        (void)manualSignalBuses_.TryPopBack();
        return pushed;
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::StopSignalBus(const SignalBusTarget& bus) noexcept {
    if (!IsValidSignalBusTarget(bus)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize found = manualSignalBuses_.Size();
    for (usize index = 0; index < manualSignalBuses_.Size(); ++index) {
        found = manualSignalBuses_[index] == bus.key ? index : found;
    }

    if (found == manualSignalBuses_.Size()) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::StopSignalBus;
    command.signalBus = bus;
    command.fadeFrames = audio::DefaultStopFadeFrames;
    if (auto pushed = PushMixCommand(command); !pushed) {
        return pushed;
    }

    (void)manualSignalBuses_.TryRemoveAtSwap(found);
    return Result<void>::Success();
}

bool AudioEngineSubsystem::IsSignalBusActive(const SignalBusTarget& bus) const noexcept {
    for (const uint64 key : manualSignalBuses_) {
        if (key == bus.key && bus.key != 0) {
            return true;
        }
    }

    return false;
}

Result<void> AudioEngineSubsystem::SetSignalBusSend(PlaybackHandle handle,
                                                    audio::AudioSignalStage stage,
                                                    const SignalBusTarget& bus,
                                                    float level) noexcept {
    if (!handle.IsValid() || !IsValidSignalBusTarget(bus) ||
        static_cast<uint8>(stage) > static_cast<uint8>(audio::AudioSignalStage::PostAttenuation) ||
        !engine_audio_detail::IsFiniteInRange(level, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::SetSignalBusSend;
    command.handle = handle;
    command.signalSendCount = 1;
    command.signalSends[0] = PlaySignalBusSend{bus, stage, level};
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetBusEffectChainOverride(const MixBusRef& bus,
                                                             BusEffectChainRef chain,
                                                             float fadeSeconds) noexcept {
    if (!bus || !chain ||
        !engine_audio_detail::IsFiniteInRange(fadeSeconds, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
        return valid;
    }

    if (auto valid = ValidateBusEffectChainValue(*chain.Get()); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::SetBusEffectChainOverride;
    command.busKey = bus.Get()->Key();
    // 값을 만든 때의 생성 번호다(손으로 만든 값은 지금 — 프리셋 갱신과 선후를 가린다).
    command.effectSerial = chain.Get()->serial != 0 ? chain.Get()->serial : NextMixBusSerial();
    command.effectChain = Move(chain);
    command.seconds = fadeSeconds;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::ClearBusEffectChainOverride(const MixBusRef& bus,
                                                               float fadeSeconds) noexcept {
    if (!bus ||
        !engine_audio_detail::IsFiniteInRange(fadeSeconds, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateMixBusChain(*bus.Get()); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::ClearBusEffectChainOverride;
    command.busKey = bus.Get()->Key();
    command.seconds = fadeSeconds;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::UpdateBusEffectPreset(const BusEffectValue& value) noexcept {
    if (auto valid = ValidateBusEffectValue(value); !valid) {
        return valid;
    }

    if (control_ == nullptr || drained_ || current_ == nullptr) {
        return Result<void>::Success();
    }

    // 값 하나를 체인 스냅숏에 실어 넘긴다(제어 pipe가 마지막 참조를 놓는다).
    auto made = SharedPtr<BusEffectChainValue>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value().Get()->count = 1;
    made.Value().Get()->entries[0] = value;
    ControlCommand command;
    command.type = ControlCommandType::UpdateBusEffectPreset;
    command.effectChain = BusEffectChainRef(made.Value());
    command.effectSerial = NextMixBusSerial();
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::UpdateSoundEffectPreset(const SoundEffectValue& value) noexcept {
    if (auto valid = ValidateSoundEffectValue(value); !valid) {
        return valid;
    }

    if (control_ == nullptr || drained_ || current_ == nullptr) {
        return Result<void>::Success();
    }

    // 값 하나를 체인 스냅숏에 실어 넘긴다(제어 pipe가 마지막 참조를 놓는다).
    auto made = SharedPtr<SoundEffectChainValue>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value().Get()->count = 1;
    made.Value().Get()->entries[0] = value;
    ControlCommand command;
    command.type = ControlCommandType::UpdateSoundEffectPreset;
    command.soundEffects = SoundEffectChainRef(made.Value());
    command.effectSerial = NextMixBusSerial();
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::UpdateSoundEffectChain(SoundEffectChainRef chain) noexcept {
    // 키가 없으면 어느 재생의 체인인지 알 수 없다.
    if (!chain || chain.Get()->chainKey == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateSoundEffectChainValue(*chain.Get()); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::UpdateSoundEffectChain;
    command.effectSerial = NextMixBusSerial();
    command.soundEffects = Move(chain);
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::ActivateReverb(uint64 tag, const ReverbPresetValue& preset,
                                                  float priority, float volume,
                                                  float fadeSeconds) noexcept {
    if (tag == 0 || !math::IsFinite(priority) || !math::IsFinite(volume) || volume < 0.0f ||
        volume > 1.0f || !math::IsFinite(fadeSeconds) || fadeSeconds < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateReverbPresetValue(preset); !valid) {
        return valid;
    }

    // UE FindOrAdd: 있는 태그는 값만 바꾸고 순서는 그대로다.
    GameActiveReverb* found = nullptr;
    for (GameActiveReverb& entry : activeReverbs_) {
        if (entry.tag == tag) {
            found = &entry;
            break;
        }
    }

    if (found == nullptr) {
        if (activeReverbs_.Size() >= MaxActiveReverbs) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (!activeReverbs_.TryPushBack(GameActiveReverb{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        found = &activeReverbs_[activeReverbs_.Size() - 1];
        found->tag = tag;
        found->order = nextReverbOrder_++;
    }

    found->preset = preset;
    found->priority = priority;
    found->volume = volume;
    found->fadeSeconds = fadeSeconds;
    reverbDirty_ = true;
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::DeactivateReverb(uint64 tag) noexcept {
    for (usize index = 0; index < activeReverbs_.Size(); ++index) {
        if (activeReverbs_[index].tag == tag) {
            (void)activeReverbs_.TryRemoveAt(index);
            reverbDirty_ = true;
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetDefaultReverb(const ReverbSettingsValue& settings) noexcept {
    if (auto valid = ValidateReverbSettingsValue(settings); !valid) {
        return valid;
    }

    defaultReverb_ = settings;
    reverbDirty_ = true;
    return Result<void>::Success();
}

const AudioEngineSubsystem::GameActiveReverb*
AudioEngineSubsystem::TopActiveReverb() const noexcept {
    // priority가 가장 높은 켠 리버브(동률은 먼저 켠 것)다. 영역·기본과의 선택은 제어 쪽이 한다
    // (3.48.5절).
    const GameActiveReverb* best = nullptr;
    for (const GameActiveReverb& entry : activeReverbs_) {
        if (best == nullptr || entry.priority > best->priority ||
            (entry.priority == best->priority && entry.order < best->order)) {
            best = &entry;
        }
    }

    return best;
}

Result<void> AudioEngineSubsystem::SetDefaultCategory(SoundCategoryChainRef chain) noexcept {
    if (chain) {
        if (auto valid = ValidateSoundCategoryChain(*chain.Get()); !valid) {
            return valid;
        }
    }

    defaultCategory_ = Move(chain);
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::PushMix(const MixSnapshotRef& mix) noexcept {
    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::PushMix;
    command.mix = mix;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::PopMix(const MixSnapshotRef& mix) noexcept {
    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::PopMix;
    command.mix = mix;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::ClearMix(const MixSnapshotRef& mix) noexcept {
    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::ClearMix;
    command.mix = mix;
    return PushMixCommand(command);
}

void AudioEngineSubsystem::ClearAllMixes() noexcept {
    ControlCommand command;
    command.type = ControlCommandType::ClearAllMixes;
    (void)PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::SetBaseMix(const MixSnapshotRef& mix) noexcept {
    // null이면 아무것도 하지 않는다(UE SetBaseSoundMix).
    if (!mix) {
        return Result<void>::Success();
    }

    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    ControlCommand command;
    command.type = ControlCommandType::SetBaseMix;
    command.mix = mix;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::SetDefaultBaseMix(const MixSnapshotRef& mix) noexcept {
    if (mix) {
        if (auto valid = CheckMix(mix); !valid) {
            return valid;
        }
    }

    defaultBaseMix_ = mix;
    return SetBaseMix(mix);
}

void AudioEngineSubsystem::RestoreDefaultBaseMix() noexcept {
    // 기본이 없으면 빈 명령이 World가 건 base를 풀기만 한다(3.43.5절).
    ControlCommand command;
    command.type = ControlCommandType::SetBaseMix;
    command.mix = defaultBaseMix_;
    (void)PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::SetMixCategoryOverride(const MixSnapshotRef& mix,
                                                          const SoundCategory& category,
                                                          float volume, float pitch,
                                                          float fadeSeconds,
                                                          bool applyToChildren) noexcept {
    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    if (category.Handle().IsNull() ||
        !engine_audio_detail::IsFiniteInRange(volume, 0.0f, NumericLimits<float>::Max()) ||
        !engine_audio_detail::IsFiniteInRange(pitch, 0.0f, MaxMixAdjusterPitch) ||
        !engine_audio_detail::IsFiniteInRange(fadeSeconds, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ControlCommand command;
    command.type = ControlCommandType::SetMixCategoryOverride;
    command.mix = mix;
    command.categoryKey = AudioObjectKey(category.Handle());
    command.value = volume;
    command.overridePitch = pitch;
    command.seconds = fadeSeconds;
    command.applyToChildren = applyToChildren;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::ClearMixCategoryOverride(const MixSnapshotRef& mix,
                                                            const SoundCategory& category,
                                                            float fadeSeconds) noexcept {
    if (auto valid = CheckMix(mix); !valid) {
        return valid;
    }

    if (category.Handle().IsNull() ||
        !engine_audio_detail::IsFiniteInRange(fadeSeconds, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ControlCommand command;
    command.type = ControlCommandType::ClearMixCategoryOverride;
    command.mix = mix;
    command.categoryKey = AudioObjectKey(category.Handle());
    command.seconds = fadeSeconds;
    return PushMixCommand(command);
}

Result<void> AudioEngineSubsystem::SetCategoryDistanceScale(const SoundCategory& category,
                                                            float scale, float seconds) noexcept {
    if (category.Handle().IsNull() ||
        !engine_audio_detail::IsFiniteInRange(scale, 0.0f, NumericLimits<float>::Max()) ||
        !engine_audio_detail::IsFiniteInRange(seconds, 0.0f, NumericLimits<float>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ControlCommand command;
    command.type = ControlCommandType::SetCategoryDistanceScale;
    command.categoryKey = AudioObjectKey(category.Handle());
    command.assetValue = category.attenuationDistanceScale;
    command.value = scale;
    command.seconds = seconds;
    return PushMixCommand(command);
}

Result<void>
AudioEngineSubsystem::SetGlobalFocusSettings(const GlobalFocusSettings& settings) noexcept {
    if (!IsValidGlobalFocusSettings(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    focusSettings_ = settings;
    return Result<void>::Success();
}

void AudioEngineSubsystem::UnregisterEmitter(AudioEmitterId id) noexcept {
    if (id.slot >= emitters_.Size()) {
        return;
    }

    GameEmitter& emitter = emitters_[id.slot];
    if (!emitter.live || emitter.generation != id.generation) {
        return;
    }

    if (control_ != nullptr && !drained_) {
        ControlCommand command;
        command.type = ControlCommandType::RemoveEmitter;
        command.emitter = id;
        (void)current_->commands.TryPushBack(Move(command));
    }

    emitter.live = false;
    emitter.updateBatch = 0;
    ++emitter.generation;
    if (emitter.generation == 0) {
        emitter.generation = 1;
    }

    (void)freeEmitters_.TryPushBack(id.slot);
}

bool AudioEngineSubsystem::IsPlaybackInScene(PlaybackHandle handle,
                                             AudioSceneId scene) const noexcept {
    const GamePlayback* playback = FindLive(handle);
    return playback != nullptr && playback->scene == scene.index &&
           playback->sceneEpoch == scene.epoch;
}

bool AudioEngineSubsystem::IsLiveScene(AudioSceneId scene) const noexcept {
    return scene.IsValid() && scene.index < scenes_.Size() &&
           scenes_[scene.index].epoch == scene.epoch;
}

void AudioEngineSubsystem::PushEmitterUpdate(uint32 slot) noexcept {
    if (control_ == nullptr || drained_) {
        return;
    }

    GameEmitter& emitter = emitters_[slot];
    // 같은 묶음 안에서는 최신 위치·회전 하나로 합친다.
    if (emitter.updateBatch == batchSerial_ && emitter.updateIndex != 0) {
        current_->emitters[emitter.updateIndex - 1].position = emitter.position;
        current_->emitters[emitter.updateIndex - 1].rotation = emitter.rotation;
        return;
    }

    EmitterUpdate update;
    update.emitter = AudioEmitterId{slot, emitter.generation};
    update.position = emitter.position;
    update.rotation = emitter.rotation;
    if (current_->emitters.TryPushBack(update)) {
        emitter.updateBatch = batchSerial_;
        emitter.updateIndex = static_cast<uint32>(current_->emitters.Size());
    }
}

void AudioEngineSubsystem::SnapshotScenes() noexcept {
    usize sent = 0;
    for (const AudioSceneId removed : pendingSceneRemovals_) {
        ControlCommand command;
        command.type = ControlCommandType::RemoveScene;
        command.scene = removed.index;
        command.sceneEpoch = removed.epoch;
        if (!current_->commands.TryPushBack(Move(command))) {
            break;
        }

        ++sent;
    }

    if (sent != 0) {
        (void)pendingSceneRemovals_.TryRemoveAt(0, sent);
    }

    for (uint32 index = 0; index < scenes_.Size(); ++index) {
        GameScene& scene = scenes_[index];
        const bool paused = scene.Paused();
        if (scene.epoch == 0 || (!scene.listenerDirty && paused == scene.sentPaused)) {
            continue;
        }

        SceneUpdate update;
        update.index = index;
        update.epoch = scene.epoch;
        update.listener = scene.listener;
        update.listenerSet = scene.listenerSet;
        update.paused = paused;
        // 묶음을 보내지 못한 프레임이 이어져도 scene마다 하나만 둔다.
        bool merged = false;
        for (SceneUpdate& existing : current_->scenes) {
            if (existing.index == index) {
                existing = update;
                merged = true;
                break;
            }
        }

        if (merged || current_->scenes.TryPushBack(update)) {
            scene.listenerDirty = false;
            scene.sentPaused = paused;
        }
    }
}

Result<void> AudioEngineSubsystem::Stop(PlaybackHandle handle, uint32 fadeFrames) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::Stop;
    command.handle = handle;
    command.fadeFrames = fadeFrames;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetParameter(PlaybackHandle handle, PlaybackParameter parameter,
                                                float value, uint32 rampFrames) noexcept {
    bool valid = false;
    switch (parameter) {
    case PlaybackParameter::Volume:
        valid = engine_audio_detail::IsFiniteInRange(value, 0.0f, audio::MaxVoiceGain);
        break;
    case PlaybackParameter::Pitch:
        valid = engine_audio_detail::IsFiniteInRange(value, audio::MinPitch, audio::MaxPitch);
        break;
    case PlaybackParameter::LowPassFrequency:
    case PlaybackParameter::HighPassFrequency:
        valid = engine_audio_detail::IsFiniteInRange(value, 0.0f, MaxAttenuationFilterFrequency);
        break;
    }
    if (!handle.IsValid() || !valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    // 같은 묶음 안의 같은 파라미터는 최신값 하나로 합친다(3.35.5절).
    const uint32 kind = PlaybackParameterIndex(parameter);
    if (playback->parameterBatch == batchSerial_ && playback->parameterCommand[kind] != 0) {
        ControlCommand& merged = current_->commands[playback->parameterCommand[kind] - 1];
        merged.value = value;
        merged.rampFrames = rampFrames;
        ++stats_.mergedParameters;
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::SetParameter;
    command.handle = handle;
    command.parameter = parameter;
    command.value = value;
    command.rampFrames = rampFrames;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (playback->parameterBatch != batchSerial_) {
        playback->parameterBatch = batchSerial_;
        for (uint32& index : playback->parameterCommand) {
            index = 0;
        }
    }

    playback->parameterCommand[kind] = static_cast<uint32>(current_->commands.Size());
    return Result<void>::Success();
}

PlaybackStatus AudioEngineSubsystem::Status(PlaybackHandle handle) const noexcept {
    const GamePlayback* playback = FindLive(handle);
    return playback != nullptr ? playback->status : PlaybackStatus::Finished;
}

Result<void> AudioEngineSubsystem::SetPlaybackPaused(PlaybackHandle handle, bool paused) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_ || playback->paused == paused) {
        return Result<void>::Success();
    }

    // 한 묶음 안에서 켜고 끄면 명령 둘이 차례로 적용된다(결과는 마지막 값 — 3.58.1절).
    ControlCommand command;
    command.type = ControlCommandType::SetPlaybackPaused;
    command.handle = handle;
    command.paused = paused;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    playback->paused = paused;
    return Result<void>::Success();
}

Result<void>
AudioEngineSubsystem::SetPlaybackAttenuation(PlaybackHandle handle,
                                             SoundAttenuationRef attenuation) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (attenuation) {
        if (auto valid = ValidateSoundAttenuation(*attenuation.Get()); !valid) {
            return valid;
        }
    }

    const GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::SetPlaybackAttenuation;
    command.handle = handle;
    command.attenuation = Move(attenuation);
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::AdjustPlaybackVolume(PlaybackHandle handle,
                                                        const PlayFade& fade) noexcept {
    return SendFade(handle, fade, false);
}

Result<void> AudioEngineSubsystem::FadeOutPlayback(PlaybackHandle handle,
                                                   const PlayFade& fade) noexcept {
    return SendFade(handle, fade, true);
}

Result<void> AudioEngineSubsystem::SendFade(PlaybackHandle handle, const PlayFade& fade,
                                            bool fadeOut) noexcept {
    if (!handle.IsValid() || !engine_audio_detail::IsValidFade(fade)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const GamePlayback* playback = FindLive(handle);
    if (playback == nullptr || playback->status == PlaybackStatus::Ignored ||
        playback->status == PlaybackStatus::Finished || drained_) {
        return Result<void>::Success();
    }

    ControlCommand command;
    command.type = ControlCommandType::FadePlayback;
    command.handle = handle;
    command.fade = fade;
    command.fadeOut = fadeOut;
    if (!current_->commands.TryPushBack(Move(command))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

bool AudioEngineSubsystem::IsPlaybackPaused(PlaybackHandle handle) const noexcept {
    const GamePlayback* playback = FindLive(handle);
    return playback != nullptr && playback->status != PlaybackStatus::Finished && playback->paused;
}

AudioEngineStats AudioEngineSubsystem::Stats() const noexcept {
    AudioEngineStats stats = stats_;
    stats.livePlaybacks = static_cast<uint32>(MaxPlaybacks - freeSlots_.Size());
    if (playbacks_.IsEmpty()) {
        stats.livePlaybacks = 0;
    }

    for (const WeakPtr<audio::AudioCaptureStream>& weak : captures_) {
        SharedPtr<audio::AudioCaptureStream> stream = weak.Lock();
        if (stream && stream->State() != audio::AudioCaptureState::Closed) {
            ++stats.captureStreams;
        }
    }

    return stats;
}

void AudioEngineSubsystem::FlushControl() noexcept {
    if (control_ != nullptr && control_->laneStarted) {
        (void)control_->lane.Flush();
    }
}

AudioControlStats AudioEngineSubsystem::ControlStats() const noexcept {
    if (context_ == nullptr) {
        return AudioControlStats{};
    }

    // Inline 방식·drain 뒤에는 제어 쪽이 이 스레드뿐이라 바로 읽는다.
    if (drained_ || options_.controlMode == AudioControlMode::Inline) {
        return context_->Stats();
    }

    return lastControlStats_;
}

Result<void> AudioEngineSubsystem::ValidateOptions(const SoundSourceRef& sound,
                                                   const PlayOptions& options) const noexcept {
    const SoundPlayable* playable = sound.Get();
    if (playable == nullptr ||
        !engine_audio_detail::IsFiniteInRange(options.volume, 0.0f, audio::MaxVoiceGain) ||
        !engine_audio_detail::IsFiniteInRange(options.pitch, audio::MinPitch, audio::MaxPitch) ||
        playable->FrameCount() == 0 ||
        !engine_audio_detail::AcceptsStartFrame(*playable, options.startFrame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.priority.HasValue() &&
        !engine_audio_detail::IsFiniteInRange(options.priority.Value(), MinSoundPriority,
                                              MaxSoundPriority)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.subtitlePriority.HasValue() && !math::IsFinite(options.subtitlePriority.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.fadeIn && !engine_audio_detail::IsValidFade(options.fadeIn.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.attenuation) {
        if (auto valid = ValidateSoundAttenuation(*options.attenuation.Get()); !valid) {
            return valid;
        }
    }

    if (options.overrideConcurrency) {
        if (auto valid =
                ValidateSoundConcurrencyEntries(options.concurrency, options.concurrencyCount);
            !valid) {
            return valid;
        }
    }

    if (options.effectChain) {
        if (auto valid = ValidateSoundEffectChainValue(*options.effectChain.Get()); !valid) {
            return valid;
        }
    }

    if (playable->signalSource && playable->signalSampleRate == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재생 단위 신호 send(3.54.4절).
    if (options.signalBusSendCount > MaxSoundSignalBusSends) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < options.signalBusSendCount; ++index) {
        const PlaySignalBusSend& send = options.signalBusSends[index];
        if (!send.bus.IsValid() || !IsSignalBusChannelCount(send.bus.channels) ||
            static_cast<uint8>(send.stage) >
                static_cast<uint8>(audio::AudioSignalStage::PostAttenuation) ||
            !engine_audio_detail::IsFiniteInRange(send.level, 0.0f, NumericLimits<float>::Max())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 재생 층 모듈레이션(3.53.4절)이다.
    if (options.modulation) {
        if (auto valid = ValidateSoundModulationValue(options.modulation.Value()); !valid) {
            return valid;
        }
    }

    // 재생 필터·차폐 간격·분류 사슬(3.43.1절).
    if ((options.lowPassFrequency.HasValue() &&
         !engine_audio_detail::IsFiniteInRange(options.lowPassFrequency.Value(), 0.0f,
                                               MaxAttenuationFilterFrequency)) ||
        (options.highPassFrequency.HasValue() &&
         !engine_audio_detail::IsFiniteInRange(options.highPassFrequency.Value(), 0.0f,
                                               MaxAttenuationFilterFrequency)) ||
        (options.occlusionCheckInterval.HasValue() &&
         !engine_audio_detail::IsFiniteInRange(options.occlusionCheckInterval.Value(),
                                               MinOcclusionCheckSeconds,
                                               MaxOcclusionCheckSeconds))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (options.category) {
        if (auto valid = ValidateSoundCategoryChain(*options.category.Get()); !valid) {
            return valid;
        }
    }

    // 재생 단위 버스 send(3.45.7절).
    if (options.busSendCount > audio::MaxVoiceSends) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < options.busSendCount; ++index) {
        const PlayBusSend& send = options.busSends[index];
        if (!send.bus ||
            !engine_audio_detail::IsFiniteInRange(send.level, 0.0f, NumericLimits<float>::Max())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateMixBusChain(*send.bus.Get()); !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

Result<SoundSourceRef>
AudioEngineSubsystem::MakeSignalPlayable(const SoundSourceRef& sound) const noexcept {
    // 길이는 mix rate frame이다(무한이면 1 frame loop — PCM 전제 경로가 그대로 쓰게). 장치가
    // 없으면 기본 rate로 잰다(재생은 Ignored로 끝난다).
    SoundPlayable playable = *sound.Get();
    const uint32 rate = MixSampleRate();
    const double frames = math::Round(static_cast<double>(playable.signalDuration) * rate);
    const double maxFrames = static_cast<double>(NumericLimits<uint32>::Max());
    playable.signalSampleRate = rate;
    playable.signalFrameCount =
        playable.looping ? 1u : static_cast<uint32>(math::Clamp(frames, 1.0, maxFrames));
    return SoundSourceRef::TryCreate(allocator_, playable);
}

uint32 AudioEngineSubsystem::MixSampleRate() const noexcept {
    return device_ != nullptr ? device_->Mixer().Config().sampleRate : audio::DefaultMixSampleRate;
}

uint32 AudioEngineSubsystem::MixFramesOf(double seconds) const noexcept {
    if (!(seconds > 0.0)) {
        return 0;
    }

    constexpr double MaxFrames = static_cast<double>(NumericLimits<uint32>::Max());
    return static_cast<uint32>(math::Min(math::Round(seconds * MixSampleRate()), MaxFrames));
}

Result<PlaybackHandle> AudioEngineSubsystem::Accept(const SoundSourceRef& requested,
                                                    PlayOptions& options, AudioSceneId scene,
                                                    const Placement& placement) noexcept {
    using Accepted = Result<PlaybackHandle>;
    if (!accepting_) {
        return Accepted::Failure(ErrorCode::ShuttingDown);
    }

    // 신호 버스 원본은 mix rate 길이를 채운 사본으로 재생한다(3.54.4절).
    SoundSourceRef converted;
    if (requested.Get() != nullptr && requested.Get()->signalSource &&
        requested.Get()->signalSampleRate == 0) {
        auto made = MakeSignalPlayable(requested);
        if (!made) {
            return Accepted::Failure(made.Error());
        }

        converted = Move(made.Value());
    }

    const SoundSourceRef& sound = converted.IsValid() ? converted : requested;

    if (auto valid = ValidateOptions(sound, options); !valid) {
        return Accepted::Failure(valid.Error());
    }

    // 박자 재생은 notReady를 확정 때 본다(3.52.4절).
    const bool beat = options.beat.HasValue();
    if (beat) {
        if (auto valid = ValidateBeatPlay(options.beat.Value()); !valid) {
            return Accepted::Failure(valid.Error());
        }
    } else if (options.notReady == PlayNotReadyPolicy::FailIfNotReady) {
        if (auto ready = CheckStartReady(sound, options.startFrame); !ready) {
            return Accepted::Failure(ready.Error());
        }
    }

    if (freeSlots_.IsEmpty()) {
        return Accepted::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 slot = freeSlots_[freeSlots_.Size() - 1];
    GamePlayback& playback = playbacks_[slot];
    const PlaybackHandle handle{slot, playback.generation};
    bool live = IsLiveScene(scene);
    if (live && placement.kind == PlayPlacement::Emitter) {
        const AudioEmitterId id = placement.emitter;
        live = id.slot < emitters_.Size() && emitters_[id.slot].live &&
               emitters_[id.slot].generation == id.generation;
    }

    // 자막(3.59.3절): 장치가 없으면 Started가 없으므로 자막도 없다.
    const bool subtitled =
        control_ != nullptr && live && DeliversSubtitles(*sound.Get(), options, scene.index);
    if (control_ == nullptr || !live) {
        // 장치 없음: 유효 handle을 주고 다음 프레임에 Ended(Ignored)를 낸다(3.8.3절).
        (void)ignored_.TryPushBack(handle);
        playback.status = PlaybackStatus::Ignored;
    } else {
        ControlCommand command;
        command.type = ControlCommandType::Play;
        command.handle = handle;
        command.sound = sound;
        command.scene = scene.index;
        command.sceneEpoch = scene.epoch;
        command.placement = placement.kind;
        command.position = placement.position;
        command.rotation = placement.rotation;
        command.emitter = placement.emitter;
        // 분류 사슬: 옵션 > 사운드 > 엔진 기본(3.43.1절).
        command.category = options.category        ? options.category
                           : sound.Get()->category ? sound.Get()->category
                                                   : defaultCategory_;
        // 효과 체인: 옵션 > 사운드(3.72.3절).
        command.soundEffects =
            options.effectChain ? Move(options.effectChain) : sound.Get()->effectChain;
        if (command.soundEffects) {
            const uint64 serial = command.soundEffects.Get()->serial;
            command.effectSerial = serial != 0 ? serial : NextMixBusSerial();
        }

        if (placement.kind != PlayPlacement::NonSpatial) {
            command.attenuation = Move(options.attenuation);
        }

        command.alwaysPlay = options.alwaysPlay;
        command.isUiSound = options.isUiSound;
        command.paused = options.startPaused;
        command.subtitled = subtitled;
        command.reverb = options.reverb || sound.Get()->reverb;
        command.lowPassFrequency = options.lowPassFrequency.HasValue()
                                       ? options.lowPassFrequency.Value()
                                       : MaxAttenuationFilterFrequency;
        command.highPassFrequency =
            options.highPassFrequency.HasValue() ? options.highPassFrequency.Value() : 0.0f;
        command.hasModulation = options.modulation.HasValue();
        if (options.modulation) {
            command.modulation = Move(options.modulation.Value());
        }

        command.hasOcclusionInterval = options.occlusionCheckInterval.HasValue();
        command.occlusionInterval =
            command.hasOcclusionInterval ? options.occlusionCheckInterval.Value() : 0.0f;
        FirstOcclusionCheck(sound, scene, placement, options.owner, command);
        command.volume = options.volume;
        command.pitch = options.pitch;
        command.startFrame = options.startFrame;
        command.fadeInFrames = options.fadeInFrames;
        command.hasFade = options.fadeIn.HasValue();
        if (command.hasFade) {
            command.fade = options.fadeIn.Value();
        }

        command.hasGraphSeed = options.graphSeed.HasValue();
        command.graphSeed = command.hasGraphSeed ? options.graphSeed.Value() : 0;
        command.priority =
            options.priority.HasValue() ? options.priority.Value() : sound.Get()->priority;
        command.remainActiveIfDropped = options.remainActiveIfDropped;
        command.startNow = !beat && options.notReady == PlayNotReadyPolicy::SkipToNow;
        command.owner = options.owner;
        const SoundPlayable& playable = *sound.Get();
        const SoundConcurrencyEntry* entries =
            options.overrideConcurrency ? options.concurrency : playable.concurrency;
        command.concurrencyCount =
            options.overrideConcurrency ? options.concurrencyCount : playable.concurrencyCount;
        for (uint32 index = 0; index < command.concurrencyCount; ++index) {
            command.concurrency[index] = entries[index];
        }

        command.busSendCount = options.busSendCount;
        for (uint32 index = 0; index < options.busSendCount; ++index) {
            command.busSends[index] = Move(options.busSends[index]);
        }

        command.signalSendCount = options.signalBusSendCount;
        for (uint32 index = 0; index < options.signalBusSendCount; ++index) {
            command.signalSends[index] = options.signalBusSends[index];
        }

        AudioReadyTicket beatTicket;
        if (beat) {
            // 박자 명령 칸과(sidecar면) 내부 준비 티켓을 잡는다(확정 때 처음 청크를 청하면 늦다 —
            // 3.52.4절). 실패하면 아무것도 남기지 않는다.
            BeatPlay& request = options.beat.Value();
            auto reserved = ReserveBeatCommand(request.clock, Move(request.onBeat));
            if (!reserved) {
                return Accepted::Failure(reserved.Error());
            }

            if (chunkCache_ != nullptr && sound.Get()->stream &&
                !sound.Get()->stream->HasAllPayload()) {
                AudioReadyOptions ready;
                ready.scene = scene;
                auto ticket = PreparePlayback(sound, options.startFrame, 0, ready);
                if (!ticket) {
                    ReleaseBeatCommand(reserved.Value());
                    return Accepted::Failure(ticket.Error());
                }

                beatTicket = ticket.Value();
            }

            command.hasBeat = true;
            command.beatClock = request.clock;
            command.beatCommand = reserved.Value();
            command.beatBoundary = request.boundary;
            command.beatNotReady = options.notReady;
        }

        const BeatCommandId beatCommand = command.beatCommand;
        if (!current_->commands.TryPushBack(Move(command))) {
            if (beat) {
                ReleaseBeatCommand(beatCommand);
                ReleaseReadyTicket(beatTicket);
            }

            return Accepted::Failure(ErrorCode::OutOfMemory);
        }

        playback.status = PlaybackStatus::Pending;
        playback.beatTicket = beatTicket;
        beatTickets_ += beatTicket.IsValid() ? 1u : 0u;
    }

    (void)freeSlots_.TryPopBack();
    playback.scene = scene.index;
    playback.sceneEpoch = scene.epoch;
    playback.live = true;
    playback.onEvent = Move(options.onEvent);
    playback.asset = sound.Get()->asset;
    playback.revision = sound.Get()->revision;
    playback.order = nextPlaybackOrder_++;
    playback.component = options.component;
    soundgraph::SoundGraphGeneratorFactory* graphFactory =
        sound.Get()->generator ? sound.Get()->generator.Get()->AsSoundGraph() : nullptr;
    playback.graph = graphFactory != nullptr ? graphFactory->Program()
                                             : SharedPtr<const soundgraph::SoundGraphProgram>{};
    playback.graphWarned = false;
    playback.graphReplacing = false;
    playback.graphReplaceFailed = false;
    playback.hasEvent = false;
    // Ignored 재생은 명령이 없으니 요청 값도 없다(3.58.1절).
    playback.paused = options.startPaused && playback.status != PlaybackStatus::Ignored;
    playback.subtitles = subtitled ? sound.Get()->subtitles : SoundSubtitlesRef{};
    playback.subtitlesStarted = false;
    playback.subtitlePriority = options.subtitlePriority;
    const uint32 sourceRate = sound.Get()->SampleRate();
    playback.subtitleStartSeconds =
        sourceRate != 0 ? static_cast<double>(options.startFrame) / sourceRate : 0.0;
    TraceAudioPlaybackRequested(handle, scene.index, playback.asset, playback.revision);
    return Accepted::Success(handle);
}

AudioEngineSubsystem::GamePlayback* AudioEngineSubsystem::FindLive(PlaybackHandle handle) noexcept {
    if (handle.slot >= playbacks_.Size()) {
        return nullptr;
    }

    GamePlayback& playback = playbacks_[handle.slot];
    return playback.live && playback.generation == handle.generation ? &playback : nullptr;
}

const AudioEngineSubsystem::GamePlayback*
AudioEngineSubsystem::FindLive(PlaybackHandle handle) const noexcept {
    if (handle.slot >= playbacks_.Size()) {
        return nullptr;
    }

    const GamePlayback& playback = playbacks_[handle.slot];
    return playback.live && playback.generation == handle.generation ? &playback : nullptr;
}

void AudioEngineSubsystem::Deliver(const PlaybackEvent& event) noexcept {
    GamePlayback* playback = FindLive(event.handle);
    if (playback == nullptr) {
        return;
    }

    // 진단(3.49절): trace다.
    TraceAudioPlaybackEvent(event);
    const bool started = event.kind == PlaybackEventKind::Started;
    const bool ended = event.kind == PlaybackEventKind::Ended;
    // 페이드·가상 알림은 재생 상태를 바꾸지 않는다(시작 전에도 온다 — 3.63.7절).
    if (!started && !ended) {
        CallPlaybackCallback(event);
        return;
    }

    // 박자 재생의 내부 준비 티켓은 시작·끝에 놓는다(3.52.4절).
    if (playback->beatTicket.IsValid()) {
        ReleaseReadyTicket(playback->beatTicket);
        playback->beatTicket = AudioReadyTicket{};
        --beatTickets_;
    }

    // 진단(3.49절): 마지막 결과다.
    playback->hasEvent = true;
    playback->lastKind = event.kind;
    playback->lastReason = event.reason;
    playback->lastMixFrame = event.mixFrame;
    if (started) {
        if (playback->status == PlaybackStatus::Pending) {
            playback->status = PlaybackStatus::Playing;
        }

        NotifySubtitlesStarted(event.handle);
        CallPlaybackCallback(event);
        return;
    }

    RecordPlaybackEnd(*playback, event);
    NotifySubtitlesEnded(event.handle);
    playback->status = PlaybackStatus::Finished;
    // 콜백이 같은 슬롯을 건드려도 되도록 먼저 꺼낸다. 슬롯은 콜백이 돌아온 뒤 놓는다.
    PlaybackEventCallback callback = Move(playback->onEvent);
    if (callback) {
        callback(event);
    }

    FreeSlot(event.handle.slot);
}

void AudioEngineSubsystem::CallPlaybackCallback(const PlaybackEvent& event) noexcept {
    GamePlayback* playback = FindLive(event.handle);
    if (playback == nullptr) {
        return;
    }

    // 콜백을 꺼내서 부른다. 콜백이 World를 즉시 파괴하면(Tick 밖 DestroyWorld) scene 해제가 이
    // 슬롯의 onEvent를 비우므로, 제자리에서 부르면 실행 중인 콜백 객체가 파괴된다.
    PlaybackEventCallback callback = Move(playback->onEvent);
    if (!callback) {
        return;
    }

    callback(event);
    // 그 사이 scene 해제·종료로 끊겼으면 되돌리지 않는다(Ended를 위해 다시 둔다).
    GamePlayback* again = FindLive(event.handle);
    if (again != nullptr && again->status != PlaybackStatus::Finished && !again->onEvent) {
        again->onEvent = Move(callback);
    }
}

void AudioEngineSubsystem::FreeSlot(uint32 slot) noexcept {
    GamePlayback& playback = playbacks_[slot];
    playback.live = false;
    playback.onEvent = PlaybackEventCallback{};
    playback.subtitles = SoundSubtitlesRef{};
    playback.subtitlesStarted = false;
    playback.parameterBatch = 0;
    ++playback.generation;
    if (playback.generation == 0) {
        playback.generation = 1;
    }

    (void)freeSlots_.TryPushBack(slot);
}

float AudioEngineSubsystem::MasterGainTarget(Engine& engine) const noexcept {
    using namespace engine_audio_detail;
    if (traits_.audioMuted) {
        return 0.0f;
    }

    float volume = 1.0f;
    float unfocused = 0.0f;
    if (engine.Settings() != nullptr) {
        volume = MasterVolumeVar.Get();
        unfocused = UnfocusedVolumeVar.Get();
    }

    return volume * transientMasterVolume_ * (foreground_ ? 1.0f : unfocused) *
           (focusHeld_ ? 1.0f : 0.0f);
}

Result<void> AudioEngineSubsystem::SetTransientMasterVolume(float volume) noexcept {
    if (!math::IsFinite(volume) || volume < 0.0f || volume > 1.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    transientMasterVolume_ = volume;
    return Result<void>::Success();
}

void AudioEngineSubsystem::SubmitCurrent() noexcept {
    // 멈춘 동안 AudioRT는 명령을 꺼내지 않는다. 이 묶음에 계속 쌓았다가 돌아온 뒤 보낸다.
    if (suspended_) {
        return;
    }

    if (freeBatches_.IsEmpty()) {
        ++stats_.deferredFrames;
        return;
    }

    ControlBatch* batch = current_;
    auto task =
        Function<void()>::TryCreate(allocator_, [this, batch]() noexcept { ProcessBatch(batch); });
    if (!task) {
        ++stats_.postFailures;
        return;
    }

    // Inline 방식은 Post 안에서 바로 처리하고 반환 큐에 넣는다.
    if (!control_->lane.Post(Move(task.Value()))) {
        ++stats_.postFailures;
        return;
    }

    current_ = freeBatches_[freeBatches_.Size() - 1];
    (void)freeBatches_.TryPopBack();
    ++batchSerial_;
    ++stats_.submittedBatches;
}

void AudioEngineSubsystem::ProcessBatch(ControlBatch* batch) noexcept {
    // 제어 pipe 스레드(Inline이면 게임 스레드)다. 묶음은 반환 큐에 넣을 때까지 이쪽만 만진다.
    if (options_.beforeControlBatch != nullptr) {
        options_.beforeControlBatch(options_.beforeControlBatchContext);
    }

    context_->Process(*batch);
    // 주인 없는 청크 캐시 항목을 지운다(3.46.10절 — clip·재생이 모두 놓은 sidecar를 닫는다).
    if (chunkCache_ != nullptr) {
        chunkCache_->Trim();
    }

    const bool pushed = returned_.TryPush(batch);
    ROCKS_ASSERT(pushed);
    (void)pushed;
}

void AudioEngineSubsystem::FinishControlMixProfileSavesInBackground() noexcept {
    if (modulation_ == nullptr || control_ == nullptr || !control_->laneStarted ||
        context_ == nullptr || drained_ || finishingBackgroundSaves_) {
        return;
    }

    // callback이 저장을 이어 청하면 다시 돈다. 실패할 때마다 다시 저장하는 callback이 돌아오지 않는
    // 일이 없게 횟수를 묶는다. 남은 저장은 앱이 돌아온 뒤에 끝난다.
    finishingBackgroundSaves_ = true;
    for (uint32 round = 0; round < engine_audio_detail::MaxMixCaptures; ++round) {
        if (modulation_->profileSaves.IsEmpty() || !AnswerMixCapturesInBackground()) {
            break;
        }

        FinishControlMixProfileSaves(false);
    }

    finishingBackgroundSaves_ = false;
}

bool AudioEngineSubsystem::AnswerMixCapturesInBackground() noexcept {
    // 보낸 묶음이 모두 끝나면 제어 쪽은 다음 프레임까지 쉰다. 그동안은 게임 스레드가 context를
    // 쓴다.
    if (auto flushed = control_->lane.Flush(); !flushed) {
        Log::Warning(LogEngineAudio,
                     "Control mix profiles are saved when the app returns to the foreground "
                     "({Error})",
                     ErrorCodeName(flushed.Error()));
        return false;
    }

    // 돌아온 묶음은 답만 읽고 순서대로 다시 넣는다. 나머지는 다음 프레임이 거둔다.
    for (uint64 left = stats_.submittedBatches - stats_.returnedBatches; left > 0; --left) {
        ControlBatch* batch = nullptr;
        if (!returned_.TryPop(batch)) {
            break;
        }

        CollectMixCaptures(*batch);
        const bool pushed = returned_.TryPush(batch);
        ROCKS_ASSERT(pushed);
        (void)pushed;
    }

    // 아직 보내지 않은 묶음에서 모듈레이션 명령만 먼저 적용한다.
    context_->ApplyModulationCommands(*current_);
    CollectMixCaptures(*current_);
    modulation_->appliedCommands += current_->modulationCommands.Size();
    current_->modulationCommands.Clear();
    current_->modulationMixCaptures.Clear();
    return true;
}

void AudioEngineSubsystem::Drain() noexcept {
    if (drained_) {
        return;
    }

    ReleaseAudioFocus();
    drained_ = true;
    accepting_ = false;
    if (control_ != nullptr && control_->laneStarted) {
        // 보낸 묶음을 모두 처리시킨다. 이 뒤로 제어 쪽 작업이 없으므로 게임 스레드가 context를
        // 쓴다.
        const bool stopped = control_->lane.Shutdown().IsOk();
        // 게임 스레드에서만 부르므로 WrongThread가 될 수 없다. 실패하면 lane이 도는 채로 context를
        // 쓰게 된다.
        ROCKS_ASSERT(stopped);
        (void)stopped;
        control_->laneStarted = false;
        ControlBatch* batch = nullptr;
        while (returned_.TryPop(batch)) {
            CollectMixCaptures(*batch);
            batch->Recycle();
        }

        if (context_ != nullptr && current_ != nullptr) {
            // 아직 보내지 못한 scene 해제를 마지막 묶음에 싣는다.
            SnapshotScenes();
            context_->Process(*current_);
            CollectMixCaptures(*current_);
            current_->Recycle();
            context_->StopAll(audio::DefaultStopFadeFrames);
            const audio::AudioOutputDeviceInfo& info = device_->Info();
            const bool manualNull =
                info.usingNull && options_.nullMode == audio::NullAudioOutputMode::Manual;
            // 장치 교체 중이거나 멈췄으면 소비자가 없어 꼬리가 닿지 않으므로 기다리지
            // 않는다(3.50.8절, 3.62.5절).
            if (options_.renderMode == audio::AudioRenderMode::Thread && !manualNull &&
                !device_->IsSwapping() && !device_->IsSuspended()) {
                // 꼬리 대기(3.35.9절 4단계): voice가 모두 놓이고, 출력 링이 렌더한 frame을 다 낼
                // 때까지. 상한을 넘어도 아래 Close가 수명 장벽이다.
                const uint64 deadline = platform::MonotonicNanoseconds() +
                                        ShutdownDrainTimeoutMs * NanosecondsPerMillisecond;
                bool idle = false;
                uint64 target = 0;
                while (platform::MonotonicNanoseconds() < deadline) {
                    if (!idle) {
                        context_->Process(*current_);
                        current_->Recycle();
                        idle = context_->IsIdle();
                        // AudioRT는 빈 칸마다 무음 블록도 계속 렌더하므로 목표는 idle을 본 순간 한
                        // 번 잡는다(그 뒤 렌더한 것은 무음이다).
                        target = device_->Mixer().CompletedMixFrame();
                    }

                    if (idle && IsOutputTailPlayed(device_->RingCountersSnapshot(), target)) {
                        break;
                    }

                    platform::SleepFor(ShutdownDrainPollMs);
                }
            }
        }
    }

    if (device_ != nullptr) {
        device_->Close();
    }

    // 종료 순서(3.40.2절): 믹서 drain·장치 Close 뒤 디코드 스레드를 멈추고(활성 작업은 반납) 참조를
    // 놓는다.
    if (streams_ != nullptr) {
        streams_->Shutdown();
    }

    if (context_ != nullptr) {
        context_->Abandon();
    }

    // 진행 중 캡처는 장치가 멈춰 끝나지 않는다(3.49.4절 — 버리고 Warning).
    DiscardOutputCapture();

    // 5단계(3.46.6절): 준비 티켓을 해제하고(3.46.11절) 청크 캐시 — 진행 읽기를 취소·회수하고 버퍼와
    // sidecar 참조를 놓는다. 이 뒤로 오디오가 쥔 StreamedBulk가 없다.
    ReleaseReadyTickets(nullptr);
    if (chunkCache_ != nullptr) {
        chunkCache_->Shutdown();
    }

    // 종료 뒤에는 콜백을 부르지 않는다(UE도 종료 때 완료 delegate를 부르지 않는다).
    for (GamePlayback& playback : playbacks_) {
        playback.onEvent = PlaybackEventCallback{};
        playback.live = false;
        playback.subtitles = SoundSubtitlesRef{};
        playback.beatTicket = AudioReadyTicket{};
    }

    beatTickets_ = 0;

    ignored_.Clear();
    manualSignalBuses_.Clear();
    delivering_.Clear();
    // 끄기 직전에 청한 프로필 저장도 끝낸다. 제어 쪽은 위에서 모두 답했다.
    FinishControlMixProfileSaves(true);
}

Result<void> AudioEngineSubsystem::CreateChunkCache(Engine& engine, uint32 maxStreams) noexcept {
    using namespace engine_audio_detail;
    int32 limitSetting = DefaultStreamCacheKilobytes;
    if (engine.Settings() != nullptr) {
        limitSetting = StreamCacheKilobytesVar.Get();
    }

    // 재생마다 현재 + 다음 청크를 둘 수 있어야 한다(3.46.4절 Boot 검사).
    bool raised = false;
    const uint64 limitBytes = ChunkCacheLimitBytes(limitSetting, maxStreams, raised);
    if (raised) {
        Log::Warning(LogEngineAudio,
                     "audio.stream.cachekb {Requested} KB cannot hold two chunks for {Streams} "
                     "streams; using {Used} KB",
                     limitSetting, maxStreams, limitBytes / BytesPerKilobyte);
    }

    auto cache = AudioChunkCache::TryCreate(allocator_, limitBytes, &streams_->WakeSignal());
    if (!cache) {
        Log::Error(LogEngineAudio, "Audio chunk cache creation failed ({Error})",
                   ErrorCodeName(cache.Error()));
        return Result<void>::Failure(cache.Error());
    }

    chunkCache_ = Move(cache.Value());
    return Result<void>::Success();
}

AudioChunkCacheStats AudioEngineSubsystem::ChunkCacheStats() const noexcept {
    return chunkCache_ != nullptr ? chunkCache_->Stats() : AudioChunkCacheStats{};
}

SoundCookedLoadOptions AudioEngineSubsystem::CookedLoadOptions() const noexcept {
    SoundCookedLoadOptions options;
    if (hasSettings_) {
        options.defaultLoading =
            static_cast<SoundLoadingBehavior>(engine_audio_detail::StreamDefaultLoadingVar.Get());
    }

    return options;
}

namespace {

// 로딩 동작 후크가 할 일이 있는지다(캐시·sidecar 형태·청크 둘 이상·토큰 없음 — 3.46.10절).
bool NeedsStreamLoadingHook(const AudioChunkCache* cache, const SoundClip& clip) noexcept {
    const SharedPtr<const SoundStreamData>& data = clip.Stream();
    return cache != nullptr && data && data->Streamed() &&
           data->View().Header().chunkCount > LoadingBehaviorChunk && !clip.HasStreamRetention();
}

} // namespace

Result<void> AudioEngineSubsystem::LoadCookedClip(SoundClip& clip, const Package& package,
                                                  AssetManager& assets,
                                                  const AssetLease& lease) noexcept {
    if (!clip.HasCookedData()) {
        if (auto loaded = LoadCookedData(clip, package, assets, lease); !loaded) {
            return loaded;
        }
    }

    // 같은 쿠킹 데이터라 올리기를 건너뛰어도 후크는 다시 본다(앞 후크가 실패했으면 다시 건다).
    if (!NeedsStreamLoadingHook(chunkCache_.Get(), clip)) {
        return Result<void>::Success();
    }

    // 분류 사슬의 로딩 동작(3.12.1절 clip → 분류 → CVar)을 lease의 접근 범위 안에서 구한다.
    SoundLoadingBehavior category = SoundLoadingBehavior::Inherited;
    Result<void> resolved = Result<void>::Success();
    auto opened = assets.With(lease, [&](ObjectHandle) noexcept {
        auto access = ObjectAccessScope::Current();
        if (!access) {
            resolved = Result<void>::Failure(access.Error());
            return;
        }

        auto value = clip.CategoryLoadingBehavior(assets.Registry(), access.Value());
        if (!value) {
            resolved = Result<void>::Failure(value.Error());
            return;
        }

        category = value.Value();
    });
    if (!opened) {
        return opened;
    }

    if (!resolved) {
        return resolved;
    }

    return ApplyStreamLoadingBehavior(clip, category);
}

Result<void> AudioEngineSubsystem::LoadCookedData(SoundClip& clip, const Package& package,
                                                  AssetManager& assets,
                                                  const AssetLease& lease) noexcept {

    SharedPtr<SoundStreamedPayload> streamed;
    if (!clip.streamedPayload.IsEmpty()) {
        auto bulk = assets.OpenStreamedBulk(lease, clip.streamedPayload);
        if (bulk) {
            auto made =
                engine_audio_detail::MakeStreamedBulkPayload(allocator_, Move(bulk.Value()));
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            streamed = Move(made.Value());
        } else if (bulk.Error() != ErrorCode::Unsupported) {
            return Result<void>::Failure(bulk.Error());
        } else {
            // payload가 패키지 안(sidecar 출력이 없는 쿠킹)이거나 범위 IO가 없다 — 상주 경로다.
            Log::Info(LogEngineAudio, "Sound clip payload has no streamed source (Unsupported); "
                                      "trying the resident path");
        }
    }

    const auto readBulk = [](void* context, const BulkDataRef& ref) noexcept {
        return static_cast<const Package*>(context)->BulkBytes(ref);
    };
    return clip.LoadCooked(allocator_, readBulk, const_cast<Package*>(&package), decoders_,
                           CookedLoadOptions(), Move(streamed));
}

Result<void>
AudioEngineSubsystem::ApplyStreamLoadingBehavior(SoundClip& clip,
                                                 SoundLoadingBehavior categoryLoading) noexcept {
    if (!NeedsStreamLoadingHook(chunkCache_.Get(), clip)) {
        return Result<void>::Success();
    }

    const SharedPtr<const SoundStreamData>& data = clip.Stream();
    SoundCookedLoadOptions options = CookedLoadOptions();
    options.categoryLoading = categoryLoading;
    switch (clip.EffectiveLoadingBehavior(options)) {
    case SoundLoadingBehavior::RetainOnLoad: {
        auto token = chunkCache_->Retain(data, LoadingBehaviorChunk);
        if (!token) {
            Log::Warning(LogEngineAudio,
                         "Sound clip RetainOnLoad could not retain its first streamed chunk "
                         "({Error})",
                         ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        clip.SetStreamRetention(Move(token.Value()));
        break;
    }
    case SoundLoadingBehavior::PrimeOnLoad:
        // 고정 없이 캐시에 청한다(상한이면 거부 — LRU를 따르는 설계, denials로 센다).
        (void)chunkCache_->Prefetch(data, LoadingBehaviorChunk, false);
        break;
    default:
        break;
    }

    return Result<void>::Success();
}

bool IsOutputTailPlayed(const audio::AudioOutputRingCounters& counters,
                        uint64 renderedFrames) noexcept {
    const uint64 played = counters.consumedFrames >= counters.underrunFrames
                              ? counters.consumedFrames - counters.underrunFrames
                              : 0;
    return played >= renderedFrames;
}

EngineSubsystemType AudioEngineSubsystemType() noexcept {
    // 에셋보다 뒤에 초기화하고 먼저 정리한다(3.46.6절 — 청크 캐시가 쥔 StreamedBulk를 AssetManager
    // 파괴 전에 놓는다). 에셋이 없는 실행도 된다(선택 의존).
    static const SubsystemKey audioOrder[] = {SubsystemKeyOf<EngineAssetsSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<AudioEngineSubsystem>();
    type.name = "Audio";
    type.optionalDependencies = audioOrder;
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<AudioEngineSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

} // namespace rocks
