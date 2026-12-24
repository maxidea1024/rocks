#include "AudioDeviceContext.h"
#include "AudioEngineSettingsInternal.h"
#include "ControlBatch.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioInspection.h>
#include <EngineAudio/AudioSpatialization.h>

// 도는 재생 들여다보기와 소리 끄기·solo다(Docs/Design/AudioSystem 3.61.3절 AU8b1).
namespace rocks {

namespace {

// 배포한 게임에서는 소리를 끄고 켜지 못한다.
#if ROCKS_BUILD_RELEASE && !ROCKS_WITH_EDITOR
constexpr bool AuditionAvailable = false;
#else
constexpr bool AuditionAvailable = true;
#endif

constexpr uint32 MaxControlMixSnapshots =
    engine_audio_detail::MaxControlMixes + engine_audio_detail::MaxGlobalBusValues;

} // namespace

// --- SoundAudition ---

bool SoundAudition::Contains(const List& list, AssetId sound) noexcept {
    for (uint32 index = 0; index < list.count; ++index) {
        if (list.sounds[index] == sound) {
            return true;
        }
    }

    return false;
}

Result<bool> SoundAudition::Set(List& list, AssetId sound, bool value) noexcept {
    if (sound.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < list.count; ++index) {
        if (list.sounds[index] != sound) {
            continue;
        }

        if (value) {
            return Result<bool>::Success(false);
        }

        list.sounds[index] = list.sounds[--list.count];
        return Result<bool>::Success(true);
    }

    if (!value) {
        return Result<bool>::Success(false);
    }

    if (list.count >= MaxAuditionSounds) {
        return Result<bool>::Failure(ErrorCode::CapacityExceeded);
    }

    list.sounds[list.count++] = sound;
    return Result<bool>::Success(true);
}

bool SoundAudition::IsMuted(AssetId sound) const noexcept {
    return Contains(muted_, sound);
}

bool SoundAudition::IsSolo(AssetId sound) const noexcept {
    return Contains(solo_, sound);
}

bool SoundAudition::Silences(AssetId sound) const noexcept {
    return Contains(muted_, sound) || (solo_.count != 0 && !Contains(solo_, sound));
}

Result<bool> SoundAudition::SetMuted(AssetId sound, bool muted) noexcept {
    return Set(muted_, sound, muted);
}

Result<bool> SoundAudition::SetSolo(AssetId sound, bool solo) noexcept {
    return Set(solo_, sound, solo);
}

void SoundAudition::Clear() noexcept {
    muted_.count = 0;
    solo_.count = 0;
}

// --- 게임 쪽 ---

Result<void> AudioEngineSubsystem::BeginInspection() noexcept {
    if (!playbackSnapshots_.TryReserve(MaxPlaybacks) ||
        !listenerSnapshots_.TryReserve(MaxAudioScenes) ||
        !controlMixSnapshots_.TryReserve(MaxControlMixSnapshots) ||
        !playbackEnds_.TryReserve(MaxPlaybackEnds)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ++inspections_;
    return Result<void>::Success();
}

void AudioEngineSubsystem::EndInspection() noexcept {
    ROCKS_ASSERT(inspections_ != 0);
    if (inspections_ == 0 || --inspections_ != 0) {
        return;
    }

    snapshotsReceived_ = false;
    playbackSnapshots_.Empty();
    listenerSnapshots_.Empty();
    controlMixSnapshots_.Empty();
    playbackEnds_.Empty();
}

void AudioEngineSubsystem::PrepareInspection(ControlBatch& batch) noexcept {
    if (inspections_ == 0) {
        // 끈 뒤에는 돌아가며 쓰는 묶음마다 앞서 잡은 메모리를 놓는다.
        batch.playbackSnapshots.Empty();
        batch.listenerSnapshots.Empty();
        batch.controlMixSnapshots.Empty();
    }

    // 제어 스레드가 할당하지 않도록 여기서 잡는다. 잡지 못하면 이번 묶음만 거른다.
    batch.inspecting = inspections_ != 0 && batch.playbackSnapshots.TryReserve(MaxPlaybacks) &&
                       batch.listenerSnapshots.TryReserve(MaxAudioScenes) &&
                       batch.controlMixSnapshots.TryReserve(MaxControlMixSnapshots);
    if (auditionDirty_) {
        batch.auditionChanged = true;
        batch.audition = audition_;
        auditionDirty_ = false;
    }
}

void AudioEngineSubsystem::CollectInspection(ControlBatch& batch) noexcept {
    if (inspections_ == 0 || !batch.inspecting) {
        return;
    }

    snapshotsReceived_ = true;
    // 배열을 맞바꾼다(앞서 받은 배열은 묶음이 다시 쓴다).
    const auto exchange = [](auto& left, auto& right) noexcept {
        auto kept = Move(left);
        left = Move(right);
        right = Move(kept);
    };
    exchange(playbackSnapshots_, batch.playbackSnapshots);
    exchange(listenerSnapshots_, batch.listenerSnapshots);
    exchange(controlMixSnapshots_, batch.controlMixSnapshots);

    // 순번과 컴포넌트는 게임 쪽이 안다. 그 사이 게임이 놓은 재생은 뺀다.
    usize kept = 0;
    for (usize index = 0; index < playbackSnapshots_.Size(); ++index) {
        const GamePlayback* playback = FindLive(playbackSnapshots_[index].handle);
        if (playback == nullptr) {
            continue;
        }

        playbackSnapshots_[index].order = playback->order;
        playbackSnapshots_[index].component = playback->component;
        if (kept != index) {
            playbackSnapshots_[kept] = playbackSnapshots_[index];
        }

        ++kept;
    }

    if (kept != playbackSnapshots_.Size()) {
        (void)playbackSnapshots_.TryRemoveAt(kept, playbackSnapshots_.Size() - kept);
    }
}

void AudioEngineSubsystem::RecordPlaybackEnd(const GamePlayback& playback,
                                             const PlaybackEvent& event) noexcept {
    if (inspections_ == 0) {
        return;
    }

    if (playbackEnds_.Size() >= MaxPlaybackEnds) {
        (void)playbackEnds_.TryRemoveAt(0, MaxPlaybackEnds / 2);
    }

    AudioPlaybackEnd end;
    end.serial = nextPlaybackEndSerial_++;
    end.order = playback.order;
    end.component = playback.component;
    end.handle = event.handle;
    end.asset = playback.asset;
    end.scene = AudioSceneId{playback.scene, playback.sceneEpoch};
    end.reason = event.reason;
    end.mixFrame = event.mixFrame;
    (void)playbackEnds_.TryPushBack(end);
}

Result<void> AudioEngineSubsystem::SetSoundMuted(AssetId sound, bool muted) noexcept {
    if (!AuditionAvailable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto changed = audition_.SetMuted(sound, muted);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    auditionDirty_ = auditionDirty_ || changed.Value();
    return Result<void>::Success();
}

Result<void> AudioEngineSubsystem::SetSoundSolo(AssetId sound, bool solo) noexcept {
    if (!AuditionAvailable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto changed = audition_.SetSolo(sound, solo);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    auditionDirty_ = auditionDirty_ || changed.Value();
    return Result<void>::Success();
}

void AudioEngineSubsystem::ClearMutesAndSolos() noexcept {
    auditionDirty_ = auditionDirty_ || !audition_.IsEmpty();
    audition_.Clear();
}

AudioReverbZoneSnapshot AudioEngineSubsystem::ReverbZoneAt(uint32 index) const noexcept {
    AudioReverbZoneSnapshot snapshot;
    if (index >= reverbZones_.Size()) {
        return snapshot;
    }

    const GameReverbZone& zone = reverbZones_[index];
    snapshot.id = zone.id;
    snapshot.scene = zone.scene;
    snapshot.shape = zone.shape;
    snapshot.priority = zone.value->priority;
    snapshot.applyReverb = zone.value->applyReverb;
    return snapshot;
}

void AudioEngineSubsystem::SetVisualizedPlayback(PlaybackHandle handle) noexcept {
    visualizedPlayback_ = handle;
}

PlaybackHandle AudioEngineSubsystem::VisualizedPlayback() const noexcept {
    return FindLive(visualizedPlayback_) != nullptr ? visualizedPlayback_ : PlaybackHandle{};
}

AudioVisualizationSettings AudioEngineSubsystem::VisualizationSettings() const noexcept {
#if ROCKS_DEBUG_DRAWING
    AudioVisualizationSettings settings = boundSettings_ != nullptr
                                              ? engine_audio_detail::VisualizationFromSettings()
                                              : AudioVisualizationSettings{};
    if (visualizationRequested_) {
        settings.enabled = true;
        settings.attenuation = settings.attenuation || VisualizedPlayback().IsValid();
    }

    return settings;
#else
    return AudioVisualizationSettings{};
#endif
}

Result<AssetId> AudioEngineSubsystem::ResolveSoundAsset(StringView text) const noexcept {
    if (auto parsed = AssetId::TryParse(text)) {
        return parsed;
    }

    if (soundPathResolver_.IsBound()) {
        return soundPathResolver_.Execute(text);
    }

    if (assets_ == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    return assets_->Manager().FindByPath(text);
}

// --- 제어 쪽 ---

void AudioDeviceContext::ApplyAudition(const ControlBatch& batch) noexcept {
    if (!batch.auditionChanged) {
        return;
    }

    audition_ = batch.audition;
    for (Record& record : records_) {
        if (record.state == RecordState::Inactive) {
            continue;
        }

        const bool silenced = audition_.Silences(record.sound.Get()->asset);
        if (silenced != record.silenced) {
            record.silenced = silenced;
            record.paramsDirty = true;
        }
    }
}

PlaybackActivity AudioDeviceContext::ActivityOf(const Record& record) noexcept {
    if (record.stopRequested) {
        return PlaybackActivity::Stopping;
    }

    switch (record.state) {
    case RecordState::Submitted:
        return record.started ? PlaybackActivity::Playing : PlaybackActivity::Waiting;
    case RecordState::Voiceless:
        return PlaybackActivity::Voiceless;
    case RecordState::Virtual:
        return PlaybackActivity::Virtual;
    case RecordState::Inactive:
    case RecordState::Deferred:
    case RecordState::BeatPending:
        break;
    }

    return PlaybackActivity::Waiting;
}

void AudioDeviceContext::FillInspection(ControlBatch& batch, uint64 now) noexcept {
    mixer_.SetVoiceMetering(batch.inspecting);
    // 켠 첫 묶음에는 지난번에 읽지 않고 남은 크기가 있다. 비우기만 한다.
    const bool stalePeaks = !inspectedLastBatch_;
    inspectedLastBatch_ = batch.inspecting;
    if (!batch.inspecting) {
        return;
    }

    const double secondsPerFrame = 1.0 / static_cast<double>(mixer_.Config().sampleRate);
    batch.playbackSnapshots.Clear();
    for (uint32 slot = 0; slot < records_.Size(); ++slot) {
        const Record& record = records_[slot];
        if (record.state == RecordState::Inactive) {
            continue;
        }

        const SoundPlayable& playable = *record.sound.Get();
        const audio::AudioVoiceParams params = ParamsFor(record, now);
        AudioPlaybackSnapshot snapshot;
        snapshot.handle = PlaybackHandle{slot, record.generation};
        snapshot.asset = playable.asset;
        snapshot.scene = AudioSceneId{record.scene, record.sceneEpoch};
        snapshot.activity = ActivityOf(record);
        snapshot.paused = record.paused;
        snapshot.silenced = record.silenced;
        snapshot.positioned = record.placement != PlayPlacement::NonSpatial;
        if (snapshot.positioned) {
            snapshot.position = SourcePositionOf(record, &snapshot.rotation);
            snapshot.distance = static_cast<float>(math::Sqrt(ListenerDistanceSquared(record)));
        }

        if (record.placement == PlayPlacement::Emitter) {
            snapshot.emitter = record.emitter;
        }

        if (record.spatialized) {
            snapshot.maxDistance =
                AudibleRange(playable.attenuation.Value(), virtual_.maxWorldDistance);
            snapshot.attenuation = record.spatial.attenuationGain;
        }

        if (record.placement != PlayPlacement::NonSpatial && playable.attenuation.HasValue() &&
            playable.attenuation.Value().attenuate) {
            const SoundAttenuation& attenuation = playable.attenuation.Value();
            snapshot.attenuated = true;
            snapshot.area.shape = attenuation.shape;
            snapshot.area.extents = attenuation.shapeExtents;
            snapshot.area.falloffDistance = attenuation.distance.falloffDistance;
            snapshot.area.coneOffset = attenuation.coneOffset;
            snapshot.area.coneSphereRadius = attenuation.coneSphereRadius;
            snapshot.area.coneSphereFalloffDistance = attenuation.coneSphereFalloffDistance;
        }

        snapshot.volume = record.estimate;
        snapshot.occlusionVolume = record.occlusionVolume.At(RecordNow(record, now));
        snapshot.occluded = record.occluded;
        snapshot.focusVolume = record.focus.volume;
        snapshot.concurrencyScale = record.concurrencyScale;
        snapshot.lowPassHz = params.lowPassCutoffHz;
        snapshot.highPassHz = params.highPassCutoffHz;
        snapshot.pitch = params.pitch;
        snapshot.priority = record.voicePriority;
        snapshot.alwaysPlay = record.alwaysPlay;
        if (record.state == RecordState::Submitted) {
            const float peak = mixer_.TakeVoicePeak(record.voice);
            snapshot.peak = stalePeaks ? 0.0f : peak;
        }

        if (record.category) {
            snapshot.category = record.category->links[0].asset;
        }

        const MixBusRef& bus = record.baseBus ? record.baseBus : playable.bus;
        if (bus) {
            snapshot.bus = bus->links[0].asset;
        }

        snapshot.playedSeconds = record.playbackTime * secondsPerFrame;
        const uint64 at = RecordNow(record, now);
        if (record.state == RecordState::Virtual && at > record.virtualStartFrame) {
            snapshot.virtualSeconds =
                static_cast<double>(at - record.virtualStartFrame) * secondsPerFrame;
        }

        (void)batch.playbackSnapshots.TryPushBack(snapshot);
    }

    batch.listenerSnapshots.Clear();
    for (uint32 index = 0; index < scenes_.Size(); ++index) {
        const ControlScene& scene = scenes_[index];
        if (scene.epoch == 0 || !scene.listenerSet) {
            continue;
        }

        AudioListenerSnapshot listener;
        listener.scene = AudioSceneId{index, scene.epoch};
        listener.position = scene.listenerPosition;
        listener.rotation = scene.listenerRotation;
        listener.reverbZone = scene.reverbZone;
        (void)batch.listenerSnapshots.TryPushBack(listener);
    }

    modulation_.FillMixes(batch.controlMixSnapshots);
}

} // namespace rocks
