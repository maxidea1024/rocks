#include "AudioDeviceContext.h"

#include "AudioReadyChunks.h"

#include "AudioChunkCache.h"

#include <Platform/Clock.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogAudioStreamClips{"AudioStreamClips"};
inline constexpr LogCategory LogAudioDevice{"AudioDevice"};
// 블록 예산 계산(초 × % → ns)과 µs 환산이다.
inline constexpr double GraphBudgetNanosecondsPerPercentSecond = 1.0e7;
inline constexpr double GraphNanosecondsPerMicrosecond = 1.0e3;

// CollectFinished 한 번에 받는 terminal 수다(다 받을 때까지 반복한다).
constexpr usize TerminalBatch = 64;

float ClampGain(float value) noexcept {
    return math::Clamp(value, 0.0f, audio::MaxVoiceGain);
}

void RemoveValue(Array<uint32>& values, uint32 value) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index] == value) {
            (void)values.TryRemoveAt(index);
            return;
        }
    }
}

} // namespace

float AudioDeviceContext::ValueRamp::At(uint64 frame) const noexcept {
    if (frames == 0 || frame >= startFrame + frames) {
        return target;
    }

    const float t = frame <= startFrame
                        ? 0.0f
                        : static_cast<float>(frame - startFrame) / static_cast<float>(frames);
    return from + (target - from) * t;
}

bool AudioDeviceContext::ValueRamp::IsRamping(uint64 frame) const noexcept {
    return frames != 0 && frame < startFrame + frames;
}

bool AudioDeviceContext::ValueRamp::IsRising(uint64 frame) const noexcept {
    return IsRamping(frame) && target > from;
}

void AudioDeviceContext::ValueRamp::StartFrom(float current, float value, uint64 frame,
                                              uint32 length) noexcept {
    from = current;
    target = value;
    startFrame = frame;
    frames = length;
}

AudioDeviceContext::AudioDeviceContext(Allocator& allocator, audio::AudioOutputDevice& device,
                                       audio::AudioStreamService* streams,
                                       const audio::AudioDecoderTable* decoders,
                                       SharedPtr<AudioChunkCache> chunkCache) noexcept
    : allocator_(allocator), device_(device), mixer_(device.Mixer()), streams_(streams),
      decoders_(decoders), chunkCache_(Move(chunkCache)), records_(allocator),
      voiceOwners_(allocator), clips_(allocator), graphCaches_(allocator), graphWatches_(allocator),
      graphReplacing_(allocator), graphValueHolds_(allocator), scenes_(allocator),
      beats_(allocator), modulation_(allocator), signalBuses_(allocator),
      signalFollowers_(allocator), signalListeners_(allocator), graphPatches_(allocator),
      graphWaves_(allocator), graphWaveCounters_(allocator), graphWaveScratch_(allocator),
      graphCaptureDirectory_(allocator), voiceSpatializerSettings_(allocator),
      voiceEffects_(allocator), soundEffectPresets_(allocator), soundEffectChains_(allocator),
      emitters_(allocator), releasing_(allocator), detached_(allocator), deferred_(allocator),
      awaitingStart_(allocator), terminalScratch_(allocator), candidates_(allocator),
      groups_(allocator), groupScratch_(allocator), mixes_(allocator), overrides_(allocator),
      adjustments_(allocator), categoryScales_(allocator), categoryCache_(allocator),
      passive_(allocator), busEntries_(allocator), voiceBusRefs_(allocator),
      busModifiers_(allocator), loggedBusFallbacks_(allocator), busLinks_(allocator),
      chainOverrides_(allocator), presetUpdates_(allocator), releasingEffects_(allocator),
      keyWalk_(allocator), keyVisited_(allocator), convolutionCache_(allocator),
      reverbZones_(allocator), sceneReverbDefaults_(allocator) {
}

AudioDeviceContext::~AudioDeviceContext() noexcept {
    // 남은 그래프 인스턴스(믹서가 쥔 생성기)는 이 뒤에 사라진다 — patcher가 문맥을 부르지 않게
    // 한다(3.57.44절 f7d). Wave Writer는 남은 표본을 쓰고 파일을 닫는다(f7f).
    DetachGraphPatches();
    DetachGraphWaveWriters();
}

