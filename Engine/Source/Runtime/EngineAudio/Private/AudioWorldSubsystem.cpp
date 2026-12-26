#include <Engine/Engine.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/SceneComponent.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AudioWorldSubsystem)

namespace rocks {

namespace {

// 만든 component에 options의 값을 넣고 붙인다. 자리가 없으면 소켓에 그대로 놓는다(UE
// KeepRelativeOffset·0 위치).
Result<void> AttachSound(AudioComponent& audio, ObjectHandle attachTo,
                         const SoundAttachOptions& options) noexcept {
    if (auto set = audio.SetVolumeMultiplier(options.volume); !set) {
        return set;
    }

    if (auto set = audio.SetPitchMultiplier(options.pitch); !set) {
        return set;
    }

    AttachmentRules rules;
    if (options.place.HasValue()) {
        if (auto placed = audio.SetRelativeTransform(options.place.Value()); !placed) {
            return placed;
        }

        // 크기는 소리에 쓰이지 않으므로 부모를 따른다.
        rules = {AttachmentRule::KeepWorld, AttachmentRule::KeepWorld,
                 AttachmentRule::KeepRelative};
    }

    return audio.AttachTo(attachTo, rules, options.socket);
}

} // namespace

AudioWorldSubsystem::AudioWorldSubsystem(Allocator& allocator) noexcept {
    (void)allocator;
}

AudioWorldSubsystem::~AudioWorldSubsystem() = default;

WorldSubsystemType AudioWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AudioWorldSubsystem>();
    type.name = "Audio";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<AudioWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // 월드 표시의 글자를 등록하므로, 있으면 먼저 초기화하고 나중에 정리한다.
    static const SubsystemKey debugTexts[] = {SubsystemKeyOf<DebugTextSubsystem>()};
    type.optionalDependencies = Span<const SubsystemKey>(debugTexts);
    return type;
}

Result<void> AudioWorldSubsystem::Initialize(World& world) noexcept {
    // 실패한 Initialize는 Deinitialize를 받지 않으므로 scene을 잡기 전에 한다.
    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>()) {
        if (auto added = texts->AddSource(*this); !added) {
            return added;
        }
    }

    world_ = &world;
    engine_ = GetEngineSubsystem<AudioEngineSubsystem>(world);
    if (engine_ != nullptr) {
        scene_ = engine_->RegisterScene();
    }

    return Result<void>::Success();
}

void AudioWorldSubsystem::OnWorldEndPlay(World& world) noexcept {
    ReleaseWorldSettingsAssets(world);
    ReleaseScene();
}

void AudioWorldSubsystem::Deinitialize(World& world) noexcept {
    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    ReleaseScene();
    engine_ = nullptr;
    world_ = nullptr;
}

void AudioWorldSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    // context.paused는 IsPaused && !singleStep이다(디버그 단일 스텝 frame은 흐른다 — 3.44.1절).
    if (engine_ != nullptr && scene_.IsValid()) {
        engine_->SetSceneWorldPaused(scene_, context.paused);
        UpdateWorldSettings(world);
    }

    Visualize(world);
}

void AudioWorldSubsystem::SyncWorldSettings() noexcept {
    if (engine_ != nullptr && world_ != nullptr && scene_.IsValid()) {
        UpdateWorldSettings(*world_);
    }
}

Result<void> AudioWorldSubsystem::SetPaused(bool paused) noexcept {
    if (engine_ == nullptr) {
        return Result<void>::Success();
    }

    return engine_->SetScenePaused(scene_, paused);
}

void AudioWorldSubsystem::ReleaseScene() noexcept {
    StopVisualizing();
    if (engine_ != nullptr && scene_.IsValid()) {
        engine_->UnregisterScene(scene_);
    }

    if (engine_ != nullptr && changedBaseMix_) {
        engine_->RestoreDefaultBaseMix();
        changedBaseMix_ = false;
    }

    scene_ = AudioSceneId{};
}

Result<PlaybackHandle> AudioWorldSubsystem::Play2D(const SoundSourceRef& sound,
                                                   PlayOptions options) noexcept {
    if (engine_ == nullptr) {
        return Result<PlaybackHandle>::Success(PlaybackHandle{});
    }

    return engine_->Play2DInScene(scene_, sound, Move(options));
}

Result<AudioReadyTicket> AudioWorldSubsystem::PreparePlayback(const SoundSourceRef& sound,
                                                              uint32 startFrame,
                                                              uint32 preRollFrames,
                                                              uint64 deadlineMixFrame) noexcept {
    if (engine_ == nullptr) {
        return Result<AudioReadyTicket>::Success(AudioReadyTicket{});
    }

    AudioReadyOptions options;
    options.deadlineMixFrame = deadlineMixFrame;
    options.scene = scene_;
    return engine_->PreparePlayback(sound, startFrame, preRollFrames, options);
}

