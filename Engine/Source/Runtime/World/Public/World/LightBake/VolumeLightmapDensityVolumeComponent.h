#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 볼륨 라이트맵 밀도 볼륨 역할 컴포넌트다(UE AVolumetricLightmapDensityVolume — Docs/Design/Ignis
// 4.1·9.5·14.8.2절). 영역은 부착 부모 ShapeComponent의 world 형상이다(LightBakeVolumeShapeOf).
// 그 안의 볼륨 라이트맵 벽돌 세분 단계를 [allowedMipLevelMin, allowedMipLevelMax]로 제한한다(0이
// 가장 세밀하다). 기본 (1, 3)은 UE와 같다(VolumetricLightmapDensityVolume.cpp:22). 범위
// 0 ≤ min ≤ max ≤ 3은 Rocks 규칙이다(벽돌 단계 넷 — UE는 범위를 걸지 않는다, 15.2절).
//
// 예:
//   (void)density.SetAllowedMipLevelRange(0, 1);   // 이 영역은 가장 세밀하게
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Volume Lightmap Density Volume", HiddenInPicker)
class ROCKS_WORLD_API VolumeLightmapDensityVolumeComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 세분 단계 상한(가장 거친 단계 번호)이다.
    static constexpr int32 MaxMipLevel = 3;
    // UE 기본 범위다.
    static constexpr int32 DefaultMinMipLevel = 1;
    static constexpr int32 DefaultMaxMipLevel = 3;

    explicit VolumeLightmapDensityVolumeComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator) {
    }

    int32 AllowedMipLevelMin() const noexcept {
        return allowedMipLevelMin_;
    }

    int32 AllowedMipLevelMax() const noexcept {
        return allowedMipLevelMax_;
    }

    // 두 값을 함께 바꾼다(중간 상태 위반이 없게). 오류: 0 ≤ min ≤ max ≤ MaxMipLevel이 아니면
    // InvalidArgument(값을 바꾸지 않는다).
    Result<void> SetAllowedMipLevelRange(int32 min, int32 max) noexcept;

protected:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "allowedMipLevelMin", Edit,
                   Category = "Volumetric Lightmap", Min = 0, Max = 3,
                   Help = "Finest volumetric lightmap brick level allowed here.")
    int32 allowedMipLevelMin_ = DefaultMinMipLevel;
    ROCKS_SETTER(AssignAllowedMipLevelMin, allowedMipLevelMin_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "allowedMipLevelMax", Edit,
                   Category = "Volumetric Lightmap", Min = 0, Max = 3,
                   Help = "Coarsest volumetric lightmap brick level allowed here.")
    int32 allowedMipLevelMax_ = DefaultMaxMipLevel;
    ROCKS_SETTER(AssignAllowedMipLevelMax, allowedMipLevelMax_)
};

} // namespace rocks