Result<void> AudioDeviceContext::Initialize(uint32 maxActiveVoices,
                                            audio::ReverbQuadBehavior reverbQuad) noexcept {
    const uint32 mixerVoices = mixer_.Config().maxVoices;
    const uint32 mixerClips = mixer_.Config().maxClips;
    if (!records_.TryResize(MaxPlaybacks) || !voiceOwners_.TryResize(mixerVoices) ||
        !clips_.TryReserve(mixerClips) || !releasing_.TryReserve(mixerVoices) ||
        !detached_.TryReserve(mixerVoices) || !candidates_.TryReserve(MaxPlaybacks) ||
        !groups_.TryResize(MaxActiveConcurrencyGroups) || !groupScratch_.TryReserve(MaxPlaybacks) ||
        !deferred_.TryReserve(MaxPlaybacks) || !awaitingStart_.TryReserve(MaxPlaybacks) ||
        !terminalScratch_.TryResize(TerminalBatch) || !scenes_.TryResize(MaxAudioScenes) ||
        !sceneReverbDefaults_.TryReserve(MaxAudioScenes) ||
        !emitters_.TryResize(MaxAudioEmitters) || !mixes_.TryReserve(MaxActiveMixes) ||
        !overrides_.TryReserve(MaxMixOverrides) ||
        !adjustments_.TryReserve(MaxActiveMixes * MaxMixAdjusters + MaxMixOverrides) ||
        !categoryScales_.TryReserve(MaxCategoryDistanceScales) ||
        !categoryCache_.TryReserve(MaxPlaybacks) || !passive_.TryReserve(MaxActiveMixes) ||
        !busEntries_.TryResize(mixer_.Config().maxBuses - 1) ||
        !voiceBusRefs_.TryResize(mixerVoices) || !busModifiers_.TryReserve(MaxBusModifiers) ||
        !loggedBusFallbacks_.TryReserve(MaxLoggedBusFallbacks) ||
        !busLinks_.TryReserve(mixer_.Config().maxBuses) ||
        !chainOverrides_.TryReserve(MaxBusChainOverrides) ||
        !presetUpdates_.TryReserve(MaxPresetUpdates) ||
        !graphWatches_.TryReserve(MaxGraphOutputWatches) ||
        !graphReplacing_.TryReserve(MaxPlaybacks) ||
        !releasingEffects_.TryReserve(mixer_.Config().maxEffects) ||
        !keyWalk_.TryReserve(mixer_.Config().maxBuses) ||
        !keyVisited_.TryResize(mixer_.Config().maxBuses) ||
        !reverbZones_.TryReserve(MaxReverbZones) ||
        !voiceSpatializerSettings_.TryResize(mixerVoices) ||
        !voiceEffects_.TryResize(mixerVoices) ||
        !soundEffectPresets_.TryReserve(MaxSoundEffectUpdates) ||
        !soundEffectChains_.TryReserve(MaxSoundEffectUpdates)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto transmit = SharedPtr<GraphTransmitTable>::TryMake(allocator_, allocator_);
    if (!transmit) {
        return Result<void>::Failure(transmit.Error());
    }

    if (auto initialized = transmit.Value()->Initialize(); !initialized) {
        return initialized;
    }

    graphTransmit_ = Move(transmit.Value());
    if (auto patches = InitializeGraphPatches(); !patches) {
        return patches;
    }

    auto beatClocks = SharedPtr<soundgraph::SoundGraphBeatClocks>::TryMake(allocator_);
    if (!beatClocks) {
        return Result<void>::Failure(beatClocks.Error());
    }

    graphBeatClocks_ = Move(beatClocks.Value());

    reverbQuad_ = reverbQuad;
    // 엔진 리버브 버스(3.48.3절 — 칸은 설정 수와 따로 하나 더 잡혀 있다).
    if (auto reverb = RegisterReverbReturn(); !reverb) {
        return reverb;
    }

    // 엔진 scene은 종료까지 산다(엔진 소유 재생 — 리스너 원점·항등 회전).
    scenes_[EngineSceneIndex].epoch = EngineSceneEpoch;

    for (uint32& owner : voiceOwners_) {
        owner = 0;
    }

    maxActiveVoices_ = maxActiveVoices;
    activeVoiceLimit_ = maxActiveVoices;
    beats_.Initialize(mixer_.Config().sampleRate);
    if (auto started = modulation_.Initialize(mixer_.Config().sampleRate); !started) {
        return started;
    }

    // 신호 버스 칸과 envelope follower hook(3.54.4절)이다.
    if (!signalBuses_.TryResize(audio::MaxSignalBuses) ||
        !signalFollowers_.TryResize(audio::MaxSignalBusFollowers)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    engine_audio_detail::ModulationSystem::FollowerHooks hooks;
    hooks.context = this;
    hooks.acquire = &AcquireFollowerHook;
    hooks.update = &UpdateFollowerHook;
    hooks.release = &ReleaseFollowerHook;
    hooks.value = &FollowerValueHook;
    modulation_.SetFollowerHooks(hooks);

    return Result<void>::Success();
}

void AudioDeviceContext::ApplyModulationCommands(ControlBatch& batch) noexcept {
    for (const engine_audio_detail::ModulationCommand& command : batch.modulationCommands) {
        modulation_.Apply(command);
    }

    modulation_.TakeMixCaptures(batch.modulationMixCaptures);
}

void AudioDeviceContext::Process(ControlBatch& batch) noexcept {
    const uint64 now = mixer_.CompletedMixFrame();
    minDistanceDelta_ = batch.concurrencyMinDistanceDelta;
    virtual_ = batch.virtualization;
    graph_ = batch.graph;
    // seed 흐름은 audio.graph.seed가 바뀌면 그 값에서 다시 시작한다(3.57.5절).
    if (graph_.seed != graphSeedBase_) {
        graphSeedBase_ = graph_.seed;
        graphSeedCounter_ = graph_.seed;
    }
    focus_ = batch.focus;
    focusInitializeOnFirstUpdate_ = batch.focusInitializeOnFirstUpdate;
    occlusion_ = batch.occlusion;
    voiceEffectsEnabled_ = batch.voiceEffects;
    userVolume_ = batch.userVolume;
    // 실효 voice 상한이다(3.50.9절 — 0은 정하지 않은 묶음(Drain)이라 이전 상한을 둔다). 내리면 다음
    // 배정에서 넘친 재생이 상한 밖 처리를 받는다(UE와 같다).
    if (batch.voiceLimit != 0) {
        activeVoiceLimit_ =
            batch.voiceLimit > maxActiveVoices_ ? maxActiveVoices_ : batch.voiceLimit;
    }
    ApplyAudition(batch);
    ApplySnapshots(batch);
    ApplyBusSettings(batch);
    reverbMultichannel_ = batch.reverbMultichannel;
    ApplyReverbZoneUpdates(batch);
    // 일시정지 전환을 미룬 Play 재시도 앞에 반영한다(일시정지되는 Deferred는 보내지 않고 놓는다
    // — 3.44.4절).
    UpdatePause(batch, now);
    RetryDeferred();
    // 수거를 먼저 한다(3.41.4절 — 이번 묶음에 끝난 voice가 배정의 상한 수에 들어가지 않게).
    CollectStarted(batch);
    CollectTerminals(batch);
    CollectSourceEnded(now);
    ReclaimVoices();
    ReclaimClips();
    // 믹스 명령을 먼저 적용하고 상태·조정을 갱신한다(UE UpdateSoundClassProperties가 parse 앞 —
    // 이번 묶음 수락 판정이 이번 묶음 분류 값을 본다, 3.43.8절).
    for (const ControlCommand& command : batch.commands) {
        if (IsMixCommand(command.type)) {
            ApplyMixCommand(command, now);
        }
    }

    // 모듈레이션 명령을 적용한다(3.53.5절 — 갱신 앞).
    modulation_.SetSettings(batch.modulation);
    // 모듈레이터가 걸린 값의 게시 ramp는 지난 묶음 간격이다(3.53.5절 — 계단 없이 꺾은선으로).
    if (haveLastProcessMixFrame_ && now > lastProcessMixFrame_) {
        const uint64 interval = now - lastProcessMixFrame_;
        modulationRampFrames_ = interval < audio::MaxParamRampFrames ? static_cast<uint32>(interval)
                                                                     : audio::MaxParamRampFrames;
    } else {
        modulationRampFrames_ = 0;
    }

    lastProcessMixFrame_ = now;
    haveLastProcessMixFrame_ = true;
    for (const engine_audio_detail::ModulationCommand& command : batch.modulationCommands) {
        modulation_.Apply(command);
    }

    // 박자 시계 묶음 앞(일정 기준 frame·게임 박자 명령 — 재생 수락·scene 제거보다 먼저).
    BeginBeats(batch);
    UpdateMixes(now);
    // 모듈레이터 갱신(UE ProcessModulators 순서 — 생성기 → 버스 → 믹스 → patch)이다. 재생·버스
    // 대상은 그 뒤에 이 값을 읽는다.
    modulation_.Update(now);
    // SoundGraph 모듈레이터 칸도 이 값을 쓴다(3.57.44절 f7c).
    UpdateGraphModulation();
    // 믹서가 더 보지 않는 그래프 신호 버스 링을 놓는다(3.57.44절 f7d).
    CollectGraphPatches();
    CollectSignalListeners();
    CollectGraphWaveWriters();
    for (ControlCommand& command : batch.commands) {
        switch (command.type) {
        case ControlCommandType::Play:
            ApplyPlay(command, batch);
            break;
        case ControlCommandType::Stop:
            ApplyStop(command, batch);
            break;
        case ControlCommandType::SetParameter:
            ApplySetParameter(command, now);
            break;
        case ControlCommandType::SetPlaybackPaused:
            ApplySetPlaybackPaused(command, batch, now);
            break;
        case ControlCommandType::SetPlaybackAttenuation:
            ApplySetPlaybackAttenuation(command, now);
            break;
        case ControlCommandType::FadePlayback:
            ApplyFadePlayback(command, batch, now);
            break;
        case ControlCommandType::RemoveScene:
            ApplyRemoveScene(command, batch);
            break;
        case ControlCommandType::RemoveEmitter:
            ApplyRemoveEmitter(command, batch);
            break;
        case ControlCommandType::SetOcclusion:
            ApplySetOcclusion(command, now);
            break;
        case ControlCommandType::PushMix:
        case ControlCommandType::PopMix:
        case ControlCommandType::ClearMix:
        case ControlCommandType::ClearAllMixes:
        case ControlCommandType::SetBaseMix:
        case ControlCommandType::SetMixCategoryOverride:
        case ControlCommandType::ClearMixCategoryOverride:
        case ControlCommandType::SetCategoryDistanceScale:
            // 위에서 이미 적용했다.
            break;
        case ControlCommandType::SetBusSend:
            ApplySetBusSend(command);
            break;
        case ControlCommandType::SetGraphParameter:
            ApplySetGraphParameter(command);
            break;
        case ControlCommandType::ReplaceGraph:
            ApplyReplaceGraph(command);
            break;
        case ControlCommandType::WatchGraphOutput:
        case ControlCommandType::UnwatchGraphOutput:
            ApplyGraphWatchCommand(command);
            break;
        case ControlCommandType::SetGraphProbes:
            ApplySetGraphProbes(command);
            break;
        case ControlCommandType::SetBusEffectChainOverride:
        case ControlCommandType::ClearBusEffectChainOverride:
            ApplyBusEffectChainOverride(command);
            break;
        case ControlCommandType::UpdateBusEffectPreset:
            ApplyUpdateBusEffectPreset(command);
            break;
        case ControlCommandType::UpdateSoundEffectPreset:
            ApplyUpdateSoundEffectPreset(command);
            break;
        case ControlCommandType::UpdateSoundEffectChain:
            ApplyUpdateSoundEffectChain(command);
            break;
        case ControlCommandType::SetModulationRouting:
            ApplySetModulationRouting(command);
            break;
        case ControlCommandType::StartSignalBus:
        case ControlCommandType::StopSignalBus:
        case ControlCommandType::SetSignalBusSend:
            ApplySignalBusCommand(command, batch);
            break;
        case ControlCommandType::ListenSignalBus:
        case ControlCommandType::ListenOutput:
            ApplyListen(command);
            break;
        case ControlCommandType::StartCapture:
            ApplyStartCapture(command, batch);
            break;
        case ControlCommandType::StopCapture:
            ApplyStopCapture();
            break;
        }
    }

    UpdateCategories(now);
    // 모듈레이션 대상 값(3.53.4절 — 값이 바뀐 재생만 다시 게시한다).
    UpdateModulationTargets();
    // 가상 재생은 검사 때만 갱신한다(UE FAudioVirtualLoop::UpdateFocusData — AVL 275–295).
    for (Record& record : records_) {
        if (record.state != RecordState::Inactive && record.state != RecordState::Virtual &&
            record.spatialized) {
            UpdateSpatial(record, now, false);
        }
    }

    // 리스너 영역·장치 리버브 선택·영역 효과 교체와 재생 안팎(3.48.5절 — 게임 명령 뒤, voice
    // 배정 앞이라 첫 라우팅·파라미터부터 영역 send·안팎 값이 맞다).
    UpdateReverbZones(now);
    UpdateInterior(now);

    if (!shuttingDown_) {
        // 박자 재생·명령 확정(3.52.4절 — voice 배정 앞이라 확정한 재생이 이번 묶음에 voice를
        // 받는다).
        beats_.CommitBatch(batch.beatEvents);
        // 크기 추정 앞이라 다 내린 재생이 무음 컬링(Inaudible)으로 끝나지 않는다.
        UpdateFades(batch, now);
        UpdateOcclusion(batch, now);
        UpdateEstimates(batch, now);
        UpdateVirtualization(batch, now);
        UpdateConcurrency(batch, now);
        UpdateWeights(now);
        AssignVoices(batch, now);
        // 확정 묶음에 voice를 받지 못한 박자 재생은 기한을 버린다(뒤에 voice를 받으면 바로 시작 —
        // 지난 기한을 늦은 명령으로 보내지 않게).
        for (Record& record : records_) {
            record.beatStartFrame = NoBeatStartFrame;
        }
        // passive 믹스는 배정 뒤에 본다(UE UpdatePassiveSoundMixModifiers — 다음 묶음
        // 반영, 3.43.7절).
        UpdatePassiveMixes(now);
        NotifyVirtualization(batch, now);
    }

    ApplyMasterGain(batch.masterGain);
    // 버스 테이블(참조 없는 버스 빼기·plan·칸 놓기·값)과 바뀐 라우팅을 낸다(3.45.8절).
    UpdateBuses();
    // 리버브 값을 게시하고, send 활성이 바뀌면 라우팅을 다시 내게 한다(3.48.3절).
    UpdateReverb(mixer_.CompletedMixFrame());
    // 진단 meter·캡처(3.49절).
    mixer_.SetBusMetering(batch.busMetering);
    FillDiagnostics(batch);
    FillInspection(batch, now);
    PublishRoutes();
    PublishParams(now);
    // Inline 서비스는 묶음마다 이 자리에서 링을 채운다(엔진 Inline 시험이 훅 없이 결정적
    // — 3.40.2절).
    if (streams_ != nullptr && streams_->Mode() == audio::AudioStreamServiceMode::Inline) {
        streams_->PumpAll();
    }

    EndBeats(batch);
    // 모듈레이션 조회 값·믹스 끝 통지(3.53.5절)다.
    modulation_.FillValues(batch.modulationValues, batch.modulationNames);
    modulation_.TakeMixEnded(batch.modulationMixEnded);
    modulation_.TakeMixCaptures(batch.modulationMixCaptures);
    // SoundGraph 출력 감시 값(3.57.44절 f7a1b)이다.
    FillGraphWatches(batch);
    FillGraphReplacements(batch);
    // Debug Log(3.57.44절 f7a2)다.
    for (ClipEntry& entry : clips_) {
        if (entry.graphServices) {
            DrainGraphLogs(entry);
        }
    }

    ReportGraphStreamFailures();

    // 게임 스레드가 원자값 없이 읽도록 사본을 묶음에 싣는다.
    batch.stats = Stats();
}

engine_audio_detail::BeatFrameContext AudioDeviceContext::BeatFrames() const noexcept {
    // 박자 시계(3.52.2절): mix frame 문맥은 명령을 만들기 직전(지금)에 읽는다.
    engine_audio_detail::BeatFrameContext frames;
    frames.completedMixFrame = mixer_.CompletedMixFrame();
    // 들리는 추정은 렌더 frame에서 아직 장치가 읽지 않은 링 블록을 뺀 값이다(소비 frame 누계는
    // underrun 무음·링 재생성으로 mix frame과 어긋난다 — AU10a2 리뷰).
    const audio::AudioOutputRing& ring = device_.Ring();
    const uint64 buffered =
        (ring.WrittenBlocks() - ring.ReadBlocks()) * mixer_.Config().blockFrames;
    frames.audibleMixFrame =
        frames.completedMixFrame > buffered ? frames.completedMixFrame - buffered : 0;
    frames.controlNanoseconds = platform::MonotonicNanoseconds();
    frames.blockFrames = mixer_.Config().blockFrames;
    frames.callbackFrames = device_.Info().format.callbackFrames;
    frames.lateCommands = mixer_.CountersSnapshot().lateCommands;
    frames.isScenePaused = [](void* context, uint32 scene, uint32 epoch) noexcept {
        const auto& self = *static_cast<const AudioDeviceContext*>(context);
        return scene < self.scenes_.Size() && self.scenes_[scene].epoch == epoch &&
               self.scenes_[scene].paused;
    };
    frames.sceneContext = const_cast<AudioDeviceContext*>(this);
    return frames;
}

void AudioDeviceContext::BeginBeats(ControlBatch& batch) noexcept {
    beatBatch_ = &batch;
    engine_audio_detail::BeatPlayHooks hooks;
    hooks.context = this;
    hooks.commit = [](void* context, uint32 slot, uint64 frame,
                      uint64 deadline) noexcept -> engine_audio_detail::BeatPlayDecision {
        return static_cast<AudioDeviceContext*>(context)->CommitBeatPlay(slot, frame, deadline);
    };
    hooks.cancel = [](void* context, uint32 slot) noexcept {
        static_cast<AudioDeviceContext*>(context)->CancelBeatPlay(slot);
    };
    beats_.BeginBatch(Span<const engine_audio_detail::BeatControlCommand>(
                          batch.beatCommands.Data(), batch.beatCommands.Size()),
                      BeatFrames(), hooks, batch.beatEvents);
    // 이 묶음에 만든 시계를 이 묶음의 재생 그래프가 찾게 한다(3.57.44절 f7e).
    PublishGraphBeatClocks();
}

void AudioDeviceContext::EndBeats(ControlBatch& batch) noexcept {
    beats_.EndBatch(BeatFrames(), batch.beatEvents, batch.beatClocks);
    PublishGraphBeatClocks();
    beatBatch_ = nullptr;
}

void AudioDeviceContext::PublishGraphBeatClocks() noexcept {
    static_assert(soundgraph::SoundGraphBeatClockSlots == MaxBeatClocks);
    static_assert(soundgraph::SoundGraphBeatClockNameBytes == MaxBeatClockNameBytes);
    if (!graphBeatClocks_) {
        return;
    }

    for (uint32 slot = 0; slot < MaxBeatClocks; ++slot) {
        engine_audio_detail::BeatClockView view;
        if (!beats_.ViewClock(slot, view)) {
            graphBeatClocks_->Clear(slot);
            continue;
        }

        soundgraph::SoundGraphBeatClockState state;
        state.generation = view.id.generation;
        state.running = view.running;
        state.timeline = *view.timeline;
        graphBeatClocks_->Publish(slot, view.scene, view.sceneEpoch, view.name, state);
    }
}

engine_audio_detail::BeatPlayDecision AudioDeviceContext::CommitBeatPlay(uint32 slot, uint64 frame,
                                                                         uint64 deadline) noexcept {
    const bool late = frame > deadline;
    using engine_audio_detail::BeatPlayDecision;
    Record& record = records_[slot];
    if (record.state != RecordState::BeatPending || beatBatch_ == nullptr) {
        return BeatPlayDecision::Ended;
    }

    // 멈춘 재생(scene pause의 비 UI 재생·재생별 pause)은 다음 경계로 미룬다(3.52.4·3.58.2절).
    if (record.paused) {
        return BeatPlayDecision::ReschedulePaused;
    }

    if (late && record.beatNotReady != PlayNotReadyPolicy::SkipToNow) {
        return BeatPlayDecision::RescheduleLate;
    }

    const SoundPlayable& playable = *record.sound.Get();
    const engine_audio_detail::SidecarStart start =
        chunkCache_ == nullptr
            ? engine_audio_detail::SidecarStart::Ready
            : engine_audio_detail::SidecarStartState(playable, record.startFrame, *chunkCache_);
    if (start == engine_audio_detail::SidecarStart::Failed) {
        // 읽기 실패는 기다려도 오지 않는다: 끝없이 미루지 않고 끝낸다(조용한 대체 금지).
        record.state = RecordState::Voiceless;
        ++stats_.failedPlays;
        EndVoiceless(slot, PlaybackEndReason::Failed, *beatBatch_);
        return BeatPlayDecision::Ended;
    }

    if (start == engine_audio_detail::SidecarStart::Pending) {
        if (record.beatNotReady == PlayNotReadyPolicy::FailIfNotReady) {
            record.state = RecordState::Voiceless;
            EndVoiceless(slot, PlaybackEndReason::NotReady, *beatBatch_);
            return BeatPlayDecision::Ended;
        }

        if (record.beatNotReady == PlayNotReadyPolicy::StartWhenReady) {
            return BeatPlayDecision::RescheduleNotReady;
        }

        // SkipToNow: 기한에 시작하고 밀린 frame을 건너뛴다(3.46.11절 startNow).
        record.startNow = true;
    }

    // 늦은 확정(SkipToNow만 여기 온다)은 늦은 만큼 원본 위치를 건너뛰어 박자 위상을
    // 맞춘다(3.52.2절).
    if (late) {
        const uint64 lateMixFrames = frame - deadline;
        // 확정 때의 실효 pitch만큼 원본이 빠르게 지나간다(pitch 2면 두 배를 건너뛴다).
        const double pitch = static_cast<double>(EffectivePitch(record, RecordNow(record, frame)));
        const uint64 skip = static_cast<uint64>(static_cast<double>(lateMixFrames) * pitch *
                                                playable.SampleRate() / mixer_.Config().sampleRate);
        uint64 position = uint64{record.startFrame} + skip;
        if (playable.looping) {
            const uint64 loopBegin = playable.loopEnd > playable.loopBegin ? playable.loopBegin : 0;
            const uint64 loopEnd =
                playable.loopEnd > playable.loopBegin ? playable.loopEnd : playable.FrameCount();
            if (position >= loopEnd && loopEnd > loopBegin) {
                position = loopBegin + (position - loopBegin) % (loopEnd - loopBegin);
            }
        } else if (position >= playable.FrameCount()) {
            record.state = RecordState::Voiceless;
            EndVoiceless(slot, PlaybackEndReason::NaturalEnd, *beatBatch_);
            return BeatPlayDecision::Ended;
        }

        record.startFrame = static_cast<uint32>(position);
        record.voiceStartFrame = record.startFrame;
        record.cursor = static_cast<double>(position);
    }

    record.state = RecordState::Voiceless;
    record.beatCommitted = true;
    record.beatStartFrame = frame;
    // 커서는 시작 frame에서 시작한다(확정 전에는 멈춰 있었다).
    record.cursorMixFrame = frame;
    record.playbackMixFrame = frame;
    RestartFadesAt(record, frame);
    FinishAccept(slot, *beatBatch_, mixer_.CompletedMixFrame());
    // 가상으로 시작했으면 기한 frame을 쓰지 않는다(실현 때 바로 시작).
    if (record.state == RecordState::Virtual) {
        record.beatStartFrame = NoBeatStartFrame;
    }

    return record.state == RecordState::Inactive ? BeatPlayDecision::Ended
                                                 : BeatPlayDecision::Started;
}

void AudioDeviceContext::CancelBeatPlay(uint32 slot) noexcept {
    Record& record = records_[slot];
    if (record.state != RecordState::BeatPending || beatBatch_ == nullptr) {
        return;
    }

    record.state = RecordState::Voiceless;
    EndVoiceless(slot, PlaybackEndReason::Stopped, *beatBatch_);
}

void AudioDeviceContext::EndWithoutVoice(uint32 slot, PlaybackEndReason reason,
                                         ControlBatch& batch) noexcept {
    // 확정 전 박자 재생이면 그 박자 명령을 Canceled로 끝낸다.
    if (records_[slot].state == RecordState::BeatPending) {
        beats_.CancelPlay(slot, batch.beatEvents);
        records_[slot].state = RecordState::Voiceless;
    }

    EndVoiceless(slot, reason, batch);
}

void AudioDeviceContext::StopAll(uint32 fadeFrames) noexcept {
    mixer_.StopAll(fadeFrames);
    RetryDeferred();
    // voice 없는 재생은 믹서가 모른다. 종료에서는 콜백을 부르지 않으므로 결과 없이
    // 비운다(그룹에서도 뺀다 — voice를 쥔 재생은 terminal에서 뺀다).
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        if (records_[slot].state == RecordState::Voiceless ||
            records_[slot].state == RecordState::Virtual ||
            records_[slot].state == RecordState::BeatPending) {
            LeaveConcurrencyGroups(slot, mixer_.CompletedMixFrame());
            ReleaseRecordModulation(records_[slot]);
            ReleaseRecordSignalSends(records_[slot]);
            records_[slot] = Record{};
        }
    }

    shuttingDown_ = true;
}

bool AudioDeviceContext::IsIdle() const noexcept {
    if (!releasing_.IsEmpty() || !detached_.IsEmpty()) {
        return false;
    }

    for (const Record& record : records_) {
        if (record.state != RecordState::Inactive) {
            return false;
        }
    }

    for (const ClipEntry& entry : clips_) {
        if (entry.registered || entry.draining) {
            return false;
        }
    }

    return true;
}

void AudioDeviceContext::Abandon() noexcept {
    // 믹서가 쥔 그래프 인스턴스는 장치와 함께 사라진다 — 그 patcher가 문맥을 부르지 않게 한다
    // (3.57.44절 f7d). Wave Writer는 남은 표본을 쓰고 파일을 닫는다(f7f).
    DetachGraphPatches();
    DetachGraphWaveWriters();
    // 장치가 닫혔고 디코드 서비스도 멈췄다. 그래프 인스턴스가 쥔 sidecar 참조와 청크를 캐시 종료
    // 전에 놓는다(3.60.4a절).
    mixer_.ReleaseGenerators();
    for (Record& record : records_) {
        ReleaseRecordModulation(record);
        ReleaseRecordSignalSends(record);
        record = Record{};
    }

    // voice 효과도 믹서와 함께 사라진다.
    for (VoiceEffectChain& held : voiceEffects_) {
        held = VoiceEffectChain{};
    }

    stats_.liveVoiceEffects = 0;

    // 신호 버스·follower 칸은 믹서와 함께 사라진다(3.54.4절). 게임이 쥔 듣기에는 더 오지 않는다.
    signalListeners_.Clear();
    for (SignalBusEntry& entry : signalBuses_) {
        entry = SignalBusEntry{};
    }

    for (SignalFollowerEntry& entry : signalFollowers_) {
        entry = SignalFollowerEntry{};
    }

    for (ClipEntry& entry : clips_) {
        ResetStream(entry);
        entry = ClipEntry{};
    }

    for (ControlScene& scene : scenes_) {
        scene = ControlScene{};
    }

    for (ControlEmitter& emitter : emitters_) {
        emitter = ControlEmitter{};
    }

    for (uint32& owner : voiceOwners_) {
        owner = 0;
    }

    // 버스 칸·효과는 믹서와 함께 사라진다(3.45.8·3.47.6절 — 재정의·프리셋 갱신 테이블은 게임 의도라
    // 남긴다).
    for (BusEntry& entry : busEntries_) {
        ReleaseBusModulation(entry.modulation);
        entry = BusEntry{};
    }

    masterEffects_ = BusEffectState{};
    releasingEffects_.Clear();
    liveEffects_ = 0;
    convolutionEffects_ = 0;
    convolutionPartitions_ = 0;
    // 리버브 목표는 게임 의도라 남기고, 다시 열면 새 ReverbReturn에 적용한다(3.48.3절).
    reverbReturnRef_ = MixBusRef{};
    reverbEntry_ = NoBusEntry;
    // 장치가 멈춘 뒤라 RT가 캡처 버퍼를 보지 않는다(3.49.4절).
    captureBuffer_ = SharedPtr<AudioCaptureBuffer>{};
    captureStopping_ = false;
    captureStopSamples_ = 0;
    reverbPublishedValid_ = false;
    reverbActive_ = false;

    for (VoiceBusRefs& refs : voiceBusRefs_) {
        refs = VoiceBusRefs{};
    }

    releasing_.Clear();
    detached_.Clear();
    deferred_.Clear();
    awaitingStart_.Clear();
    for (ConcurrencyGroupState& group : groups_) {
        group = ConcurrencyGroupState{};
    }
}

AudioControlStats AudioDeviceContext::Stats() const noexcept {
    AudioControlStats stats = StatsWithoutStreams();
    stats.activeStreams = streams_ != nullptr ? streams_->AcquiredSlots() : 0u;
    stats.activeWideStreams = streams_ != nullptr ? streams_->AcquiredWideSlots() : 0u;
    stats.beatClocks = beats_.ClockCount();
    stats.controlModulators = modulation_.LiveModulators();
    stats.controlMixes = modulation_.LiveMixes();
    stats.movingControlMixes = modulation_.MovingMixes();
    stats.modulationDropped = modulation_.Dropped() + modulationRoutingDropped_;
    stats.graphTransmitRejected = graphTransmit_ ? graphTransmit_->Rejected() : 0u;
    FillGraphPatchStats(stats);
    FillGraphWaveStats(stats);
    for (const SignalBusEntry& entry : signalBuses_) {
        stats.signalBuses += entry.refs != 0 ? 1u : 0u;
    }

    for (const SignalFollowerEntry& entry : signalFollowers_) {
        stats.signalBusFollowers += entry.used ? 1u : 0u;
    }

    for (const Record& record : records_) {
        stats.signalBusVoices += record.state != RecordState::Inactive && record.sound.IsValid() &&
                                         record.sound.Get()->signalSource
                                     ? 1u
                                     : 0u;
        stats.generatorVoices += record.state != RecordState::Inactive && record.sound.IsValid() &&
                                         record.sound.Get()->generator
                                     ? 1u
                                     : 0u;
        stats.graphVoices +=
            record.state != RecordState::Inactive && record.graphInstance != nullptr ? 1u : 0u;
    }

    // SoundGraph 인스턴스(생성기 clip 칸 — 3.57.13절).
    uint64 graphBlocks = 0;
    uint64 graphNanoseconds = 0;
    uint64 graphMaxNanoseconds = 0;
    for (const ClipEntry& entry : clips_) {
        if (!entry.registered || entry.graphGenerator == nullptr) {
            continue;
        }

        entry.graphGenerator->CollectRetired();
        entry.graph->CollectProbes();
        stats.graphInstances += entry.graphGenerator->LiveInstances();
        stats.graphInstanceBytes += entry.graph->ArenaBytes();
        graphBlocks += entry.graphGenerator->RenderedBlocks();
        graphNanoseconds += entry.graphGenerator->BlockNanoseconds();
        const uint64 peak = entry.graphGenerator->MaxBlockNanoseconds();
        graphMaxNanoseconds = peak > graphMaxNanoseconds ? peak : graphMaxNanoseconds;
    }

    stats.graphBlockMicroseconds = graphBlocks != 0 ? static_cast<double>(graphNanoseconds) /
                                                          static_cast<double>(graphBlocks) /
                                                          GraphNanosecondsPerMicrosecond
                                                    : 0.0;
    stats.graphBlockMaxMicroseconds =
        static_cast<double>(graphMaxNanoseconds) / GraphNanosecondsPerMicrosecond;

    stats.graphClipStarvedFrames =
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&graphStreamCounters_.starvedFrames);
    stats.graphClipStreamFailures =
        platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&graphStreamCounters_.failures);

    stats.signalBusDropped = signalBusDropped_;
    stats.signalBusChannelMismatches = signalBusChannelMismatches_;
    // 공간화(3.55.5절): 현재값·stale은 믹서 계수, 대체·무시는 제어 쪽 누계다.
    const audio::AudioMixerCounters counters = mixer_.CountersSnapshot();
    stats.spatializerVoices = static_cast<uint32>(counters.spatializerVoices);
    stats.ambisonicVoices = static_cast<uint32>(counters.ambisonicVoices);
    stats.ambisonicBuses = static_cast<uint32>(counters.ambisonicBuses);
    stats.spatialParamsStale = counters.spatialParamsStale;
    stats.spatializerFallbacks = spatializerFallbacks_;
    stats.ambisonicsIgnored = ambisonicsIgnored_;
    stats.modulationNonFinite = modulation_.NonFinite();
    stats.beatCommandsPending = beats_.PendingCount();
    stats.beatReschedules = beats_.Reschedules();
    stats.beatEventsDeferred = beats_.DeferredEvents();
    stats.beatEventsDropped = beats_.DroppedEvents();
    return stats;
}

