#include <Base/Compiler.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.h>
#include <World/SceneComponent.generated.h>

// 볼륨 라이트맵 밀도 볼륨 역할 컴포넌트(Docs/Design/Ignis 14.8.2절).
namespace rocks {

Result<void> VolumeLightmapDensityVolumeComponent::SetAllowedMipLevelRange(int32 min,
                                                                           int32 max) noexcept {
    // 벽돌 단계는 0–3이다(9.5절). UE는 범위를 걸지 않는다 — Rocks는 뜻 없는 값을 거부한다.
    if (min < 0 || max > MaxMipLevel || min > max) {
        return component_checks::Invalid();
    }

    ChangeField(&VolumeLightmapDensityVolumeComponent::AssignAllowedMipLevelMin, min);
    ChangeField(&VolumeLightmapDensityVolumeComponent::AssignAllowedMipLevelMax, max);
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> VolumeLightmapDensityVolumeComponent::SettleEditedField(Guid field) noexcept {
    // 편집한 쪽만 옮긴다.
    using Type = GeneratedType<VolumeLightmapDensityVolumeComponent>;
    if (field == Type::NotifyId<&VolumeLightmapDensityVolumeComponent::allowedMipLevelMin_>()) {
        return AssignAllowedMipLevelMin(math::Clamp(allowedMipLevelMin_, 0, allowedMipLevelMax_));
    }

    if (field == Type::NotifyId<&VolumeLightmapDensityVolumeComponent::allowedMipLevelMax_>()) {
        return AssignAllowedMipLevelMax(
            math::Clamp(allowedMipLevelMax_, allowedMipLevelMin_, MaxMipLevel));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
