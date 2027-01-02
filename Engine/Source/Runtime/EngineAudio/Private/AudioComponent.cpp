#include "AudioEngineSettingsInternal.h"
#include "ComponentAudioAssets.h"
#include "PlaybackStart.h"
#include "ValueRange.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioWorldSubsystem.h>

// AudioComponent 수명과 재생이다(Docs/Design/AudioSystem 3.35.8절).
namespace rocks {

AudioComponent::AudioComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), playStateChanged(allocator), playbackFinished(allocator),
      virtualizationChanged(allocator), soundAsset_(allocator), attenuationAsset_(allocator),
      concurrencyAssets_(allocator), categoryAsset_(allocator), effectChainAsset_(allocator),
      parameters_(allocator), modulationSettings_(allocator), allocator_(&allocator),
      codeParameters_(allocator), parameterAssets_(allocator), loadedModulators_(allocator) {
}

float AudioComponent::PlaybackVolume() const noexcept {
    return math::Clamp(volumeMultiplier * playedVolumeRandom_, 0.0f, audio::MaxVoiceGain);
}

float AudioComponent::PlaybackPitch() const noexcept {
    return math::Clamp(pitchMultiplier * playedPitchRandom_, audio::MinPitch, audio::MaxPitch);
}

AudioWorldSubsystem* AudioComponent::Subsystem() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<AudioWorldSubsystem>() : nullptr;
}