AudioControlStats AudioDeviceContext::StatsWithoutStreams() const noexcept {
    AudioControlStats stats = stats_;
    stats.effectiveVoiceLimit = activeVoiceLimit_;
    stats.activeVoices = 0;
    stats.stoppingVoices = static_cast<uint32>(detached_.Size());
    stats.voicelessPlaybacks = 0;
    stats.virtualPlaybacks = 0;
    for (const Record& record : records_) {
        if (record.state == RecordState::Voiceless) {
            ++stats.voicelessPlaybacks;
        } else if (record.state == RecordState::BeatPending) {
            ++stats.beatPendingPlays;
        } else if (record.state == RecordState::Virtual) {
            ++stats.virtualPlaybacks;
        } else if (record.state != RecordState::Inactive) {
            if (record.stopRequested || record.sourceEnded) {
                ++stats.stoppingVoices;
            } else {
                ++stats.activeVoices;
            }
        }

        if (record.state != RecordState::Inactive && record.paused) {
            ++stats.pausedPlaybacks;
        }

        if (record.state != RecordState::Inactive && record.manualPaused) {
            ++stats.manualPausedPlaybacks;
        }

        if (record.sourceEnded) {
            ++stats.tailPlaybacks;
        }

        // 리버브 send를 실은 재생(3.48.3절)이다.
        if (record.state == RecordState::Submitted && record.reverbSend) {
            ++stats.reverbSends;
        }
    }

    stats.releasingVoices = static_cast<uint32>(releasing_.Size());
    stats.pendingDeferred = static_cast<uint32>(deferred_.Size());
    stats.registeredClips = 0;
    for (const ClipEntry& entry : clips_) {
        if (entry.registered) {
            ++stats.registeredClips;
        }
    }

    return stats;
}

