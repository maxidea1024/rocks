#include "AudioDeviceContext.h"
#include "AudioEngineSettingsInternal.h"
#include "ValueRange.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/ReverbZone.generated.h>

// 리버브 존이다(Docs/Design/AudioSystem 3.48.5절 AU7h2a, UE GetAudioVolumeSettings·
// UpdateAudioVolumeEffects). 영역 표 원본은 게임 쪽이 들고 제어 첫 묶음에 전체, 그 뒤로 증분을
// 싣는다. 제어 쪽이 리스너 영역·장치 리버브·효과 교체를 정한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogAudioReverbZones{"AudioReverbZones"};

bool IsValidShape(const VolumeShape& shape) noexcept {
    return static_cast<bool>(TryDistanceToVolume(shape, shape.center));
}

void PushZoneUpdate(ControlBatch* batch, bool& fullSync, ReverbZoneUpdateKind kind, uint64 id,
                    AudioSceneId scene, const VolumeShape& shape,
                    const ReverbZoneRef& value) noexcept {
    // 제어가 없거나 묶음에 넣지 못하면 다음 묶음에 전체를 다시 보낸다(상태 — 3.48.5절).
    if (batch == nullptr || fullSync) {
        return;
    }

    ReverbZoneUpdate update;
    update.kind = kind;
    update.id = id;
    update.scene = scene.index;
    update.sceneEpoch = scene.epoch;
    update.shape = shape;
    update.value = value;
    if (!batch->zoneUpdates.TryPushBack(Move(update))) {
        fullSync = true;
    }
}

} // namespace

