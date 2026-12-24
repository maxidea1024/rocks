#include "ComponentAudioAssets.h"

#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/ReverbZoneComponent.h>
#include <EngineAudio/ReverbZoneComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/World.h>

// 리버브 존 컴포넌트다(Docs/Design/AudioSystem 3.48.5절 AU7h2a).
namespace rocks {

using engine_audio_detail::ReleaseAudioAsset;

namespace {

inline constexpr LogCategory LogReverbZone{"ReverbZone"};

} // namespace

ReverbZoneComponent::ReverbZoneComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), presetAsset_(allocator), busOverrideAssets_(allocator),
      busSendAssets_(allocator), allocator_(&allocator) {
}

AudioWorldSubsystem* ReverbZoneComponent::Subsystem() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<AudioWorldSubsystem>() : nullptr;
}

void ReverbZoneComponent::SetReverbPreset(Optional<ReverbPresetValue> preset) noexcept {
    ReleaseAudioAsset(*this, ComponentReverbZoneAssetSlotFirst);
    (void)presetAsset_.TryAssign(AssetId{}, StringView());
    preset_ = Move(preset);
    presetFromAsset_ = false;
}

Result<void>
ReverbZoneComponent::SetBusOverrides(Span<const ZoneBusOverrideValue> overrides) noexcept {
    if (overrides.Size() > MaxZoneBusOverrides) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < MaxZoneBusOverrides; ++index) {
        overrides_[index] = index < overrides.Size() ? overrides[index] : ZoneBusOverrideValue{};
    }

    overrideCount_ = static_cast<uint32>(overrides.Size());
    DropBusOverrideAssets();
    busOverrideAssets_.Clear();
    overridesFromAssets_ = false;
    return Result<void>::Success();
}

Result<void> ReverbZoneComponent::SetBusSends(Span<const ZoneBusSendValue> sends) noexcept {
    if (sends.Size() > MaxZoneBusSends) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (uint32 index = 0; index < MaxZoneBusSends; ++index) {
        sends_[index] = index < sends.Size() ? sends[index] : ZoneBusSendValue{};
    }

    sendCount_ = static_cast<uint32>(sends.Size());
    DropBusSendAssets();
    busSendAssets_.Clear();
    sendsFromAssets_ = false;
    return Result<void>::Success();
}

Result<ReverbZoneValue> ReverbZoneComponent::MakeValue() const noexcept {
    ReverbZoneValue value;
    value.priority = priority;
    value.applyReverb = applyReverb;
    value.preset = preset_;
    value.reverbVolume = reverbVolume;
    value.reverbFadeSeconds = reverbFadeTime;
    value.interior = interior;
    value.overrideCount = overrideCount_;
    for (uint32 index = 0; index < overrideCount_; ++index) {
        value.overrides[index] = overrides_[index];
    }

    value.sendCount = sendCount_;
    for (uint32 index = 0; index < sendCount_; ++index) {
        value.sends[index] = sends_[index];
    }

    if (auto valid = ValidateReverbZoneValue(value); !valid) {
        return Result<ReverbZoneValue>::Failure(valid.Error());
    }

    return Result<ReverbZoneValue>::Success(Move(value));
}

bool ReverbZoneComponent::TryParentShape(VolumeShape& shape) noexcept {
    // 부착 부모 Shape의 월드 형상이다(PostProcessComponent와 같은 규칙).
    auto measured = GetWorld().With<ShapeComponent>(Parent(), [&](ShapeComponent& parent) noexcept {
        auto world = parent.TryWorldVolumeShape();
        if (world) {
            shape = world.Value();
        }

        return static_cast<bool>(world);
    });
    if (measured && measured.Value()) {
        return true;
    }

    if (!parentWarned_) {
        parentWarned_ = true;
        Log::Warning(LogReverbZone,
                     "Reverb zone component is not attached to a shape component with a finite "
                     "transform; the zone is not registered");
    }

    return false;
}

void ReverbZoneComponent::Unregister() noexcept {
    if (zone_ == 0) {
        return;
    }

    if (AudioWorldSubsystem* audio = Subsystem()) {
        audio->UnregisterReverbZone(zone_);
    }

    zone_ = 0;
}

Result<void> ReverbZoneComponent::RefreshZone() noexcept {
    // 등록하지 않을 때도 첫 로드가 끝났음은 기록한다.
    const bool awaitingLoad = AwaitsFirstLoad();
    AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr || !HasSystemState(SystemStateKind::Audio)) {
        return Result<void>::Success();
    }

    VolumeShape shape;
    if (!zoneEnabled || !TryParentShape(shape)) {
        Unregister();
        return Result<void>::Success();
    }

    // 첫 로드가 끝나기 전의 반쪽 값은 등록하지 않는다(3.63.9절).
    if (awaitingLoad) {
        return Result<void>::Success();
    }

    auto value = MakeValue();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (zone_ != 0) {
        audio->UpdateReverbZoneShape(zone_, shape);
        if (SameReverbZoneValue(sent_, value.Value())) {
            return Result<void>::Success();
        }

        auto updated = audio->UpdateReverbZone(zone_, value.Value());
        if (updated) {
            sent_ = value.Value();
            return updated;
        }

        // 게임 쪽 표에서 사라졌으면(scene 다시 등록 등) 새로 등록한다.
        if (updated.Error() != ErrorCode::NotFound) {
            return updated;
        }

        zone_ = 0;
    }

    auto registered = audio->RegisterReverbZone(shape, value.Value());
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    zone_ = registered.Value();
    sent_ = value.Value();
    return Result<void>::Success();
}

bool ReverbZoneComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Audio || SceneComponent::WantsSystemState(kind);
}

Result<void> ReverbZoneComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Audio) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 등록 실패(값·용량)는 Warning으로 남기고 컴포넌트는 계속 산다(RefreshZone이 다시 시도).
    zone_ = 0;
    VolumeShape shape;
    AudioWorldSubsystem* audio = Subsystem();
    if (audio == nullptr || !zoneEnabled || !TryParentShape(shape) || AwaitsFirstLoad()) {
        return Result<void>::Success();
    }

    auto value = MakeValue();
    auto registered = value ? audio->RegisterReverbZone(shape, value.Value())
                            : Result<uint64>::Failure(value.Error());
    if (!registered) {
        Log::Warning(LogReverbZone, "Reverb zone could not be registered ({Error})",
                     ErrorCodeName(registered.Error()));
        return Result<void>::Success();
    }

    zone_ = registered.Value();
    sent_ = value.Value();
    return Result<void>::Success();
}

void ReverbZoneComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Audio) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    Unregister();
}

void ReverbZoneComponent::OnTransformUpdated() noexcept {
    UpdateZoneShape();
}

void ReverbZoneComponent::OnParentShapeChanged() noexcept {
    UpdateZoneShape();
}

void ReverbZoneComponent::UpdateZoneShape() noexcept {
    if (zone_ == 0) {
        return;
    }

    VolumeShape shape;
    AudioWorldSubsystem* audio = Subsystem();
    if (audio != nullptr && TryParentShape(shape)) {
        audio->UpdateReverbZoneShape(zone_, shape);
    }
}

} // namespace rocks