void AudioDeviceContext::RetryDeferred() noexcept {
    usize submitted = 0;
    while (submitted < deferred_.Size()) {
        const uint32 slot = deferred_[submitted];
        if (!TrySubmitPlay(slot)) {
            break;
        }

        ++submitted;
    }

    if (submitted != 0) {
        (void)deferred_.TryRemoveAt(0, submitted);
    }
}

void AudioDeviceContext::ApplyPlay(ControlCommand& command, ControlBatch& batch) noexcept {
    const uint32 slot = command.handle.slot;
    ROCKS_ASSERT(slot < records_.Size());
    Record& record = records_[slot];
    // 게임은 Ended를 받은 슬롯만 다시 쓴다(Ended는 기록을 비운 뒤에 나간다).
    ROCKS_ASSERT(record.state == RecordState::Inactive);
    const SoundPlayable& playable = *command.sound.Get();
    // 보내는 사이에 scene·emitter가 사라졌으면 소리 없이 끝낸다(게임은 죽은 scene에 재생을 보내지
    // 않지만, 같은 묶음 안의 해제 순서를 지킨다).
    if (command.scene >= scenes_.Size() || scenes_[command.scene].epoch != command.sceneEpoch) {
        Emit(batch, command.handle, PlaybackEventKind::Ended, PlaybackEndReason::SceneRemoved,
             audio::UnsetMixFrame);
        return;
    }

    if (command.placement == PlayPlacement::Emitter &&
        (command.emitter.slot >= emitters_.Size() ||
         emitters_[command.emitter.slot].generation != command.emitter.generation)) {
        Emit(batch, command.handle, PlaybackEventKind::Ended, PlaybackEndReason::EmitterRemoved,
             audio::UnsetMixFrame);
        return;
    }

    if (shuttingDown_) {
        Emit(batch, command.handle, PlaybackEventKind::Ended, PlaybackEndReason::ShuttingDown,
             audio::UnsetMixFrame);
        return;
    }

    // voice는 아직 잡지 않는다(묶음 끝 AssignVoices — 3.41.1절).
    const uint64 now = mixer_.CompletedMixFrame();
    record.generation = command.handle.generation;
    record.sound = Move(command.sound);
    record.attenuation = Move(command.attenuation);
    record.silenced = audition_.Silences(playable.asset);
    if (voiceEffectsEnabled_) {
        record.soundEffects = Move(command.soundEffects);
        record.soundEffectSerial = command.effectSerial;
    }

    // fade-in은 0에서 옵션 volume까지의 사용자 ramp다(3.35.6절).
    if (command.fadeInFrames != 0) {
        record.volume.StartFrom(0.0f, command.volume, now, command.fadeInFrames);
    } else {
        record.volume.Set(command.volume);
    }

    BeginFadeIn(record, command, now);
    record.notifiedVirtual = false;
    record.pitch.Set(command.pitch);
    record.resume.Set(1.0f);
    record.scene = command.scene;
    record.sceneEpoch = command.sceneEpoch;
    record.placement = command.placement;
    record.position = command.position;
    record.rotation = command.rotation;
    record.emitter = command.emitter;
    record.priority = command.priority;
    // 감쇠 경로가 없는 재생의 실효 우선순위는 사운드 값 그대로다(3.42.4절).
    record.voicePriority = command.priority;
    record.concurrencyPriority = command.priority;
    record.focusFactor = 1.0f;
    record.focusInitialized = false;
    record.focusMixFrame = now;
    record.focus = FocusScales{};
    // 분류(3.43.2절): 수락 판정(짧은 소리·가상·동시 발음)도 이번 묶음 분류 값을 본다.
    record.category = Move(command.category);
    record.categoryValues = ComputeCategory(record.category.Get(), now);
    // 모듈레이션 대상(3.53.4절 — 수락 판정이 이번 값을 본다).
    record.hasPlaybackModulation = command.hasModulation;
    record.playbackModulation = Move(command.modulation);
    AcquireRecordModulation(record);
    // 신호 send(3.54.4절): 사운드 send와 재생 단위 재정의를 합쳐 버스 칸을 잡는다.
    record.signalOverrideCount = command.signalSendCount;
    for (uint32 index = 0; index < command.signalSendCount; ++index) {
        record.signalOverrides[index] = command.signalSends[index];
    }

    ResolveRecordSignalSends(record);
    record.optionAlwaysPlay = command.alwaysPlay;
    record.optionUiSound = command.isUiSound;
    record.alwaysPlay = command.alwaysPlay || record.categoryValues.alwaysPlay;
    record.isUiSound = command.isUiSound || record.categoryValues.isUiSound;
    record.subtitled = command.subtitled;
    record.subtitlesNoted = false;
    record.reverb = command.reverb;
    record.reverbSend = false;
    // 일시정지된 scene의 UI 아닌 재생과 startPaused 재생은 시계가 멈춘 채 연다(3.44.2·3.58.2절).
    record.scenePaused = scenes_[command.scene].paused && !record.isUiSound;
    record.manualPaused = command.paused;
    record.paused = record.scenePaused || record.manualPaused;
    record.pauseStartMixFrame = now;
    record.voicePaused = false;
    record.cursorUnread = 0;
    record.playbackLowPass = command.lowPassFrequency;
    record.playbackHighPass = command.highPassFrequency;
    record.hasOcclusionInterval = command.hasOcclusionInterval;
    record.occlusionInterval = command.occlusionInterval;
    // 재생 단위 버스 send(UE PendingSubmixSends — 3.45.7절)다.
    record.busOverrideCount = command.busSendCount;
    for (uint32 index = 0; index < command.busSendCount; ++index) {
        record.busOverrides[index] = command.busSends[index];
    }

    record.route = audio::AudioVoiceRoute{};
    record.routeDirty = false;
    record.distanceSends = false;
    record.routeWarned = false;
    record.everAssigned = false;
    record.occlusionPending = false;
    record.occlusionChecked = false;
    record.occluded = false;
    record.occlusionSequence = 0;
    record.occlusionCheckFrame = now;
    record.occlusionVolume.Set(1.0f);
    record.occlusionFilter.Set(MaxAttenuationFilterFrequency);
    // Play2D(NonSpatial)는 감쇠가 있어도 2D다(UE PlaySound2D). 위치 재생에 감쇠가 없으면 2D다.
    const SoundAttenuation* attenuation = AttenuationOf(record);
    record.spatialized = command.placement != PlayPlacement::NonSpatial && attenuation != nullptr;
    record.spatial = SpatialParams{};
    if (record.spatialized) {
        UpdateSpatial(record, now, true);
        // 게임 쪽 첫 검사 결과는 보간 없이 바로 쓴다(UE 첫 검사 — ActiveSound.cpp:1600–1615).
        if (command.occlusionChecked && attenuation->enableOcclusion && !occlusion_.disabled) {
            ApplyOcclusionResult(record, command.occluded, now, true);
        }
    }

    record.started = false;
    record.everStarted = false;
    record.paramsDirty = false;
    record.pendingStopFade = NoPendingStop;
    record.stopRequested = false;
    record.stopReason = PlaybackEndReason::Stopped;
    record.stopFade = NoPendingStop;
    record.resumePending = false;
    record.sequence = ++nextSequence_;
    // 자막이 있으면 voice를 잃어도 끝까지 진행한다. 생성기 원본은 끝을 생성기만 알아서 voice 없이는
    // 끝나지 않으므로 뺀다(3.59.3절).
    record.remainActive = command.remainActiveIfDropped ||
                          (command.subtitled && record.sound.Get()->generator.Get() == nullptr);
    record.startNow = command.startNow;
    record.startFrame = command.startFrame;
    record.voiceStartFrame = command.startFrame;
    record.graphSeed = command.hasGraphSeed ? command.graphSeed : graphSeedCounter_++;
    record.graphInstance = nullptr;
    record.graphReplacement = SoundSourceRef{};
    record.graphProbes.Reset();
    record.rejectedGraph.Reset();
    record.cursor = static_cast<double>(command.startFrame);
    record.cursorMixFrame = now;
    record.cursorRunning = true;
    record.playbackTime = 0.0;
    record.playbackMixFrame = now;
    record.voicedTime = 0.0;
    record.linkCount = 0;
    record.concurrencyScale = 1.0f;
    record.stealing = false;
    record.state = RecordState::Voiceless;
    record.owner = command.owner;
    record.concurrencyCount = command.concurrencyCount;
    for (uint32 index = 0; index < command.concurrencyCount; ++index) {
        record.concurrency[index] = command.concurrency[index];
    }

    if (command.hasBeat) {
        // 박자 재생: 남은 수락 판정(가청·가상화·동시 발음)은 확정 때 한다(3.52.4절).
        record.state = RecordState::BeatPending;
        record.beatNotReady = command.beatNotReady;
        if (!beats_.QueuePlay(slot, command.beatClock, command.beatCommand, command.beatBoundary,
                              batch.beatEvents)) {
            record.state = RecordState::Voiceless;
            ++stats_.failedPlays;
            EndVoiceless(slot, PlaybackEndReason::Failed, batch);
        }

        return;
    }

    FinishAccept(slot, batch, now);
}

