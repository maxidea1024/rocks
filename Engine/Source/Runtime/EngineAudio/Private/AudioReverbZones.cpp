#include "AudioDeviceContext.h"
#include "AudioEngineSettingsInternal.h"
#include "ValueRange.h"

#include <AudioAssets/AudioObjectKey.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAudio/AudioEngineSubsystem.h>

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

    if (value.sendCount > MaxZoneBusSends) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < value.sendCount; ++index) {
        if (auto valid = ValidateMixBusSendValue(value.sends[index].send); !valid) {
            return valid;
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

    if (a.preset.HasValue()) {
        const ReverbPresetValue& pa = a.preset.Value();
        const ReverbPresetValue& pb = b.preset.Value();
        if (pa.presetKey != pb.presetKey || !sameReverb(pa.params, pb.params) ||
            pa.kind != pb.kind || pa.impulse.Get() != pb.impulse.Get() ||
            pa.convolutionBlockFrames != pb.convolutionBlockFrames) {
            return false;
        }
    }

    // 버스·체인·곡선은 같은 스냅숏(공유 참조)일 때만 같다.
    if (a.sendCount != b.sendCount) {
        return false;
    }

    for (uint32 index = 0; index < a.sendCount; ++index) {
        const ZoneBusSendValue& x = a.sends[index];
        const ZoneBusSendValue& y = b.sends[index];
        if (x.listenerInside != y.listenerInside || x.send.bus.Get() != y.send.bus.Get() ||
            x.send.levelCurve.Get() != y.send.levelCurve.Get() ||
            !(static_cast<const MixBusSendSettings&>(x.send) == y.send)) {
            return false;
        }
    }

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

Result<void>
AudioEngineSubsystem::SetDefaultInteriorSettings(const ZoneInteriorSettings& settings) noexcept {
    if (auto valid = ValidateZoneInteriorSettings(settings); !valid) {
        return valid;
    }

    defaultInterior_ = settings;
    reverbDirty_ = true;
    return Result<void>::Success();
}

Result<void>
AudioEngineSubsystem::SetSceneDefaultReverb(AudioSceneId scene,
                                            const ReverbSettingsValue& settings) noexcept {
    if (auto valid = ValidateReverbSettingsValue(settings); !valid) {
        return valid;
    }

    if (!IsLiveScene(scene)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scenes_[scene.index].defaultReverb = settings;
    reverbDirty_ = true;
    return Result<void>::Success();
}

Result<void>
AudioEngineSubsystem::SetSceneDefaultInterior(AudioSceneId scene,
                                              const ZoneInteriorSettings& settings) noexcept {
    if (auto valid = ValidateZoneInteriorSettings(settings); !valid) {
        return valid;
    }

    if (!IsLiveScene(scene)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scenes_[scene.index].defaultInterior = settings;
    reverbDirty_ = true;
    return Result<void>::Success();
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
        batch.interiorDefault = defaultInterior_;
        reverbDirty_ = false;
        batch.sceneReverbDefaults.Clear();
        for (uint32 index = 0; index < scenes_.Size(); ++index) {
            const GameScene& scene = scenes_[index];
            if (scene.epoch == 0 || (!scene.defaultReverb && !scene.defaultInterior)) {
                continue;
            }

            SceneReverbDefaults defaults;
            defaults.scene = index;
            defaults.sceneEpoch = scene.epoch;
            defaults.reverb = scene.defaultReverb;
            defaults.interior = scene.defaultInterior;
            // 넣지 못하면 다음 묶음에 전체를 다시 보낸다.
            if (!batch.sceneReverbDefaults.TryPushBack(Move(defaults))) {
                reverbDirty_ = true;
            }
        }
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
        defaultInterior_ = batch.interiorDefault;
        // 용량은 Initialize가 잡았다(scene 수).
        sceneReverbDefaults_.Clear();
        for (const SceneReverbDefaults& defaults : batch.sceneReverbDefaults) {
            (void)sceneReverbDefaults_.TryPushBack(defaults);
        }

        // 존 밖에 가만히 있는 소리도 새 영역 밖 설정을 받는다.
        zonesMoved_ = true;
    }

    // 추가·형상·빼기는 재생 영역을 다시 질의하게 한다(값만 바뀐 갱신은 아니다 — UE와 같음).
    if (batch.zonesReset) {
        reverbZones_.Clear();
        zonesMoved_ = true;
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

        zonesMoved_ = zonesMoved_ || update.kind != ReverbZoneUpdateKind::Value;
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

namespace {

float InteriorProgress(uint64 now, uint64 start, uint64 end) noexcept {
    // UE FListener::Interpolate(3315): 시작 전 0, 끝 이후 1, 사이는 선형이다(mix frame).
    if (now < start) {
        return 0.0f;
    }

    if (now >= end) {
        return 1.0f;
    }

    return math::Clamp(static_cast<float>(now - start) / static_cast<float>(end - start), 0.0f,
                       1.0f);
}

float LerpTo(float from, float to, float t) noexcept {
    return from + (to - from) * t;
}

} // namespace

const SceneReverbDefaults* AudioDeviceContext::FindSceneDefaults(uint32 scene) const noexcept {
    for (const SceneReverbDefaults& defaults : sceneReverbDefaults_) {
        if (defaults.scene == scene && defaults.sceneEpoch == scenes_[scene].epoch) {
            return &defaults;
        }
    }

    return nullptr;
}

const ReverbSettingsValue& AudioDeviceContext::DefaultReverbOf(uint32 scene) const noexcept {
    const SceneReverbDefaults* defaults = FindSceneDefaults(scene);
    return defaults != nullptr && defaults->reverb ? defaults->reverb.Value() : reverbDefault_;
}

const ZoneInteriorSettings& AudioDeviceContext::DefaultInteriorOf(uint32 scene) const noexcept {
    const SceneReverbDefaults* defaults = FindSceneDefaults(scene);
    return defaults != nullptr && defaults->interior ? defaults->interior.Value()
                                                     : defaultInterior_;
}

void AudioDeviceContext::ApplyListenerInterior(ControlScene& scene,
                                               const ZoneInteriorSettings& settings,
                                               uint64 now) noexcept {
    // UE FListener::ApplyInteriorSettings(3350): 영역이나 설정이 바뀌면 지금부터 각 시간으로 다시
    // 보간한다(늘 새 설정의 시간 — bIsWorldSettings는 UE 5.8에서 늘 거짓).
    if (!scene.interiorStarted || scene.interiorZone != scene.reverbZone ||
        !(scene.interiorSettings == settings)) {
        scene.interiorStarted = true;
        scene.interiorZone = scene.reverbZone;
        scene.interiorSettings = settings;
        scene.interiorStart = now;
        scene.interiorVolumeEnd = now + SecondsToMixFrames(settings.interiorTime);
        scene.exteriorVolumeEnd = now + SecondsToMixFrames(settings.exteriorTime);
        scene.interiorLowPassEnd = now + SecondsToMixFrames(settings.interiorLowPassTime);
        scene.exteriorLowPassEnd = now + SecondsToMixFrames(settings.exteriorLowPassTime);
    }

    scene.interiorVolumeProgress =
        InteriorProgress(now, scene.interiorStart, scene.interiorVolumeEnd);
    scene.exteriorVolumeProgress =
        InteriorProgress(now, scene.interiorStart, scene.exteriorVolumeEnd);
    scene.interiorLowPassProgress =
        InteriorProgress(now, scene.interiorStart, scene.interiorLowPassEnd);
    scene.exteriorLowPassProgress =
        InteriorProgress(now, scene.interiorStart, scene.exteriorLowPassEnd);
}

void AudioDeviceContext::UpdateInterior(uint64 now) noexcept {
    // 재생 안팎(UE HandleInteriorVolumes 1686–1750 — 분류 applyAmbientVolumes인 위치 재생, 감쇠
    // 유무와 무관). 위치 변화 문턱은 UE KINDA_SMALL_NUMBER(1e-4 cm²)다.
    constexpr double MovedDistanceSquared = 1.0e-4;
    for (Record& record : records_) {
        if (record.state == RecordState::Inactive) {
            continue;
        }

        const SoundCategoryChain* category = record.category.Get();
        const bool ambient = category != nullptr && category->depth != 0 &&
                             category->links[0].properties.applyAmbientVolumes;
        if (!ambient || record.placement == PlayPlacement::NonSpatial ||
            record.scene >= scenes_.Size()) {
            record.interiorVolume = 1.0f;
            record.interiorLowPass = MaxAttenuationFilterFrequency;
            continue;
        }

        const float lastVolume = record.interiorVolume;
        const float lastLowPass = record.interiorLowPass;
        const ControlScene& scene = scenes_[record.scene];
        if (!record.interiorQueried || zonesMoved_ ||
            (record.position - record.interiorPosition).LengthSquared() > MovedDistanceSquared) {
            const uint64 previousZone = record.interiorZone;
            const bool first = !record.interiorQueried;
            record.interiorQueried = true;
            record.interiorPosition = record.position;
            record.interiorZone = QueryReverbZone(record.scene, record.position, 0);
            const ControlReverbZone* zone = FindReverbZone(record.interiorZone);
            record.interiorSettings =
                zone != nullptr ? zone->value->interior : DefaultInteriorOf(record.scene);
            // 첫 질의와 재생 영역이 바뀐 때는 영역 send 목록이 바뀌므로 라우팅을 다시 낸다.
            if (first || previousZone != record.interiorZone) {
                record.routeDirty = record.routeDirty || record.state == RecordState::Submitted;
            }
        }

        // 리스너 전환이 이 재생의 마지막 갱신 뒤에 시작했으면 지금 값에서 출발한다.
        if (!record.interiorStarted || record.interiorUpdate < scene.interiorStart) {
            record.interiorStarted = true;
            record.interiorSourceVolume = record.interiorVolume;
            record.interiorSourceLowPass = record.interiorLowPass;
            record.interiorUpdate = now;
        }

        const bool inside = scene.interiorZone == record.interiorZone;
        if (inside != record.interiorInside) {
            // 영역 send의 안팎 판정이 바뀌었다.
            record.interiorInside = inside;
            record.routeDirty = record.routeDirty || record.state == RecordState::Submitted;
        }

        if (inside) {
            record.interiorVolume =
                LerpTo(record.interiorSourceVolume, 1.0f, scene.interiorVolumeProgress);
            record.interiorLowPass =
                LerpTo(record.interiorSourceLowPass, MaxAttenuationFilterFrequency,
                       scene.interiorLowPassProgress);
        } else {
            record.interiorVolume =
                LerpTo(record.interiorSourceVolume, record.interiorSettings.interiorVolume,
                       scene.interiorVolumeProgress) *
                LerpTo(record.interiorSourceVolume, scene.interiorSettings.exteriorVolume,
                       scene.exteriorVolumeProgress);
            record.interiorLowPass =
                math::Min(LerpTo(record.interiorSourceLowPass,
                                 record.interiorSettings.interiorLowPassFrequency,
                                 scene.interiorLowPassProgress),
                          LerpTo(record.interiorSourceLowPass,
                                 scene.interiorSettings.exteriorLowPassFrequency,
                                 scene.exteriorLowPassProgress));
        }

        // 감쇠 없는 위치 재생은 묶음마다 다시 내지 않으므로 값이 바뀌면 직접 표지한다.
        if (record.interiorVolume != lastVolume || record.interiorLowPass != lastLowPass) {
            record.paramsDirty = true;
        }
    }

    zonesMoved_ = false;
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
        ApplyListenerInterior(
            state, zone != nullptr ? zone->value->interior : DefaultInteriorOf(scene), now);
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
            reverb = DefaultReverbOf(scene);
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