Result<PlaybackHandle> AudioWorldSubsystem::PlayAt(const SoundSourceRef& sound,
                                                   const Vec3d& position,
                                                   PlayOptions options) noexcept {
    if (engine_ == nullptr) {
        return Result<PlaybackHandle>::Success(PlaybackHandle{});
    }

    return engine_->PlayAtInScene(scene_, sound, position, Move(options));
}

Result<PlaybackHandle> AudioWorldSubsystem::PlayAt(const SoundSourceRef& sound,
                                                   const Vec3d& position, const Quatd& rotation,
                                                   PlayOptions options) noexcept {
    if (engine_ == nullptr) {
        return Result<PlaybackHandle>::Success(PlaybackHandle{});
    }

    return engine_->PlayAtInScene(scene_, sound, position, rotation, Move(options));
}

Result<PlaybackHandle> AudioWorldSubsystem::PlayAttached(AudioEmitterId emitter,
                                                         const SoundSourceRef& sound,
                                                         PlayOptions options) noexcept {
    if (engine_ == nullptr) {
        return Result<PlaybackHandle>::Success(PlaybackHandle{});
    }

    return engine_->PlayAttachedInScene(scene_, emitter, sound, Move(options));
}

Result<ObjectHandle>
AudioWorldSubsystem::SpawnSoundAttached(ObjectHandle attachTo, const SoundSourceRef& sound,
                                        const SoundAttachOptions& options) noexcept {
    using Spawned = Result<ObjectHandle>;
    if (world_ == nullptr || !sound.IsValid()) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    auto owner = world_->With<SceneComponent>(
        attachTo, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return Spawned::Failure(ErrorCode::InvalidArgument);
    }

    auto added = world_->AddComponent<AudioComponent>(owner.Value());
    if (!added) {
        return Spawned::Failure(added.Error());
    }

    // UE SpawnSoundAttached: 자동 재생 없이 붙이고 파괴 마커를 둔 뒤 재생한다.
    const ObjectHandle component = added.Value();
    auto played = world_->With<AudioComponent>(
        component, [&](AudioComponent& audio) noexcept -> Result<void> {
            audio.autoActivate = false;
            audio.autoDestroy = true;
            if (auto set = audio.SetSound(sound); !set) {
                return set;
            }

            audio.SetMobility(ComponentMobility::Movable);
            if (auto attached = AttachSound(audio, attachTo, options); !attached) {
                return attached;
            }

            if (auto started = audio.Play(); !started) {
                return started;
            }

            return audio.Playback().IsValid() ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::NotReady);
        });
    if (!played) {
        (void)world_->DestroyComponent(component);
        return Spawned::Failure(played.Error());
    }

    return Spawned::Success(component);
}

// 다른 World·엔진 소유 재생은 건드리지 않는다(이 World scene 소유만 — 낡은 handle과 같이 아무 일도
// 하지 않는다).
Result<void> AudioWorldSubsystem::Stop(PlaybackHandle handle, uint32 fadeFrames) noexcept {
    if (!handle.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return Result<void>::Success();
    }

    return engine_->Stop(handle, fadeFrames);
}

Result<void> AudioWorldSubsystem::SetParameter(PlaybackHandle handle, PlaybackParameter parameter,
                                               float value, uint32 rampFrames) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetParameter(handle, parameter, value, rampFrames);
}

Result<void> AudioWorldSubsystem::SetPlaybackPaused(PlaybackHandle handle, bool paused) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetPlaybackPaused(handle, paused);
}

bool AudioWorldSubsystem::IsPlaybackPaused(PlaybackHandle handle) const noexcept {
    return engine_ != nullptr && engine_->IsPlaybackInScene(handle, scene_) &&
           engine_->IsPlaybackPaused(handle);
}

Result<void> AudioWorldSubsystem::SetPlaybackAttenuation(PlaybackHandle handle,
                                                         SoundAttenuationRef attenuation) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetPlaybackAttenuation(handle, Move(attenuation));
}

Result<void> AudioWorldSubsystem::SetParameterValue(PlaybackHandle handle, StringView name,
                                                    const SoundGraphArgument& argument) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetParameterValue(handle, name, argument);
}

Result<void> AudioWorldSubsystem::TriggerParameter(PlaybackHandle handle,
                                                   StringView name) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->TriggerParameter(handle, name);
}

Result<void> AudioWorldSubsystem::AdjustPlaybackVolume(PlaybackHandle handle,
                                                       const PlayFade& fade) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->AdjustPlaybackVolume(handle, fade);
}

Result<void> AudioWorldSubsystem::FadeOutPlayback(PlaybackHandle handle,
                                                  const PlayFade& fade) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->FadeOutPlayback(handle, fade);
}

Result<void> AudioWorldSubsystem::SetBusSend(PlaybackHandle handle, const MixBusRef& bus,
                                             float level) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetBusSend(handle, bus, level);
}

Result<void> AudioWorldSubsystem::SetSignalBusSend(PlaybackHandle handle,
                                                   audio::AudioSignalStage stage,
                                                   const SignalBusTarget& bus,
                                                   float level) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetSignalBusSend(handle, stage, bus, level);
}