void AudioDeviceContext::FinishAccept(uint32 slot, ControlBatch& batch, uint64 now) noexcept {
    Record& record = records_[slot];
    const SoundPlayable& playable = *record.sound.Get();
    // 가청 거리 밖의 짧은 one-shot은 만들지 않는다(UE au.SoundDistanceOptimizationLength
    // — 3.41.1절).
    const uint64 shortFrames = static_cast<uint64>(playable.SampleRate()) * ShortSoundSeconds;
    if (!playable.looping && playable.FrameCount() <= shortFrames && !IsAudible(record, true)) {
        ++stats_.inaudibleEnds;
        EndVoiceless(slot, PlaybackEndReason::Inaudible, batch);
        return;
    }

    // 가청 거리 밖의 가상화 가능한 loop는 voice 없이 가상으로 시작한다(UE AD 5387–5400 — 동시
    // 발음은 실현 때 본다, 3.41.3절).
    if (IsVirtualizable(record) && !IsAudible(record)) {
        EnterVirtual(slot, now);
        return;
    }

    // 동시 발음 그룹(3.41.2절): 하나라도 거부하면 시작하지 못한다(Ended(Concurrency)). 가상화
    // 가능한 loop는 거부 대신 가상으로 둔다(UE AD 5412–5432).
    if (record.concurrencyCount != 0) {
        const ConcurrencyOutcome outcome = EvaluateConcurrency(slot, batch, now, false);
        if (outcome == ConcurrencyOutcome::Rejected && IsVirtualizable(record)) {
            ++stats_.concurrencyRejects;
            EnterVirtual(slot, now);
        } else if (outcome == ConcurrencyOutcome::Rejected) {
            ++stats_.concurrencyRejects;
            EndVoiceless(slot, PlaybackEndReason::Concurrency, batch);
        } else if (outcome == ConcurrencyOutcome::TableFull) {
            ++stats_.failedPlays;
            EndVoiceless(slot, PlaybackEndReason::Failed, batch);
        }
    }
}

void AudioDeviceContext::ApplyStop(const ControlCommand& command, ControlBatch& batch) noexcept {
    Record* record = FindRecord(command.handle);
    if (record == nullptr) {
        return;
    }

    // 박자 재생 준비 실패: 확정 전이면 Ended(Failed)로 끝내고, 이미 확정됐으면 스트림 쪽이 실패를
    // 낸다(3.52.4절).
    if (command.beatTicketFailed) {
        if (record->state == RecordState::BeatPending) {
            ++stats_.failedPlays;
            EndWithoutVoice(command.handle.slot, PlaybackEndReason::Failed, batch);
        }

        return;
    }

    // voice가 없으면 믹서를 부르지 않고 바로 끝낸다(3.41.4절).
    if (record->state == RecordState::Voiceless || record->state == RecordState::Virtual ||
        record->state == RecordState::BeatPending) {
        EndWithoutVoice(command.handle.slot, PlaybackEndReason::Stopped, batch);
        return;
    }

    // 사용자의 정지는 꼬리를 남긴다(UE). 이미 멈춘 재생을 다시 멈추면 꼬리도 자른다.
    RequestStop(*record, command.fadeFrames, PlaybackEndReason::Stopped,
                record->stopRequested ? audio::AudioStopTail::Cut : audio::AudioStopTail::Play);
}

void AudioDeviceContext::ApplySetParameter(const ControlCommand& command, uint64 now) noexcept {
    Record* record = FindRecord(command.handle);
    if (record == nullptr) {
        return;
    }

    // 재생 LPF·HPF는 바로 바뀐다(UE SetLowPassFilterFrequency — 3.43.1절).
    if (command.parameter == PlaybackParameter::LowPassFrequency) {
        record->playbackLowPass = command.value;
        record->paramsDirty = true;
        return;
    }

    if (command.parameter == PlaybackParameter::HighPassFrequency) {
        record->playbackHighPass = command.value;
        record->paramsDirty = true;
        return;
    }

    // 지금 값에서 새 목표로 ramp한다(진행 중 ramp는 그 자리에서 이어 받는다). 게시는
    // PublishParams가 묶음마다 한다 — 믹서 gain이 하나뿐이라 시각 명령 ramp는 공간 갱신이 덮기
    // 때문이다(3.35.6절).
    // 고정 rate 생성기(마이크 입력 — 3.57.45.4절)는 pitch를 무시한다. 재생 뒤 바꾼 값도 알린다.
    if (command.parameter == PlaybackParameter::Pitch && command.value != 1.0f) {
        const SoundPlayable& playable = *record->sound.Get();
        if (playable.generator && playable.generator->FixedRate()) {
            Log::Warning(LogAudioDevice,
                         "Sound generator plays at a fixed rate; pitch {Pitch} is ignored",
                         command.value);
        }
    }

    ValueRamp& ramp =
        command.parameter == PlaybackParameter::Volume ? record->volume : record->pitch;
    // 확정 전 박자 재생은 소리가 없어 ramp할 것이 없다. fade-in은 목표만 바꾼다.
    if (record->state == RecordState::BeatPending) {
        if (ramp.frames == 0) {
            ramp.Set(command.value);
        } else {
            ramp.target = command.value;
        }

        return;
    }

    // 일시정지 중이면 멈춘 시각에서 걸고, 풀린 뒤 진행한다(3.44.3절).
    const uint64 at = RecordNow(*record, now);
    ramp.StartFrom(ramp.At(at), command.value, at, command.rampFrames);
    record->paramsDirty = true;
}

void AudioDeviceContext::ApplySnapshots(const ControlBatch& batch) noexcept {
    for (ControlScene& scene : scenes_) {
        scene.listenerJumped = false;
        scene.pauseChanged = false;
    }

    const double force = static_cast<double>(virtual_.forceUpdateDistance);
    for (const SceneUpdate& update : batch.scenes) {
        if (update.index < scenes_.Size()) {
            ControlScene& scene = scenes_[update.index];
            // 리스너나 거리를 재는 자리가 forceUpdateDistance보다 많이 움직이면 가상 재생을 바로
            // 검사한다(UE AVL 451–456, 3.64.5절).
            const auto jumped = [force](const Vec3d& from, const Vec3d& to) noexcept {
                return (to - from).LengthSquared() > force * force;
            };
            scene.listenerJumped =
                jumped(scene.listener.position, update.listener.position) ||
                jumped(scene.listener.DistancePosition(), update.listener.DistancePosition());
            // 새 World가 받은 칸은 일시정지 아님에서 연다(3.44.1절).
            const bool wasPaused = scene.epoch == update.epoch && scene.paused;
            scene.pauseChanged = scene.pauseChanged || wasPaused != update.paused;
            scene.paused = update.paused;
            scene.epoch = update.epoch;
            scene.listener = update.listener;
            scene.listenerSet = update.listenerSet;
        }
    }

    for (const EmitterUpdate& update : batch.emitters) {
        if (update.emitter.slot < emitters_.Size()) {
            ControlEmitter& emitter = emitters_[update.emitter.slot];
            emitter.generation = update.emitter.generation;
            emitter.position = update.position;
            emitter.rotation = update.rotation;
        }
    }
}

void AudioDeviceContext::ApplyRemoveScene(const ControlCommand& command,
                                          ControlBatch& batch) noexcept {
    if (command.scene >= scenes_.Size()) {
        return;
    }

    // 같은 묶음에서 그 칸을 새 World가 받았으면(스냅숏이 새 epoch를 먼저 적용) 칸은 두고 옛 재생만
    // 끝낸다.
    if (scenes_[command.scene].epoch == command.sceneEpoch) {
        scenes_[command.scene] = ControlScene{};
    }

    // 그 scene의 박자 시계를 지운다(대기 명령은 Canceled — 3.52.3절).
    beats_.RemoveScene(command.scene, command.sceneEpoch, batch.beatEvents);

    RemoveReverbZonesOf(command.scene, command.sceneEpoch);

    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        if (record.state == RecordState::Inactive || record.scene != command.scene ||
            record.sceneEpoch != command.sceneEpoch) {
            continue;
        }

        if (record.state == RecordState::Voiceless || record.state == RecordState::Virtual ||
            record.state == RecordState::BeatPending) {
            EndWithoutVoice(slot, PlaybackEndReason::SceneRemoved, batch);
        } else {
            RequestStop(record, SceneRemoveFadeFrames, PlaybackEndReason::SceneRemoved);
        }
    }

    // 가상이 된 재생에서 떼어 낸 voice(steal fade 중 포함)도 그 World와 함께 짧게 끊는다.
    for (DetachedVoice& detached : detached_) {
        if (detached.scene != command.scene || detached.sceneEpoch != command.sceneEpoch) {
            continue;
        }

        // 정지 꼬리 동안 다시 게시할 값은 fader를 곱한 마지막 값이다(일시정지 전환이 감쇠 전
        // gain을 내지 않게).
        if (detached.fading) {
            detached.params.outputGain *= detached.fader.At(mixer_.CompletedMixFrame());
        }

        detached.fading = false;
        if (detached.stopFade > SceneRemoveFadeFrames) {
            detached.stopFade = SceneRemoveFadeFrames;
            (void)mixer_.RequestStop(detached.voice, SceneRemoveFadeFrames,
                                     audio::AudioStopTail::Cut);
        }
    }
}

void AudioDeviceContext::ApplyRemoveEmitter(const ControlCommand& command,
                                            ControlBatch& batch) noexcept {
    const AudioEmitterId id = command.emitter;
    if (id.slot >= emitters_.Size()) {
        return;
    }

    if (emitters_[id.slot].generation == id.generation) {
        emitters_[id.slot] = ControlEmitter{};
    }

    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        Record& record = records_[slot];
        if (record.state == RecordState::Inactive || record.placement != PlayPlacement::Emitter ||
            record.emitter.slot != id.slot || record.emitter.generation != id.generation) {
            continue;
        }

        if (record.state == RecordState::Voiceless || record.state == RecordState::Virtual ||
            record.state == RecordState::BeatPending) {
            EndWithoutVoice(slot, PlaybackEndReason::EmitterRemoved, batch);
        } else {
            RequestStop(record, audio::DefaultStopFadeFrames, PlaybackEndReason::EmitterRemoved);
        }
    }
}

const SoundAttenuation* AudioDeviceContext::AttenuationOf(const Record& record) noexcept {
    return EffectiveAttenuation(record.attenuation, *record.sound.Get());
}

void AudioDeviceContext::ApplySetPlaybackAttenuation(ControlCommand& command, uint64 now) noexcept {
    Record* record = FindRecord(command.handle);
    // 공간 여부는 시작할 때 정해진다. 돌아갈 감쇠가 없으면 지금 값을 둔다(3.63.5절).
    if (record == nullptr || !record->spatialized ||
        EffectiveAttenuation(command.attenuation, *record->sound.Get()) == nullptr) {
        return;
    }

    record->attenuation = Move(command.attenuation);
    if (!AttenuationOf(*record)->enableOcclusion) {
        // 늦은 차폐 응답이 푼 값을 되돌리지 않게 대기도 지운다.
        record->occlusionPending = false;
        ApplyOcclusionResult(*record, false, now, true);
    }

    // 가상 재생은 가청 거리가 바뀌었을 수 있으므로 이번 묶음에 다시 본다.
    if (record->state == RecordState::Virtual) {
        record->virtualCheckFrame = now;
    }

    // 공간 값은 이번 묶음의 공간 갱신이 다시 구한다. 버스·리버브 send는 라우팅으로 낸다.
    record->routeDirty = true;
}