Result<void> ValidateZoneInteriorSettings(const ZoneInteriorSettings& settings) noexcept {
    using engine_audio_detail::IsFiniteInRange;
    constexpr float MaxSeconds = NumericLimits<float>::Max();
    const bool valid =
        IsFiniteInRange(settings.exteriorVolume, 0.0f, 1.0f) &&
        IsFiniteInRange(settings.exteriorTime, 0.0f, MaxSeconds) &&
        IsFiniteInRange(settings.exteriorLowPassFrequency, 0.0f, MaxAttenuationFilterFrequency) &&
        IsFiniteInRange(settings.exteriorLowPassTime, 0.0f, MaxSeconds) &&
        IsFiniteInRange(settings.interiorVolume, 0.0f, 1.0f) &&
        IsFiniteInRange(settings.interiorTime, 0.0f, MaxSeconds) &&
        IsFiniteInRange(settings.interiorLowPassFrequency, 0.0f, MaxAttenuationFilterFrequency) &&
        IsFiniteInRange(settings.interiorLowPassTime, 0.0f, MaxSeconds);
    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ValidateReverbZoneValue(const ReverbZoneValue& value) noexcept {
    if (!math::IsFinite(value.priority) || value.overrideCount > MaxZoneBusOverrides) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReverbSettingsValue reverb;
    reverb.apply = value.applyReverb;
    reverb.preset = value.preset;
    reverb.volume = value.reverbVolume;
    reverb.fadeSeconds = value.reverbFadeSeconds;
    if (auto valid = ValidateReverbSettingsValue(reverb); !valid) {
        return valid;
    }

    if (auto valid = ValidateZoneInteriorSettings(value.interior); !valid) {
        return valid;
    }

    for (uint32 index = 0; index < value.overrideCount; ++index) {
        const ZoneBusOverrideValue& entry = value.overrides[index];
        if (!entry.bus || !engine_audio_detail::IsFiniteInRange(entry.crossfadeSeconds, 0.0f,
                                                                NumericLimits<float>::Max())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateMixBusChain(*entry.bus.Get()); !valid) {
            return valid;
        }

        if (entry.chain) {
            if (auto valid = ValidateBusEffectChainValue(*entry.chain.Get()); !valid) {
                return valid;
            }
        }
    }

    return Result<void>::Success();
}

bool SameReverbZoneValue(const ReverbZoneValue& a, const ReverbZoneValue& b) noexcept {
    const auto sameReverb = [](const audio::ReverbEffectParams& x,
                               const audio::ReverbEffectParams& y) noexcept {
        return x.bypassEarlyReflections == y.bypassEarlyReflections &&
               x.reflectionsDelay == y.reflectionsDelay && x.gainHf == y.gainHf &&
               x.reflectionsGain == y.reflectionsGain &&
               x.bypassLateReflections == y.bypassLateReflections && x.lateDelay == y.lateDelay &&
               x.decayTime == y.decayTime && x.density == y.density && x.diffusion == y.diffusion &&
               x.airAbsorptionGainHf == y.airAbsorptionGainHf && x.decayHfRatio == y.decayHfRatio &&
               x.lateGain == y.lateGain && x.gain == y.gain;
    };
    const ZoneInteriorSettings& ia = a.interior;
    const ZoneInteriorSettings& ib = b.interior;
    if (a.priority != b.priority || a.applyReverb != b.applyReverb ||
        a.reverbVolume != b.reverbVolume || a.reverbFadeSeconds != b.reverbFadeSeconds ||
        a.preset.HasValue() != b.preset.HasValue() || a.overrideCount != b.overrideCount ||
        ia.exteriorVolume != ib.exteriorVolume || ia.exteriorTime != ib.exteriorTime ||
        ia.exteriorLowPassFrequency != ib.exteriorLowPassFrequency ||
        ia.exteriorLowPassTime != ib.exteriorLowPassTime ||
        ia.interiorVolume != ib.interiorVolume || ia.interiorTime != ib.interiorTime ||
        ia.interiorLowPassFrequency != ib.interiorLowPassFrequency ||
        ia.interiorLowPassTime != ib.interiorLowPassTime) {
        return false;
    }

    if (a.preset.HasValue() && (a.preset.Value().presetKey != b.preset.Value().presetKey ||
                                !sameReverb(a.preset.Value().params, b.preset.Value().params))) {
        return false;
    }

    // 버스·체인은 같은 스냅숏(공유 참조)일 때만 같다.
    for (uint32 index = 0; index < a.overrideCount; ++index) {
        const ZoneBusOverrideValue& x = a.overrides[index];
        const ZoneBusOverrideValue& y = b.overrides[index];
        if (x.bus.Get() != y.bus.Get() || x.chain.Get() != y.chain.Get() ||
            x.crossfadeSeconds != y.crossfadeSeconds) {
            return false;
        }
    }

    return true;
}

// --- 게임 쪽(AudioEngineSubsystem) ---

Result<uint64> AudioEngineSubsystem::RegisterReverbZone(AudioSceneId scene,
                                                        const VolumeShape& shape,
                                                        const ReverbZoneValue& value) noexcept {
    using Registered = Result<uint64>;
    if (!IsLiveScene(scene) || !IsValidShape(shape)) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateReverbZoneValue(value); !valid) {
        return Registered::Failure(valid.Error());
    }

    if (reverbZones_.Size() >= MaxReverbZones) {
        if (!zoneFullWarned_) {
            zoneFullWarned_ = true;
            Log::Warning(LogAudioReverbZones,
                         "Reverb zone table is full ({Capacity}); further zones are not registered",
                         MaxReverbZones);
        }

        return Registered::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<ReverbZoneValue>::TryMake(allocator_, value);
    if (!made) {
        return Registered::Failure(made.Error());
    }

    GameReverbZone zone;
    zone.id = nextReverbZoneId_++;
    zone.scene = scene;
    zone.shape = shape;
    zone.value = ReverbZoneRef(made.Value());
    if (!reverbZones_.TryPushBack(zone)) {
        return Registered::Failure(ErrorCode::OutOfMemory);
    }

    PushZoneUpdate(drained_ ? nullptr : current_, zonesFullSync_, ReverbZoneUpdateKind::Add,
                   zone.id, zone.scene, zone.shape, zone.value);
    return Registered::Success(zone.id);
}

void AudioEngineSubsystem::UpdateReverbZoneShape(uint64 zone, const VolumeShape& shape) noexcept {
    if (!IsValidShape(shape)) {
        // 영역은 이전 형상으로 남는다(원인을 남긴다).
        if (!zoneShapeWarned_) {
            zoneShapeWarned_ = true;
            Log::Warning(LogAudioReverbZones,
                         "Reverb zone {Zone} got an invalid shape; it keeps its previous shape",
                         zone);
        }

        return;
    }

    for (GameReverbZone& entry : reverbZones_) {
        if (entry.id == zone) {
            entry.shape = shape;
            PushZoneUpdate(drained_ ? nullptr : current_, zonesFullSync_,
                           ReverbZoneUpdateKind::Shape, entry.id, entry.scene, entry.shape,
                           entry.value);
            return;
        }
    }
}

Result<void> AudioEngineSubsystem::UpdateReverbZone(uint64 zone,
                                                    const ReverbZoneValue& value) noexcept {
    if (auto valid = ValidateReverbZoneValue(value); !valid) {
        return valid;
    }

    for (GameReverbZone& entry : reverbZones_) {
        if (entry.id != zone) {
            continue;
        }

        auto made = SharedPtr<ReverbZoneValue>::TryMake(allocator_, value);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        entry.value = ReverbZoneRef(made.Value());
        PushZoneUpdate(drained_ ? nullptr : current_, zonesFullSync_, ReverbZoneUpdateKind::Value,
                       entry.id, entry.scene, entry.shape, entry.value);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void AudioEngineSubsystem::UnregisterReverbZone(uint64 zone) noexcept {
    for (usize index = 0; index < reverbZones_.Size(); ++index) {
        if (reverbZones_[index].id == zone) {
            const GameReverbZone removed = reverbZones_[index];
            (void)reverbZones_.TryRemoveAt(index);
            PushZoneUpdate(drained_ ? nullptr : current_, zonesFullSync_,
                           ReverbZoneUpdateKind::Remove, removed.id, removed.scene, removed.shape,
                           ReverbZoneRef{});
            return;
        }
    }
}

void AudioEngineSubsystem::FillReverbBatch(ControlBatch& batch) noexcept {
    // 리버브 입력(켠 리버브 최상위·기본 리버브)과 영역 표(첫 묶음은 전체)다(3.48.5절).
    if (reverbDirty_) {
        batch.reverbChanged = true;
        const GameActiveReverb* top = TopActiveReverb();
        batch.reverbHasActivated = top != nullptr;
        if (top != nullptr) {
            batch.reverbActivated.apply = true;
            batch.reverbActivated.preset = top->preset;
            batch.reverbActivated.volume = top->volume;
            batch.reverbActivated.fadeSeconds = top->fadeSeconds;
            batch.reverbActivatedPriority = top->priority;
        }

        batch.reverbDefault = defaultReverb_;
        reverbDirty_ = false;
    }

    if (zonesFullSync_) {
        batch.zonesReset = true;
        batch.zoneUpdates.Clear();
        zonesFullSync_ = false;
        for (const GameReverbZone& zone : reverbZones_) {
            PushZoneUpdate(&batch, zonesFullSync_, ReverbZoneUpdateKind::Add, zone.id, zone.scene,
                           zone.shape, zone.value);
        }
    }
}

void AudioEngineSubsystem::RemoveReverbZonesOf(AudioSceneId scene) noexcept {
    for (usize index = 0; index < reverbZones_.Size();) {
        const AudioSceneId owner = reverbZones_[index].scene;
        if (owner.index == scene.index && owner.epoch == scene.epoch) {
            (void)reverbZones_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

// --- 제어 쪽(AudioDeviceContext) ---

const AudioDeviceContext::ControlReverbZone*
AudioDeviceContext::FindReverbZone(uint64 id) const noexcept {
    for (const ControlReverbZone& zone : reverbZones_) {
        if (zone.id == id) {
            return &zone;
        }
    }

    return nullptr;
}

void AudioDeviceContext::SortReverbZones() noexcept {
    // 질의 순서: priority 내림차순, 동률은 id 오름차순(안정 — UE는 불안정, 07장).
    for (usize index = 1; index < reverbZones_.Size(); ++index) {
        for (usize at = index; at > 0; --at) {
            const ControlReverbZone& left = reverbZones_[at - 1];
            const ControlReverbZone& right = reverbZones_[at];
            const float leftPriority = left.value->priority;
            const float rightPriority = right.value->priority;
            if (leftPriority > rightPriority ||
                (leftPriority == rightPriority && left.id < right.id)) {
                break;
            }

            const ControlReverbZone swapped = reverbZones_[at - 1];
            reverbZones_[at - 1] = reverbZones_[at];
            reverbZones_[at] = swapped;
        }
    }
}

void AudioDeviceContext::ApplyReverbZoneUpdates(const ControlBatch& batch) noexcept {
    if (batch.reverbChanged) {
        reverbHasActivated_ = batch.reverbHasActivated;
        reverbActivated_ = batch.reverbActivated;
        reverbActivatedPriority_ = batch.reverbActivatedPriority;
        reverbDefault_ = batch.reverbDefault;
    }

    if (batch.zonesReset) {
        reverbZones_.Clear();
    }

    for (const ReverbZoneUpdate& update : batch.zoneUpdates) {
        ControlReverbZone* found = nullptr;
        usize at = 0;
        for (; at < reverbZones_.Size(); ++at) {
            if (reverbZones_[at].id == update.id) {
                found = &reverbZones_[at];
                break;
            }
        }

        if (update.kind == ReverbZoneUpdateKind::Remove) {
            if (found != nullptr) {
                (void)reverbZones_.TryRemoveAt(at);
            }

            continue;
        }

        if (found == nullptr) {
            if (update.kind != ReverbZoneUpdateKind::Add ||
                !reverbZones_.TryPushBack(ControlReverbZone{})) {
                continue;
            }

            found = &reverbZones_[reverbZones_.Size() - 1];
            found->id = update.id;
            found->scene = update.scene;
            found->sceneEpoch = update.sceneEpoch;
        }

        found->shape = update.shape;
        if (update.value) {
            found->value = update.value;
        }
    }

    SortReverbZones();
}

void AudioDeviceContext::RemoveReverbZonesOf(uint32 scene, uint32 epoch) noexcept {
    for (usize index = 0; index < reverbZones_.Size();) {
        if (reverbZones_[index].scene == scene && reverbZones_[index].sceneEpoch == epoch) {
            (void)reverbZones_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

uint64 AudioDeviceContext::QueryReverbZone(uint32 scene, const Vec3d& point,
                                           uint64 current) const noexcept {
    // 질의 순서의 첫 "안" 영역(UE GetAudioVolumeSettings). 지금 영역은 앞 순서에 안인 영역이 없고
    // 거리 ≤ hysteresis면 남는다(Rocks — 3.48.5절).
    const uint32 epoch = scenes_[scene].epoch;
    for (const ControlReverbZone& zone : reverbZones_) {
        if (zone.scene != scene || zone.sceneEpoch != epoch) {
            continue;
        }

        auto distance = TryDistanceToVolume(zone.shape, point);
        if (!distance) {
            continue;
        }

        if (distance.Value() <= 0.0) {
            return zone.id;
        }

        if (zone.id == current && distance.Value() <= ReverbZoneExitHysteresis) {
            return current;
        }
    }

    return 0;
}

void AudioDeviceContext::SetZoneChainOverride(uint64 busKey, const BusEffectChainRef& chain,
                                              float seconds) noexcept {
    ControlCommand command;
    command.type = chain ? ControlCommandType::SetBusEffectChainOverride
                         : ControlCommandType::ClearBusEffectChainOverride;
    command.busKey = busKey;
    command.effectChain = chain;
    command.effectSerial = chain && chain.Get()->serial != 0 ? chain.Get()->serial : 0u;
    command.seconds = seconds;
    ApplyBusEffectChainOverride(command);
}

void AudioDeviceContext::UpdateReverbZones(uint64 now) noexcept {
    // 리스너 영역(scene마다) → 장치 리버브 선택(UE UpdateAudioVolumeEffects) → 효과 교체.
    bool has = false;
    bool usingDefault = true;
    float bestPriority = 0.0f;
    const ControlReverbZone* best = nullptr;
    ReverbSettingsValue reverb = reverbDefault_;
    for (uint32 scene = 0; scene < scenes_.Size(); ++scene) {
        ControlScene& state = scenes_[scene];
        if (state.epoch == 0 || !state.listenerSet) {
            state.reverbZone = 0;
            continue;
        }

        state.reverbZone = QueryReverbZone(scene, state.listenerPosition, state.reverbZone);
        const ControlReverbZone* zone = FindReverbZone(state.reverbZone);
        if (has && (zone == nullptr || (!usingDefault && zone->value->priority <= bestPriority))) {
            continue;
        }

        has = true;
        best = zone;
        bestPriority = zone != nullptr ? zone->value->priority : 0.0f;
        if (zone != nullptr && zone->value->applyReverb) {
            reverb.apply = true;
            reverb.preset = zone->value->preset;
            reverb.volume = zone->value->reverbVolume;
            reverb.fadeSeconds = zone->value->reverbFadeSeconds;
            usingDefault = false;
        } else {
            reverb = reverbDefault_;
        }
    }

    if (reverbHasActivated_ && (reverbActivatedPriority_ > bestPriority || usingDefault)) {
        reverb = reverbActivated_;
    }

    ApplyReverbTarget(reverb, now);

    // 효과 교체(UE 5003–5040): 장치 영역이나 그 값이 바뀌면 이전 것을 풀고 새 것을 건다.
    const uint64 zoneId = best != nullptr ? best->id : 0u;
    const ReverbZoneRef zoneValue = best != nullptr ? best->value : ReverbZoneRef{};
    if (zoneId == deviceZone_ && zoneValue.Get() == deviceZoneValue_.Get()) {
        return;
    }

    if (deviceZoneValue_) {
        const ReverbZoneValue& previous = *deviceZoneValue_.Get();
        for (uint32 index = 0; index < previous.overrideCount; ++index) {
            const ZoneBusOverrideValue& entry = previous.overrides[index];
            SetZoneChainOverride(entry.bus.Get()->Key(), BusEffectChainRef{},
                                 entry.crossfadeSeconds);
        }
    }

    if (zoneValue) {
        const ReverbZoneValue& next = *zoneValue.Get();
        for (uint32 index = 0; index < next.overrideCount; ++index) {
            const ZoneBusOverrideValue& entry = next.overrides[index];
            if (entry.chain && entry.chain.Get()->count != 0) {
                SetZoneChainOverride(entry.bus.Get()->Key(), entry.chain, entry.crossfadeSeconds);
            }
        }
    }

    deviceZone_ = zoneId;
    deviceZoneValue_ = zoneValue;
    stats_.reverbZoneId = zoneId;
}

} // namespace rocks
