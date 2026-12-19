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

    allowedMipLevelMin_ = min;
    allowedMipLevelMax_ = max;
    return Result<void>::Success();
}

} // namespace rocks