void AudioDeviceContext::UpdateSpatial(Record& record, uint64 now, bool accepting) noexcept {
    const SoundPlayable& playable = *record.sound.Get();
    const SoundAttenuation& attenuation = *AttenuationOf(record);
    const ControlScene& scene = scenes_[record.scene];
    if (record.placement == PlayPlacement::Emitter) {
        const ControlEmitter& emitter = emitters_[record.emitter.slot];
        // emitter가 사라졌으면 마지막 위치를 그대로 쓴다(재생은 RemoveEmitter가 끝낸다).
        if (emitter.generation == record.emitter.generation) {
            record.position = emitter.position;
            record.rotation = emitter.rotation;
        }
    }

    // 1) 우선순위 거리 감쇠(UE AS 2080–2103 — 모양 반경을 빼지 않은 거리).
    const float listenerDistance =
        static_cast<float>((record.position - scene.listener.DistancePosition()).Length());
    record.listenerDistance = listenerDistance;
    const float attenuated =
        record.priority * PriorityAttenuationScale(attenuation, listenerDistance);
    const auto factorNow = [&]() noexcept {
        return FocusFactor(
            attenuation, focus_,
            FocusAzimuthDegrees(scene.listener.position, scene.listener.rotation, record.position));
    };

    // 2) focus(UE AS 2105–2130). 수락 때는 계수를 spatialize·focus일 때만 계산하고
    // Priority·Distance 배수는 그 계수로 늘 정한다(UE AD 6279·6293–6309·6745–6750 — Volume은 아직
    // 적용하지 않는다). 갱신 블록이 돌지 않는 감쇠(spatialize·focus 둘 다 꺼짐)는 수락 때 배수를
    // 그대로 두고 H = 1이다.
    if (accepting) {
        const float factor =
            attenuation.spatialize && attenuation.enableListenerFocus ? factorNow() : 1.0f;
        record.focus = ComputeFocusScales(attenuation, focus_, factor);
        record.focus.volume = 1.0f;
        record.voicePriority = math::Clamp(attenuated, 0.0f, MaxSoundPriority);
        record.concurrencyPriority =
            math::Clamp(record.focus.priority, 0.0f, MaxSoundPriority) * record.priority;
    } else if (attenuation.spatialize || attenuation.enableListenerFocus) {
        const float target = factorNow();
        // focus 보간은 record 시계다(일시정지 중 멈춤 — 3.44.3절).
        const uint64 at = RecordNow(record, now);
        if (attenuation.enableFocusInterpolation &&
            (record.focusInitialized || !focusInitializeOnFirstUpdate_)) {
            const double seconds = static_cast<double>(at - record.focusMixFrame) /
                                   static_cast<double>(mixer_.Config().sampleRate);
            record.focusFactor = InterpolateFocusFactor(
                record.focusFactor, target, static_cast<float>(seconds),
                attenuation.focusAttackInterpSpeed, attenuation.focusReleaseInterpSpeed);
        } else {
            record.focusFactor = target;
        }

        record.focusInitialized = true;
        record.focusMixFrame = at;
        record.focus = attenuation.enableListenerFocus
                           ? ComputeFocusScales(attenuation, focus_, record.focusFactor)
                           : FocusScales{};
        // UE PriorityHighest(AS 1073·2117–2122): 1에서 시작해 focus 배수 전의 P × pa로 올라간다.
        const float highest = math::Max(1.0f, attenuated);
        record.voicePriority =
            math::Clamp(attenuated * record.focus.priority, 0.0f, MaxSoundPriority);
        record.concurrencyPriority =
            math::Clamp(highest * record.focus.priority, 0.0f, MaxSoundPriority) * record.priority;
    } else {
        // 블록이 돌지 않으면 배수는 기본값 1이고 PriorityHighest는 1이다(UE FocusDataToApply —
        // ActiveSound.cpp:2052–2053·2318).
        record.focus = FocusScales{};
        record.voicePriority = math::Clamp(attenuated, 0.0f, MaxSoundPriority);
        record.concurrencyPriority = record.priority;
    }

    // 3) 거리 감쇠·공기 흡수·패닝(UE AS 2135–2156·2257–2276). 거리 배수에 분류 감쇠 배수가 곱해진다
    // (가청 판정에는 들어가지 않는다 — 3.43.6절).
    record.spatial =
        ComputeSpatialParams(attenuation, playable.ChannelCount(), scene.listener.position,
                             scene.listener.rotation, record.position, record.rotation,
                             record.focus.distance * record.categoryValues.distanceScale,
                             scene.listener.attenuationPosition);
    record.paramsDirty = true;
}

void AudioDeviceContext::ApplyMasterGain(float gain) noexcept {
    if (gain == masterGain_ && masterGainSent_) {
        return;
    }

    auto made = mixer_.MakeSetMasterGain(audio::ImmediateMixFrame, gain,
                                         masterGainSent_ ? audio::DefaultParamRampFrames : 0);
    if (!made) {
        return;
    }

    // 링이 차면 다음 묶음에서 다시 보낸다(masterGain_을 바꾸지 않는다).
    if (device_.Submit(made.Value())) {
        masterGain_ = gain;
        masterGainSent_ = true;
        ++stats_.masterGainCommands;
    } else {
        ++stats_.masterGainRetries;
    }
}

void AudioDeviceContext::PublishParams(uint64 now) noexcept {
    for (Record& record : records_) {
        if (record.state != RecordState::Submitted || !record.paramsDirty) {
            continue;
        }

        (void)mixer_.PublishParams(record.voice, ParamsFor(record, now));
        // plugin voice는 공간 파라미터도 낸다(3.55.2절).
        if (record.pluginVoice) {
            (void)mixer_.PublishSpatialParams(record.voice, SpatialParamsFor(record));
        }

        // 공간 재생·Soundfield(청자 회전)와 ramp 중 재생은 묶음마다 다시 낸다(사용자·resume ramp는
        // record 시계).
        const uint64 at = RecordNow(record, now);
        record.paramsDirty = record.spatialized || record.soundfield ||
                             record.volume.IsRamping(at) || record.pitch.IsRamping(at) ||
                             record.resume.IsRamping(at) || record.fader.IsRamping(at) ||
                             ConcurrencyRamping(record, now);
    }
}

void AudioDeviceContext::CollectStarted(ControlBatch& batch) noexcept {
    usize index = 0;
    while (index < awaitingStart_.Size()) {
        const uint32 slot = awaitingStart_[index];
        Record& record = records_[slot];
        auto status = mixer_.QueryVoice(record.voice);
        if (status && status.Value().startMixFrame != audio::UnsetMixFrame) {
            const uint64 startMixFrame = status.Value().startMixFrame;
            record.started = true;
            record.voiceStartMixFrame = startMixFrame;
            // 논리 커서는 실제 시작 frame에서 이 voice의 시작 위치로 다시 맞춘다(3.41.1절).
            record.cursor = static_cast<double>(record.voiceStartFrame);
            record.cursorMixFrame = startMixFrame;
            record.cursorUnread = 0;
            record.cursorRunning = true;
            // 복귀 fade-in은 실제 시작에서 시작한다(3.41.1절). 일시정지 중에 들어온 시작 frame만
            // 멈춘 시각으로 자른다(풀린 뒤 진행 — 3.44.3절). Thread 렌더는 블록 도중에 시작을
            // 게시하므로 완료 frame으로 자르면 fade-in이 앞당겨진다.
            if (record.resumePending) {
                record.resumePending = false;
                const uint64 begin = record.paused && startMixFrame > record.pauseStartMixFrame
                                         ? record.pauseStartMixFrame
                                         : startMixFrame;
                record.resume.StartFrom(0.0f, 1.0f, begin, ResumeFadeFrames);
                record.paramsDirty = true;
            }

            // voice를 잃었다 되찾는 일은 이벤트를 내지 않는다(Started는 재생마다 한 번).
            if (!record.everStarted) {
                record.everStarted = true;
                // 박자 재생이 실제로 시작했다(그 뒤 끝나도 박자 명령은 Started로 나간다).
                record.beatCommitted = false;
                Emit(batch, PlaybackHandle{slot, record.generation}, PlaybackEventKind::Started,
                     PlaybackEndReason::None, startMixFrame);
            }

            (void)awaitingStart_.TryRemoveAt(index);
            continue;
        }

        ++index;
    }
}

void AudioDeviceContext::CollectTerminals(ControlBatch& batch) noexcept {
    for (;;) {
        const uint32 count = mixer_.CollectFinished(
            Span<audio::AudioVoiceTerminal>(terminalScratch_.Data(), terminalScratch_.Size()));
        for (uint32 index = 0; index < count; ++index) {
            const audio::AudioVoiceTerminal& terminal = terminalScratch_[index];
            const uint32 owner = voiceOwners_[terminal.voice.index];
            if (owner == 0) {
                // 재생에서 떼어 낸 voice는 이벤트 없이 놓기 대기로 간다(3.41.1절 분리 목록).
                for (usize at = 0; at < detached_.Size(); ++at) {
                    if (detached_[at].voice.index == terminal.voice.index &&
                        detached_[at].voice.generation == terminal.voice.generation) {
                        ROCKS_ASSERT(releasing_.Size() < releasing_.Capacity());
                        (void)releasing_.TryPushBack(
                            ReleasingVoice{detached_[at].voice, detached_[at].clip});
                        (void)detached_.TryRemoveAt(at);
                        break;
                    }
                }

                continue;
            }

            const uint32 slot = owner - 1;
            Record& record = records_[slot];
            if (record.voice.generation != terminal.voice.generation) {
                continue;
            }

            const PlaybackHandle handle{slot, record.generation};
            if (!record.started) {
                // 같은 묶음에서 시작과 끝이 함께 보이면 Started를 먼저 낸다(재생마다 한 번).
                auto status = mixer_.QueryVoice(record.voice);
                if (!record.everStarted && status &&
                    status.Value().startMixFrame != audio::UnsetMixFrame) {
                    record.beatCommitted = false;
                    Emit(batch, handle, PlaybackEventKind::Started, PlaybackEndReason::None,
                         status.Value().startMixFrame);
                }

                RemoveValue(awaitingStart_, slot);
            }

            PlaybackEndReason reason = PlaybackEndReason::Failed;
            switch (terminal.reason) {
            case audio::AudioVoiceEndReason::NaturalEnd:
                reason = PlaybackEndReason::NaturalEnd;
                break;
            case audio::AudioVoiceEndReason::Stopped:
                reason = record.stopReason;
                break;
            case audio::AudioVoiceEndReason::StoppedAll:
                reason = PlaybackEndReason::ShuttingDown;
                break;
            case audio::AudioVoiceEndReason::None:
            case audio::AudioVoiceEndReason::StartFailed:
            // 스트림 디코드·데이터 오류(Docs/Design/AudioSystem 3.40.3절).
            case audio::AudioVoiceEndReason::StreamFailed:
                reason = PlaybackEndReason::Failed;
                break;
            }

            Emit(batch, handle, PlaybackEventKind::Ended, reason, terminal.endMixFrame);
            ROCKS_ASSERT(releasing_.Size() < releasing_.Capacity());
            (void)releasing_.TryPushBack(ReleasingVoice{record.voice, record.clip});
            voiceOwners_[terminal.voice.index] = 0;
            LeaveConcurrencyGroups(slot, mixer_.CompletedMixFrame());
            // 기한 전에 끝난 박자 재생은 박자 명령을 Canceled로 끝낸다.
            if (record.beatCommitted) {
                beats_.CancelPlay(slot, batch.beatEvents);
            }

            ReleaseRecordModulation(record);
            ReleaseRecordSignalSends(record);
            record = Record{};
        }

        if (count < terminalScratch_.Size()) {
            return;
        }
    }
}

void AudioDeviceContext::ReclaimVoices() noexcept {
    usize index = 0;
    while (index < releasing_.Size()) {
        // Busy는 AudioRT ACK가 아직 마지막 사용 블록에 닿지 않았다는 뜻이다(다음 묶음에서 다시).
        if (mixer_.ReleaseVoice(releasing_[index].voice)) {
            ReleaseVoiceBusRefs(releasing_[index].voice.index);
            voiceSpatializerSettings_[releasing_[index].voice.index] = SpatializerSettingsRef{};
            ReleaseVoiceEffects(releasing_[index].voice.index);
            ReleaseClipUser(releasing_[index].clip);
            (void)releasing_.TryRemoveAt(index);
            continue;
        }

        ++index;
    }
}