Result<void> AudioComponent::StartPlay(ComponentPlayStart start,
                                       const Optional<PlayFade>& fade) noexcept {
    if ((!sound_.IsValid() && soundAsset_.IsNull()) ||
        !engine_audio_detail::IsFiniteInRange(volumeMultiplier, 0.0f, audio::MaxVoiceGain) ||
        !engine_audio_detail::IsFiniteInRange(pitchMultiplier, audio::MinPitch, audio::MaxPitch) ||
        !engine_audio_detail::IsFiniteInRange(volumeRandomMin, 0.0f, audio::MaxVoiceGain) ||
        !engine_audio_detail::IsFiniteInRange(volumeRandomMax, 0.0f, audio::MaxVoiceGain) ||
        !engine_audio_detail::IsFiniteInRange(pitchRandomMin, audio::MinPitch, audio::MaxPitch) ||
        !engine_audio_detail::IsFiniteInRange(pitchRandomMax, audio::MinPitch, audio::MaxPitch)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr || !HasSystemState(SystemStateKind::Audio)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 편집 World는 감쇠 선에만 쓰려고 로드하므로 재생을 기다리지 않는다(3.63.13절).
    if (IsAssetLoadPending() && engine_audio_detail::CanHearSound(GetWorld())) {
        // 준비 통지가 이어서 재생한다(3.63.3절). 멈춘 앞 재생의 끝은 보지 않는다.
        StopPlayback(audio::DefaultStopFadeFrames);
        lastPlayback_ = PlaybackHandle{};
        awaitingSound_ = true;
        awaitingStart_ = start;
        awaitingFade_ = fade;
        ResetFadeState(fade);
        return Result<void>::Success();
    }

    if (!sound_.IsValid()) {
        // 소리를 내지 않는 실행은 로드하지 않는다(엔진 오디오가 없을 때의 빈 handle과 같다).
        return engine_audio_detail::CanHearSound(GetWorld())
                   ? Result<void>::Failure(ErrorCode::NotReady)
                   : Result<void>::Success();
    }

    const SoundPlayable& playable = *sound_.Get();
    if (start.seconds > 0.0f) {
        // 신호 버스 원본은 표본률이 없다(시작 위치도 없다).
        const double frame =
            static_cast<double>(start.seconds) * static_cast<double>(playable.SampleRate());
        if (playable.SampleRate() == 0 ||
            frame >= static_cast<double>(NumericLimits<uint32>::Max())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        start.frame = static_cast<uint32>(frame);
    }

    // 받지 않는 자리면 재생 중인 소리를 멈추기 전에 돌아간다.
    if (!engine_audio_detail::AcceptsStartFrame(playable, start.frame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    awaitingSound_ = false;
    StopPlayback(audio::DefaultStopFadeFrames);
    PlayOptions options = MakePlayOptions();
    playedVolumeRandom_ = audio->RandomBetween(volumeRandomMin, volumeRandomMax);
    playedPitchRandom_ = audio->RandomBetween(pitchRandomMin, pitchRandomMax);
    options.volume = PlaybackVolume();
    options.pitch = PlaybackPitch();
    options.startFrame = start.frame;
    options.startPaused = paused_;
    options.fadeIn = fade;
    // 재생 전에 건 send는 이번 Play에 쓰고 비운다(UE PendingSubmixSends).
    options.busSendCount = busSendCount_;
    for (uint32 index = 0; index < busSendCount_; ++index) {
        options.busSends[index] = Move(busSends_[index]);
        busSends_[index] = PlayBusSend{};
    }

    busSendCount_ = 0;
    options.signalBusSendCount = signalBusSendCount_;
    for (uint32 index = 0; index < signalBusSendCount_; ++index) {
        options.signalBusSends[index] = signalBusSends_[index];
        signalBusSends_[index] = PlaySignalBusSend{};
    }

    signalBusSendCount_ = 0;

    // 재생 결과로 상태를 알리고 autoDestroy가 파괴한다. 콜백은 scene이 끝나면 오지 않으므로 World와
    // handle을 잡아도 된다(3.35.4절).
    World* world = &GetWorld();
    const ObjectHandle self = Handle();
    auto callback = PlaybackEventCallback::TryCreate(
        *allocator_, [world, self](const PlaybackEvent& event) noexcept {
            (void)world->With<AudioComponent>(
                self, [&](AudioComponent& audio) noexcept { audio.OnPlaybackEvent(event); });
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    options.onEvent = Move(callback.Value());

    auto played = PlayHere(sound_, Move(options));
    if (!played) {
        return Result<void>::Failure(played.Error());
    }

    playback_ = played.Value();
    lastPlayback_ = playback_;
    playbackStarted_ = false;
    endsQuietly_ = false;
    ResetFadeState(fade);
    // voice를 받기 전에 보낸 값은 그래프의 첫 블록 전에 적용된다(3.57.6절).
    SendParameters();
    return Result<void>::Success();
}

PlayOptions AudioComponent::MakePlayOptions() const noexcept {
    PlayOptions options;
    if (overridePriority) {
        options.priority = priority;
    }

    options.remainActiveIfDropped = remainActiveIfDropped;
    options.attenuation = attenuation_;
    options.category = category_;
    options.effectChain = effectChain_;
    options.modulation = modulation_ ? modulation_ : savedModulation_;
    options.alwaysPlay = alwaysPlay;
    options.isUiSound = isUiSound;
    options.reverb = reverb;
    if (enableLowPassFilter) {
        options.lowPassFrequency = lowPassFilterFrequency;
    }

    if (enableHighPassFilter) {
        options.highPassFrequency = highPassFilterFrequency;
    }

    options.occlusionCheckInterval = occlusionCheckInterval;
    options.suppressSubtitles = suppressSubtitles;
    if (overrideSubtitlePriority) {
        options.subtitlePriority = subtitlePriority;
    }

    // 동시 발음 소유자는 소유 Actor다(UE owner — limitToOwner 그룹, 3.41.2절).
    if (!GetOwner().IsNull()) {
        options.owner = AudioObjectKey(GetOwner());
    }

    options.component = Handle();

    if (concurrencyCount_ != 0) {
        options.overrideConcurrency = true;
        options.concurrencyCount = concurrencyCount_;
        for (uint32 index = 0; index < concurrencyCount_; ++index) {
            options.concurrency[index] = concurrency_[index];
        }
    } else if (loadedConcurrencyMask_ != 0) {
        options.overrideConcurrency = true;
        for (uint32 index = 0; index < MaxConcurrencyGroups; ++index) {
            if ((loadedConcurrencyMask_ & (1u << index)) != 0) {
                options.concurrency[options.concurrencyCount++] = loadedConcurrency_[index];
            }
        }
    }

    return options;
}

Result<PlaybackHandle> AudioComponent::PlayHere(const SoundSourceRef& sound,
                                                PlayOptions options) noexcept {
    AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr || !HasSystemState(SystemStateKind::Audio)) {
        return Result<PlaybackHandle>::Failure(ErrorCode::NotReady);
    }

    if (!allowSpatialization) {
        return audio->Play2D(sound, Move(options));
    }

    // emitter를 잡지 못했으면(scene이 끝남·테이블 가득) 2D가 아니라 위치 재생으로 낸다.
    return emitter_.IsValid()
               ? audio->PlayAttached(emitter_, sound, Move(options))
               : audio->PlayAt(sound, WorldLocation(), WorldQuaternion(), Move(options));
}

Result<void> AudioComponent::SetSignalBusSend(audio::AudioSignalStage stage,
                                              const SignalBusTarget& bus, float level) noexcept {
    if (!bus.IsValid() || !IsSignalBusChannelCount(bus.channels) ||
        static_cast<uint8>(stage) > static_cast<uint8>(audio::AudioSignalStage::PostAttenuation) ||
        !math::IsFinite(level) || level < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && HasActivePlayback()) {
        return audio->SetSignalBusSend(playback_, stage, bus, level);
    }

    uint32 index = 0;
    while (index < signalBusSendCount_ &&
           (signalBusSends_[index].bus.key != bus.key || signalBusSends_[index].stage != stage)) {
        ++index;
    }

    if (index == signalBusSendCount_) {
        if (signalBusSendCount_ >= MaxSoundSignalBusSends) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        ++signalBusSendCount_;
    }

    signalBusSends_[index] = PlaySignalBusSend{bus, stage, level};
    return Result<void>::Success();
}

Result<void> AudioComponent::SetBusSend(const MixBusRef& bus, float level) noexcept {
    if (!bus || !math::IsFinite(level) || level < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재생 중이면 그 재생에만 낸다(UE SetSubmixSend). 아니면 다음 Play에 쓸 send로 둔다.
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && HasActivePlayback()) {
        return audio->SetBusSend(playback_, bus, level);
    }

    uint32 index = 0;
    while (index < busSendCount_ && busSends_[index].bus.Get()->Key() != bus.Get()->Key()) {
        ++index;
    }

    if (index == busSendCount_) {
        if (busSendCount_ >= audio::MaxVoiceSends) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        busSends_[busSendCount_++].bus = bus;
    }

    busSends_[index].level = level;
    return Result<void>::Success();
}

void AudioComponent::Stop(uint32 fadeFrames) noexcept {
    StopPlayback(fadeFrames);
    if (awaitingSound_) {
        FinishUnstartedPlay();
    } else {
        RefreshPlayState();
    }
}

void AudioComponent::StopPlayback(uint32 fadeFrames) noexcept {
    if (!playback_.IsValid()) {
        return;
    }

    if (AudioWorldSubsystem* audio = Subsystem()) {
        (void)audio->Stop(playback_, fadeFrames);
    }

    playback_ = PlaybackHandle{};
}

bool AudioComponent::IsPlaying() const noexcept {
    return awaitingSound_ || HasActivePlayback();
}

bool AudioComponent::HasActivePlayback() const noexcept {
    if (!playback_.IsValid()) {
        return false;
    }

    const AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr) {
        return false;
    }

    const PlaybackStatus status = audio->Status(playback_);
    return status == PlaybackStatus::Pending || status == PlaybackStatus::Playing;
}

Result<void> AudioComponent::SetPaused(bool paused) noexcept {
    paused_ = paused;
    // UE도 재생 중일 때만 오디오 쪽에 보낸다(AudioComponent.cpp:1168). 같은 값이어도 보내서 할당
    // 실패 뒤 다시 부르면 맞춰진다. 중복 명령은 엔진 쪽 요청 값 비교가 막는다(3.58.1절).
    Result<void> sent = Result<void>::Success();
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        sent = audio->SetPlaybackPaused(playback_, paused);
    }

    RefreshPlayState();
    return sent;
}

Result<void> AudioComponent::SetVolumeMultiplier(float value) noexcept {
    if (!engine_audio_detail::IsFiniteInRange(value, 0.0f, audio::MaxVoiceGain)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    volumeMultiplier = value;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->SetParameter(playback_, PlaybackParameter::Volume, PlaybackVolume());
    }

    return Result<void>::Success();
}

Result<void> AudioComponent::SetModulation(Optional<SoundModulationValue> modulation) noexcept {
    if (modulation) {
        if (auto valid = ValidateSoundModulationValue(modulation.Value()); !valid) {
            return valid;
        }
    }

    modulation_ = Move(modulation);
    return Result<void>::Success();
}

Result<void> AudioComponent::SetModulationRouting(audio::ControlDestination destination,
                                                  Span<const ControlModulatorRef> modulators,
                                                  ModulationRouting routing) noexcept {
    if (static_cast<uint32>(destination) >= audio::ControlDestinationCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ControlModulatorList list;
    for (const ControlModulatorRef& modulator : modulators) {
        if (!modulator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!list.AddUnique(modulator)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    if (!modulation_) {
        modulation_ = savedModulation_ ? savedModulation_.Value() : SoundModulationValue{};
    }

    modulation_.Value()[destination].modulators = list;
    modulation_.Value()[destination].routing = routing;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->SetModulationRouting(playback_, destination, modulators, routing);
    }

    return Result<void>::Success();
}

Result<void>
AudioComponent::AddModulationRouting(audio::ControlDestination destination,
                                     Span<const ControlModulatorRef> modulators) noexcept {
    if (static_cast<uint32>(destination) >= audio::ControlDestinationCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!modulation_) {
        modulation_ = savedModulation_ ? savedModulation_.Value() : SoundModulationValue{};
    }

    SoundModulationDestinationValue& target = modulation_.Value()[destination];
    for (const ControlModulatorRef& modulator : modulators) {
        if (!modulator) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!target.modulators.AddUnique(modulator)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    target.routing = ModulationRouting::Union;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->AddModulationRouting(playback_, destination, modulators);
    }

    return Result<void>::Success();
}

Result<void>
AudioComponent::RemoveModulationRouting(audio::ControlDestination destination,
                                        Span<const ControlModulatorRef> modulators) noexcept {
    if (static_cast<uint32>(destination) >= audio::ControlDestinationCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!modulation_ && savedModulation_) {
        modulation_ = savedModulation_;
    }

    if (modulation_) {
        SoundModulationDestinationValue& target = modulation_.Value()[destination];
        ControlModulatorList kept;
        for (uint32 index = 0; index < target.modulators.count; ++index) {
            bool removed = false;
            for (const ControlModulatorRef& modulator : modulators) {
                removed =
                    removed || (modulator && modulator->key == target.modulators.items[index]->key);
            }

            if (!removed) {
                (void)kept.AddUnique(target.modulators.items[index]);
            }
        }

        target.modulators = kept;
    }

    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->RemoveModulationRouting(playback_, destination, modulators);
    }

    return Result<void>::Success();
}

Result<void> AudioComponent::SetLowPassFilter(bool enabled, float frequency) noexcept {
    if (!engine_audio_detail::IsFiniteInRange(frequency, 0.0f, MaxAttenuationFilterFrequency)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    enableLowPassFilter = enabled;
    lowPassFilterFrequency = frequency;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->SetParameter(playback_, PlaybackParameter::LowPassFrequency,
                                   enabled ? frequency : MaxAttenuationFilterFrequency, 0);
    }

    return Result<void>::Success();
}

Result<void> AudioComponent::SetHighPassFilter(bool enabled, float frequency) noexcept {
    if (!engine_audio_detail::IsFiniteInRange(frequency, 0.0f, MaxAttenuationFilterFrequency)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    enableHighPassFilter = enabled;
    highPassFilterFrequency = frequency;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->SetParameter(playback_, PlaybackParameter::HighPassFrequency,
                                   enabled ? frequency : 0.0f, 0);
    }

    return Result<void>::Success();
}

Result<void> AudioComponent::SetPitchMultiplier(float value) noexcept {
    if (!engine_audio_detail::IsFiniteInRange(value, audio::MinPitch, audio::MaxPitch)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pitchMultiplier = value;
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && playback_.IsValid()) {
        return audio->SetParameter(playback_, PlaybackParameter::Pitch, PlaybackPitch());
    }

    return Result<void>::Success();
}

void AudioComponent::OnStart() noexcept {
    if (autoActivate && (sound_.IsValid() || !soundAsset_.IsNull())) {
        (void)Play();
    }
}

void AudioComponent::OnDisable() noexcept {
    if (stopOnDisable) {
        Stop();
    }
}

bool AudioComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Audio || SceneComponent::WantsSystemState(kind);
}

Result<void> AudioComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Audio) {
        return SceneComponent::CreateSystemState(kind);
    }

    // World에 오디오가 없거나 scene이 끝났으면 emitter 없이 등록한다(재생은 PlayAt·Ignored).
    if (AudioWorldSubsystem* audio = Subsystem()) {
        auto registered = audio->RegisterEmitter(WorldLocation(), WorldQuaternion());
        emitter_ = registered ? registered.Value() : AudioEmitterId{};
    }

    return Result<void>::Success();
}

void AudioComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Audio) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    // 최소 fade로 멈춘다(fade 0은 click — 스냅숏이 PCM을 쥐므로 fade 동안 수명 문제가 없다).
    // emitter를 놓으면 붙은 재생도 끝난다. 로드 대기는 해제(OnUnregister)가 놓는다.
    StopPlayback(audio::DefaultStopFadeFrames);
    if (AudioWorldSubsystem* audio = Subsystem(); audio != nullptr && emitter_.IsValid()) {
        audio->UnregisterEmitter(emitter_);
    }

    emitter_ = AudioEmitterId{};
}

void AudioComponent::OnTransformUpdated() noexcept {
    if (!emitter_.IsValid()) {
        return;
    }

    if (AudioWorldSubsystem* audio = Subsystem()) {
        // 회전만 바뀐 때도 보낸다(상자·캡슐·원뿔 감쇠의 축 — 3.42.2절).
        audio->UpdateEmitter(emitter_, WorldLocation(), WorldQuaternion());
    }
}

} // namespace rocks