Result<void> AudioWorldSubsystem::SetModulationRouting(PlaybackHandle handle,
                                                       audio::ControlDestination destination,
                                                       Span<const ControlModulatorRef> modulators,
                                                       ModulationRouting routing) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->SetModulationRouting(handle, destination, modulators, routing);
}

Result<void>
AudioWorldSubsystem::AddModulationRouting(PlaybackHandle handle,
                                          audio::ControlDestination destination,
                                          Span<const ControlModulatorRef> modulators) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->AddModulationRouting(handle, destination, modulators);
}

Result<void>
AudioWorldSubsystem::RemoveModulationRouting(PlaybackHandle handle,
                                             audio::ControlDestination destination,
                                             Span<const ControlModulatorRef> modulators) noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return handle.IsValid() ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->RemoveModulationRouting(handle, destination, modulators);
}

PlaybackStatus AudioWorldSubsystem::Status(PlaybackHandle handle) const noexcept {
    if (engine_ == nullptr || !engine_->IsPlaybackInScene(handle, scene_)) {
        return PlaybackStatus::Finished;
    }

    return engine_->Status(handle);
}

void AudioWorldSubsystem::SetListener(const Vec3d& position, const Quatd& rotation) noexcept {
    if (engine_ != nullptr) {
        engine_->SetSceneListener(scene_, position, rotation);
    }
}

void AudioWorldSubsystem::SetListenerAttenuationPosition(const Optional<Vec3d>& position) noexcept {
    if (engine_ != nullptr) {
        engine_->SetSceneListenerAttenuation(scene_, position);
    }
}

AudioListenerPlace AudioWorldSubsystem::Listener() const noexcept {
    return engine_ != nullptr ? engine_->SceneListener(scene_) : AudioListenerPlace{};
}

Result<AudioEmitterId> AudioWorldSubsystem::RegisterEmitter(const Vec3d& position,
                                                            const Quatd& rotation) noexcept {
    if (engine_ == nullptr) {
        return Result<AudioEmitterId>::Failure(ErrorCode::InvalidArgument);
    }

    return engine_->RegisterEmitter(scene_, position, rotation);
}

void AudioWorldSubsystem::UpdateEmitter(AudioEmitterId emitter, const Vec3d& position,
                                        const Quatd& rotation) noexcept {
    if (engine_ != nullptr) {
        engine_->UpdateEmitter(emitter, position, rotation);
    }
}

Result<void> AudioWorldSubsystem::SetDefaultReverb(const ReverbSettingsValue& settings) noexcept {
    if (engine_ == nullptr) {
        return Result<void>::Success();
    }

    // 먼저 지금 World 설정을 걸어야 다음 프레임의 첫 읽기가 이 값을 덮지 않는다.
    SyncWorldSettings();
    auto set = engine_->SetSceneDefaultReverb(scene_, settings);
    codeReverb_ = codeReverb_ || set.IsOk();
    return set;
}

Result<uint64> AudioWorldSubsystem::RegisterReverbZone(const VolumeShape& shape,
                                                       const ReverbZoneValue& value) noexcept {
    return engine_ != nullptr ? engine_->RegisterReverbZone(scene_, shape, value)
                              : Result<uint64>::Failure(ErrorCode::InvalidArgument);
}

void AudioWorldSubsystem::UpdateReverbZoneShape(uint64 zone, const VolumeShape& shape) noexcept {
    if (engine_ != nullptr) {
        engine_->UpdateReverbZoneShape(zone, shape);
    }
}

Result<void> AudioWorldSubsystem::UpdateReverbZone(uint64 zone,
                                                   const ReverbZoneValue& value) noexcept {
    return engine_ != nullptr ? engine_->UpdateReverbZone(zone, value) : Result<void>::Success();
}

Result<void>
AudioWorldSubsystem::SetDefaultInteriorSettings(const ZoneInteriorSettings& settings) noexcept {
    SyncWorldSettings();
    return engine_ != nullptr ? engine_->SetSceneDefaultInterior(scene_, settings)
                              : Result<void>::Success();
}

void AudioWorldSubsystem::UnregisterReverbZone(uint64 zone) noexcept {
    if (engine_ != nullptr) {
        engine_->UnregisterReverbZone(zone);
    }
}

Result<void> AudioWorldSubsystem::SetBaseMix(const MixSnapshotRef& mix) noexcept {
    if (engine_ == nullptr) {
        return Result<void>::Success();
    }

    SyncWorldSettings();
    auto set = engine_->SetBaseMix(mix);
    changedBaseMix_ = changedBaseMix_ || (set && mix);
    codeMix_ = codeMix_ || set.IsOk();
    return set;
}

void AudioWorldSubsystem::SetOcclusionQuery(AudioOcclusionQuery* query) noexcept {
    if (engine_ != nullptr) {
        engine_->SetSceneOcclusionQuery(scene_, query);
    }
}

void AudioWorldSubsystem::UnregisterEmitter(AudioEmitterId emitter) noexcept {
    if (engine_ != nullptr) {
        engine_->UnregisterEmitter(emitter);
    }
}

} // namespace rocks