void AudioDeviceContext::ReclaimClips() noexcept {
    PruneGraphCaches();
    for (ClipEntry& entry : clips_) {
        // 생성기 원본은 믹서가 돌려준 생성기를 여기(제어 쪽)서 놓는다(3.57.8절).
        if (entry.generator) {
            if (entry.registered && entry.users == 0) {
                auto released = mixer_.UnregisterGenerator(entry.id);
                if (released) {
                    // 블록 예산으로 멈춘 그래프다(3.57.8절 — AudioRT 인라인 실행이 장치 xrun을 내지
                    // 않게).
                    if (entry.graphGenerator != nullptr && entry.graphGenerator->BudgetStopped()) {
                        ++stats_.graphBudgetStops;
                        Log::Error(
                            LogAudioDevice,
                            "Sound graph playback stopped: {Blocks} blocks in a row over the "
                            "{Percent}% block budget (max block {Micros} us)",
                            graph_.budgetBlocks, graph_.budgetPercent,
                            static_cast<double>(entry.graphGenerator->MaxBlockNanoseconds()) /
                                GraphNanosecondsPerMicrosecond);
                    }

                    // 남은 Debug Log를 쓴다(label·값 주소가 아직 산다 — 3.57.44절 f7a2).
                    if (entry.graphServices) {
                        DrainGraphLogs(entry);
                    }

                    ReleaseGraphModulators(entry.graphModulatorEntries, entry.graphModulatorCount);
                    entry = ClipEntry{};
                    // 인스턴스가 끝났다 — 파라미터 값 소유자를 놓는다(3.57.31절).
                    ReleaseGraphValueHolds(static_cast<uint32>(&entry - clips_.Data()));
                } else if (released.Error() != ErrorCode::Busy) {
                    Log::Error(LogAudioDevice, "Generator clip release failed ({Error})",
                               ErrorCodeName(released.Error()));
                    ReleaseGraphModulators(entry.graphModulatorEntries, entry.graphModulatorCount);
                    entry = ClipEntry{};
                    ReleaseGraphValueHolds(static_cast<uint32>(&entry - clips_.Data()));
                }
            }

            continue;
        }

        if (entry.registered && entry.users == 0 && mixer_.UnregisterClip(entry.id)) {
            if (!entry.hasStreamSlot) {
                // 신호 버스 원본 clip은 그 버스 참조를 놓는다(3.54.4절).
                const uint32 signalBus = entry.signalBus;
                entry = ClipEntry{};
                ReleaseSignalBusEntry(signalBus);
                continue;
            }

            // 스트림: 믹서가 더 읽지 않는다 → 작업 취소 → 서비스 반납을 기다린다(3.40.2절).
            entry.registered = false;
            entry.draining = true;
            streams_->CancelJob(entry.streamSlot);
        }

        if (entry.draining && streams_->IsReturned(entry.streamSlot)) {
            const bool released = streams_->ReleaseSlot(entry.streamSlot).IsOk();
            ROCKS_ASSERT(released);
            (void)released;
            ResetStream(entry);
            entry = ClipEntry{};
        }
    }
}

void AudioDeviceContext::ResetStream(ClipEntry& entry) noexcept {
    // 디코더가 공급자·데이터를 가리키므로 디코더부터 놓는다.
    entry.decoder.Reset();
    entry.chunks.Reset();
    entry.stream = SharedPtr<const SoundStreamData>{};
}

AudioDeviceContext::Record* AudioDeviceContext::FindRecord(PlaybackHandle handle) noexcept {
    if (handle.slot >= records_.Size()) {
        return nullptr;
    }

    Record& record = records_[handle.slot];
    if (record.state == RecordState::Inactive || record.generation != handle.generation) {
        return nullptr;
    }

    return &record;
}

audio::AudioVoiceParams AudioDeviceContext::ParamsFor(const Record& record,
                                                      uint64 frame) const noexcept {
    const SoundPlayable& playable = *record.sound.Get();
    audio::AudioVoiceParams params;
    // 사용자·차폐·resume ramp와 pitch는 record 시계, steal fader는 mix 시계다(3.44.3절).
    const uint64 at = RecordNow(record, frame);
    // 곱은 믹서 범위로 자른다(UE처럼 — PreparePlay·PublishParams가 범위 밖을 거부한다).
    const float stereo =
        playable.normalizeStereo && playable.ChannelCount() == 2 ? StereoNormalizationGain : 1.0f;
    params.gain =
        ClampGain(record.volume.At(at) * record.fader.At(at) * playable.volume * stereo *
                  record.categoryValues.volume * record.modulation.volume * record.focus.volume *
                  record.resume.At(at) * record.concurrencyScale * record.interiorVolume);
    // 아래는 효과 뒤에 건다. 앞에 걸면 남은 메아리가 줄지 않는다(3.72.3절). 효과가 없으면 믹서가
    // gain에 곱한다.
    params.outputGain = record.stealFader.At(frame);
    // 원본이 끝난 뒤의 페이드는 꼬리를 줄인다.
    if (record.sourceEnded && record.tailFadeLevel > 0.0f) {
        params.outputGain *= math::Min(record.fader.At(at) / record.tailFadeLevel, 1.0f);
    }

    // 끈 소리다. voice 배정은 추정 크기를 보므로 바뀌지 않는다(3.61.3절).
    if (record.silenced) {
        params.outputGain = 0.0f;
    }

    // 거리 감쇠 × 차폐 볼륨은 필터 뒤에 건다(UE GetDistanceAndOcclusionAttenuation — 3.45.5절).
    params.attenuationGain =
        math::Clamp(record.spatial.attenuationGain * record.occlusionVolume.At(at), 0.0f,
                    audio::MaxAttenuationGain);
    // LPF는 공기 흡수·차폐·분류·재생 값의 최솟값, HPF는 최댓값이다(UE
    // FSoundSource::SetFilterFrequency — Audio.cpp:555–623).
    // 리버브 존 안팎 LPF도 min으로 합친다(UE AmbientZoneFilterFrequency — Audio.cpp:589).
    params.lowPassCutoffHz = math::Min(
        math::Min(math::Min(record.spatial.lowPassHz, OcclusionFilterAt(record, at)),
                  math::Min(record.categoryValues.lowPassFrequency, record.playbackLowPass)),
        record.interiorLowPass);
    params.highPassCutoffHz = math::Max(record.spatial.highPassHz, record.playbackHighPass);
    // 모듈레이션 대상 LPF는 min, HPF는 max로 합친다(UE AudioMixerSourceManager.cpp:3562–3590).
    if (record.modulation.active) {
        params.lowPassCutoffHz = math::Min(params.lowPassCutoffHz, record.modulation.lowPassHz);
        params.highPassCutoffHz = math::Max(params.highPassCutoffHz, record.modulation.highPassHz);
        params.rampFrames = modulationRampFrames_;
    }

    params.pitch = EffectivePitch(record, at);
    params.paused = record.paused;
    params.centerChannelOnly = record.categoryValues.centerChannelOnly;
    params.panMode = audio::AudioPanMode::Direct;
    if (record.soundfield) {
        // 4채널 앰비소닉 원본은 (청자 × 소스) 회전으로 decode한다(3.55.3절).
        params.panMode = audio::AudioPanMode::Soundfield;
        params.soundfieldRotation = SoundfieldRotationFor(record);
    } else if (record.spatial.azimuthPan) {
        params.panMode = audio::AudioPanMode::Azimuth;
        params.azimuthDegrees = record.spatial.azimuthDegrees;
        params.rightAzimuthDegrees = record.spatial.rightAzimuthDegrees;
        params.elevationDegrees = record.spatial.elevationDegrees;
        params.nonSpatializedAmount = record.spatial.nonSpatializedAmount;
        params.omniMode = record.spatial.omniMode;
    }

    return params;
}

Result<uint32> AudioDeviceContext::AcquireClip(const SoundPlayable& playable, const Record& record,
                                               uint32 startFrame, bool startNow,
                                               bool& slotRejected) noexcept {
    slotRejected = false;
    if (playable.stream) {
        return AcquireStreamClip(playable, startFrame, startNow, slotRejected);
    }

    // 신호 버스 원본(3.54.4절)은 재생마다 clip 하나다.
    if (playable.signalSource) {
        return AcquireSignalClip(playable, startFrame);
    }

    if (playable.generator) {
        return AcquireGeneratorClip(playable, record);
    }

    const SoundPcm* pcm = playable.pcm.Get();
    usize freeEntry = clips_.Size();
    for (usize index = 0; index < clips_.Size(); ++index) {
        ClipEntry& entry = clips_[index];
        if (!entry.registered) {
            if (freeEntry == clips_.Size() && !entry.draining) {
                freeEntry = index;
            }

            continue;
        }

        // 스트림 clip은 공유하지 않는다(SPSC 링 — voice 하나).
        if (entry.hasStreamSlot) {
            continue;
        }

        // 해제 대기(사용 0) 항목도 다시 쓴다.
        if (entry.pcm.Get() == pcm && entry.loopBegin == playable.loopBegin &&
            entry.loopEnd == playable.loopEnd) {
            ++entry.users;
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    if (freeEntry == clips_.Size()) {
        if (clips_.Size() >= clips_.Capacity()) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }

        (void)clips_.TryPushBack(ClipEntry{});
    }

    audio::AudioClipDesc desc;
    desc.channelCount = pcm->ChannelCount();
    for (uint32 channel = 0; channel < desc.channelCount; ++channel) {
        desc.channels[channel] = pcm->Channel(channel).Data();
    }

    desc.frameCount = pcm->FrameCount();
    desc.sampleRate = pcm->SampleRate();
    desc.loopBegin = playable.loopBegin;
    desc.loopEnd = playable.loopEnd;
    auto registered = mixer_.RegisterClip(desc);
    if (!registered) {
        return Result<uint32>::Failure(registered.Error());
    }

    ClipEntry& entry = clips_[freeEntry];
    entry.pcm = playable.pcm;
    entry.loopBegin = playable.loopBegin;
    entry.loopEnd = playable.loopEnd;
    entry.id = registered.Value();
    entry.users = 1;
    entry.registered = true;
    return Result<uint32>::Success(static_cast<uint32>(freeEntry));
}

Result<uint32> AudioDeviceContext::AcquireGeneratorClip(const SoundPlayable& playable,
                                                        const Record& record) noexcept {
    using Acquired = Result<uint32>;
    usize freeEntry = clips_.Size();
    for (usize index = 0; index < clips_.Size(); ++index) {
        if (!clips_[index].registered && !clips_[index].draining) {
            freeEntry = index;
            break;
        }
    }

    if (freeEntry == clips_.Size() &&
        (clips_.Size() >= clips_.Capacity() || !clips_.TryPushBack(ClipEntry{}))) {
        return Acquired::Failure(ErrorCode::CapacityExceeded);
    }

    // SoundGraph는 장치 mix rate·재생 seed·재생 id의 인스턴스를 만들고 그 인스턴스를 칸에
    // 둔다(파라미터 접점 — 3.57.18절). rate는 mix rate라 팩토리 rate와 비교하지 않는다.
    // ReplaceGraph로 바꾼 재생은 새 그래프로 만든다(3.57.10절).
    SoundGeneratorFactory* source = record.graphReplacement.IsValid()
                                        ? record.graphReplacement.Get()->generator.Get()
                                        : playable.generator.Get();
    if (soundgraph::SoundGraphGeneratorFactory* graph = source->AsSoundGraph()) {
        soundgraph::SoundNodeEnvironment environment;
        environment.mixRate = mixer_.Config().sampleRate;
        environment.seed = record.graphSeed;
        environment.playbackId = record.sequence;
        // 출력 감시 칸(3.57.44절 f7a1b)은 clip 칸이 인스턴스와 같은 수명으로 쥔다(교체 인스턴스도
        // 환경을 이어받아 같은 칸을 쓴다).
        auto services = UniquePtr<soundgraph::SoundGraphServices>::TryMake(allocator_);
        if (!services) {
            return Acquired::Failure(services.Error());
        }

        // Send·Receive 채널은 장치 테이블에서 잡는다(3.57.44절 f7b).
        services.Value()->transmitter = graphTransmit_;
        // 모듈레이터 칸은 그 재생(교체면 교체 재생) 스냅숏의 테이블로 만든다(3.57.44절 f7c).
        uint32 modulatorEntries[soundgraph::MaxSoundGraphModulators] = {};
        uint32 modulatorCount = 0;
        auto modulation = AcquireGraphModulation(
            record.graphReplacement.IsValid() ? *record.graphReplacement.Get() : playable,
            modulatorEntries, modulatorCount);
        if (!modulation) {
            return Acquired::Failure(modulation.Error());
        }

        services.Value()->modulation = Move(modulation.Value());
        // 신호 버스 patcher도 그 스냅숏의 버스 테이블로 만든다(3.57.44절 f7d).
        auto patcher = MakeGraphPatcher(
            record.graphReplacement.IsValid() ? *record.graphReplacement.Get() : playable);
        if (!patcher) {
            ReleaseGraphModulators(modulatorEntries, modulatorCount);
            return Acquired::Failure(patcher.Error());
        }

        services.Value()->patcher = Move(patcher.Value());
        // Wave Writer 쓰기 칸 공급자는 장치에 하나다(3.57.44절 f7f).
        if (graphWaveHost_) {
            services.Value()->waveWriters =
                SharedPtr<soundgraph::SoundGraphWaveWriterHost>(graphWaveHost_);
        }

        // BeatClock 시계는 재생 scene에서 찾는다(scene이 없으면 엔진 scene — 게임 쪽 시계 소유
        // 규칙과 같다, 3.57.44절 f7e).
        services.Value()->beatClocks = graphBeatClocks_;
        services.Value()->beatScene = record.sceneEpoch != 0 ? record.scene : EngineSceneIndex;
        services.Value()->beatSceneEpoch =
            record.sceneEpoch != 0 ? record.sceneEpoch : EngineSceneEpoch;
        environment.services = services.Value().Get();
        // WaveTable bank 테이블도 그 스냅숏의 테이블이다(3.57.47절 f10d3).
        auto created = graph->CreateGraph(
            allocator_, environment, this,
            (record.graphReplacement.IsValid() ? *record.graphReplacement.Get() : playable)
                .generatorWaveTableBanks);
        if (!created) {
            ReleaseGraphModulators(modulatorEntries, modulatorCount);
            Log::Warning(LogAudioDevice, "Sound graph instance could not be created ({Error})",
                         ErrorCodeName(created.Error()));
            return Acquired::Failure(created.Error());
        }

        soundgraph::SoundGraphInstance* instance = &created.Value()->Instance();
        soundgraph::SoundGraphGenerator* generator = created.Value().Get();
        // 프로그램 clip 테이블의 압축 clip 디코더를 준비한다(3.57.34절).
        PrepareGraphProgramClips(*instance);
        // 감시 칸은 생성기를 믹서에 넣기 전에 켠다(첫 블록 값·trigger를 잃지 않는다 — f7a1b).
        BindGraphWatches(record, *services.Value(), instance->Program(), true);
        if (record.graphProbes) {
            // 교체로 낡은 묶음이면 거부하고 없이 돈다. 교체를 보낸 쪽이 새 묶음을 건다(3.60b.4절).
            (void)instance->SetProbes(record.graphProbes);
        }

        // 블록 예산(3.57.8절): 블록 기간(B / mix rate)의 audio.graph.budgetpercent %다.
        const double blockSeconds = static_cast<double>(soundgraph::SoundGraphBlockFrames) /
                                    static_cast<double>(environment.mixRate);
        generator->SetBudget(static_cast<uint64>(blockSeconds * graph_.budgetPercent *
                                                 GraphBudgetNanosecondsPerPercentSecond),
                             graph_.budgetBlocks);
        auto registered = mixer_.RegisterGenerator(
            UniquePtr<audio::AudioGenerator>(Move(created.Value())), allocator_);
        if (!registered) {
            ReleaseGraphModulators(modulatorEntries, modulatorCount);
            return Acquired::Failure(registered.Error());
        }

        ClipEntry& entry = clips_[freeEntry];
        entry = ClipEntry{};
        entry.id = registered.Value();
        entry.users = 1;
        entry.registered = true;
        entry.generator = true;
        entry.graph = instance;
        entry.graphGenerator = generator;
        entry.graphServices = Move(services.Value());
        entry.graphPlaybackId = environment.playbackId;
        entry.graphModulatorCount = modulatorCount;
        platform::MemoryCopy(entry.graphModulatorEntries, modulatorEntries,
                             sizeof(modulatorEntries));
        return Acquired::Success(static_cast<uint32>(freeEntry));
    }

    // 고정 rate 생성기는 pitch를 무시한다(3.57.45.4절). 요청이 있었으면 알린다.
    if (playable.generator->FixedRate() &&
        (playable.pitch != 1.0f || record.pitch.target != 1.0f)) {
        Log::Warning(LogAudioDevice,
                     "Sound generator plays at a fixed rate; pitch {Pitch} is ignored",
                     playable.pitch * record.pitch.target);
    }

    // 생성기는 재생마다 만든다(제어 쪽 할당). 팩토리가 알린 채널·rate와 다르면 거부한다.
    auto made = playable.generator->Create(allocator_);
    if (!made) {
        Log::Warning(LogAudioDevice, "Sound generator could not be created ({Error})",
                     ErrorCodeName(made.Error()));
        return Acquired::Failure(made.Error());
    }

    if (made.Value()->Channels() != playable.generator->Channels() ||
        made.Value()->SampleRate() != playable.generator->SampleRate()) {
        Log::Warning(LogAudioDevice,
                     "Sound generator format differs from its factory ({Channels} ch {Rate} Hz)",
                     made.Value()->Channels(), made.Value()->SampleRate());
        return Acquired::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = mixer_.RegisterGenerator(Move(made.Value()), allocator_);
    if (!registered) {
        return Acquired::Failure(registered.Error());
    }

    ClipEntry& entry = clips_[freeEntry];
    entry = ClipEntry{};
    entry.id = registered.Value();
    entry.users = 1;
    entry.registered = true;
    entry.generator = true;
    return Acquired::Success(static_cast<uint32>(freeEntry));
}

Result<uint32> AudioDeviceContext::AcquireStreamClip(const SoundPlayable& playable,
                                                     uint32 startFrame, bool startNow,
                                                     bool& slotRejected) noexcept {
    using Acquired = Result<uint32>;
    if (streams_ == nullptr || decoders_ == nullptr) {
        return Acquired::Failure(ErrorCode::NotReady);
    }

    usize freeEntry = clips_.Size();
    for (usize index = 0; index < clips_.Size(); ++index) {
        if (!clips_[index].registered && !clips_[index].draining) {
            freeEntry = index;
            break;
        }
    }

    if (freeEntry == clips_.Size() && clips_.Size() >= clips_.Capacity()) {
        return Acquired::Failure(ErrorCode::CapacityExceeded);
    }

    const SoundStreamData& data = *playable.stream;
    // sidecar 형태(청크 0만 상주)는 청크 캐시가 읽는다(3.46.4절). 캐시는 장치와 같이 만드므로 여기
    // 오면 있다.
    if (!data.HasAllPayload() && chunkCache_ == nullptr) {
        Log::Warning(LogAudioStreamClips,
                     "Sidecar streamed sound playback has no chunk cache; the playback ends as "
                     "Failed");
        return Acquired::Failure(ErrorCode::Unsupported);
    }

    auto slot = streams_->AcquireSlot(data.ChannelCount());
    if (!slot) {
        slotRejected = slot.Error() == ErrorCode::CapacityExceeded;
        return Acquired::Failure(slot.Error());
    }

    ClipEntry entry;
    entry.stream = playable.stream;
    entry.streamSlot = slot.Value();
    entry.hasStreamSlot = true;
    const auto fail = [&](ErrorCode error) noexcept {
        ResetStream(entry);
        (void)streams_->ReleaseSlot(slot.Value());
        return Acquired::Failure(error);
    };

    if (data.HasAllPayload()) {
        auto chunks = UniquePtr<audio::ResidentAudioChunkSource>::TryMake(allocator_, data.View());
        if (!chunks) {
            return fail(chunks.Error());
        }

        entry.chunks = Move(chunks.Value());
    } else {
        auto chunks =
            UniquePtr<CachedAudioChunkSource>::TryMake(allocator_, chunkCache_, playable.stream);
        if (!chunks) {
            return fail(chunks.Error());
        }

        entry.chunks = Move(chunks.Value());
    }

    auto codec = decoders_->Create(data.View().Header().codec, allocator_);
    if (!codec) {
        return fail(codec.Error());
    }

    audio::AudioStreamDecoderDesc desc;
    desc.view = &entry.stream->View();
    desc.chunks = entry.chunks.Get();
    desc.startFrame = startFrame;
    desc.loop = playable.looping;
    desc.loopBegin = playable.loopBegin;
    desc.loopEnd = playable.loopEnd;
    auto decoder = audio::AudioStreamDecoder::TryCreate(allocator_, Move(codec.Value()), desc);
    if (!decoder) {
        return fail(decoder.Error());
    }

    entry.decoder = Move(decoder.Value());
    audio::AudioStreamClipDesc clip;
    clip.ring = &streams_->Ring(slot.Value());
    clip.channelCount = data.ChannelCount();
    clip.frameCount = static_cast<uint32>(data.FrameCount());
    clip.sampleRate = data.SampleRate();
    clip.loopBegin = playable.loopBegin;
    clip.loopEnd = playable.loopEnd;
    clip.startFrame = startFrame;
    clip.loop = playable.looping;
    // 굶음 정책과 SkipToNow(3.46.11절)다.
    clip.skipStarvation = playable.starvationPolicy == SoundStarvationPolicy::Skip;
    clip.startNow = startNow;
    auto registered = mixer_.RegisterStreamClip(clip);
    if (!registered) {
        return fail(registered.Error());
    }

    // 등록 뒤에 작업을 시작한다(시작 대기 중인 voice는 링이 찰 때까지 소리를 내지 않는다).
    if (auto started = streams_->StartJob(slot.Value(), entry.decoder.Get()); !started) {
        (void)mixer_.UnregisterClip(registered.Value());
        return fail(started.Error());
    }

    entry.id = registered.Value();
    entry.loopBegin = playable.loopBegin;
    entry.loopEnd = playable.loopEnd;
    entry.users = 1;
    entry.registered = true;
    if (freeEntry == clips_.Size()) {
        (void)clips_.TryPushBack(ClipEntry{});
    }

    clips_[freeEntry] = Move(entry);
    return Acquired::Success(static_cast<uint32>(freeEntry));
}

void AudioDeviceContext::ReleaseClipUser(uint32 clip) noexcept {
    ROCKS_ASSERT(clip < clips_.Size() && clips_[clip].users != 0);
    --clips_[clip].users;
}

void AudioDeviceContext::RequestStop(Record& record, uint32 fadeFrames, PlaybackEndReason reason,
                                     audio::AudioStopTail tail) noexcept {
    // 원본이 끝난 소리에는 꼬리뿐이라 정지가 곧 꼬리를 자르는 것이다(믹서와 같다).
    if (record.sourceEnded) {
        tail = audio::AudioStopTail::Cut;
    }

    // 처음 낸 정지의 사유를 둔다(사용자 Stop 뒤 World 제거면 Stopped).
    if (!record.stopRequested) {
        record.stopRequested = true;
        record.stopReason = reason;
    }

    // 꼬리를 남기던 것을 자르면 지금 낸 fade가 끝을 정한다.
    const bool cutsTail = record.playsTail && !record.tailCut && tail == audio::AudioStopTail::Cut;
    record.tailCut = record.tailCut || cutsTail;
    record.stopFade = cutsTail || fadeFrames < record.stopFade ? fadeFrames : record.stopFade;

    if (record.state == RecordState::Deferred) {
        record.pendingStopFade =
            fadeFrames < record.pendingStopFade ? fadeFrames : record.pendingStopFade;
        return;
    }

    (void)mixer_.RequestStop(record.voice, fadeFrames, tail);
}

bool AudioDeviceContext::TrySubmitPlay(uint32 slot) noexcept {
    Record& record = records_[slot];
    ROCKS_ASSERT(record.state == RecordState::Deferred);
    // 링이 차서 미룬 박자 재생의 기한이 이미 지났으면 즉시 시작으로 바꾼다(늦은 명령으로 세지
    // 않게).
    if (record.play.mixFrame != audio::ImmediateMixFrame &&
        record.play.mixFrame < mixer_.CompletedMixFrame()) {
        record.play.mixFrame = audio::ImmediateMixFrame;
    }

    if (!device_.Submit(record.play)) {
        return false;
    }

    record.state = RecordState::Submitted;
    ROCKS_ASSERT(awaitingStart_.Size() < awaitingStart_.Capacity());
    (void)awaitingStart_.TryPushBack(slot);
    if (record.pendingStopFade != NoPendingStop) {
        // 보내기 전에 받은 Stop이다. Play와 같은 블록에서 mailbox가 먼저 처리돼도 믹서가 새 수명을
        // 받아들인 뒤 적용한다(3.23.3절).
        // 소리가 난 적이 없으니 꼬리도 없다.
        (void)mixer_.RequestStop(record.voice, record.pendingStopFade, audio::AudioStopTail::Cut);
        record.pendingStopFade = NoPendingStop;
    }

    return true;
}

void AudioDeviceContext::Emit(ControlBatch& batch, PlaybackHandle handle, PlaybackEventKind kind,
                              PlaybackEndReason reason, uint64 mixFrame) noexcept {
    // 묶음마다 EventsPerBatch만큼 미리 잡는다(재생 하나는 한 묶음에 결과 세 개 이하).
    ROCKS_ASSERT(batch.events.Size() < batch.events.Capacity());
    PlaybackEvent event;
    event.handle = handle;
    event.kind = kind;
    event.reason = reason;
    event.mixFrame = mixFrame;
    (void)batch.events.TryPushBack(event);
}

} // namespace rocks
