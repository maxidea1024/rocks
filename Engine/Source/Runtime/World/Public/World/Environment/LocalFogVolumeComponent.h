#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 지역 안개 볼륨이다(UE ULocalFogVolumeComponent — ComponentCatalog CM11, Docs/Design/Renderer
// 40.5e절 LFV1). 반경 500 cm × 최대 축 scale인 구에 반경 밀도와 높이 밀도를 얹은 안개다. Render
// 상태는 광원과 같은 RenderLightScene에 들어가고, 값·변환이 바뀌면 다시 보낸다.
//
// 값은 UE 속성과 기본값이 같다. setter는 범위 밖 값을 범위로 자르고 유한하지 않은 값은
// InvalidArgument다(바뀌지 않는다). UE setter는 높이 offset도 0 아래를 자르지만(LFV_BLUEPRINT_
// SETFUNCTION Max(0, ·)) Rocks는 속성 범위대로 음수를 허용하고, falloff·g는 속성 범위([1, ∞)·
// [0, 0.999])로 자른다(UE setter는 0 아래만 자른다 — 렌더러가 falloff를 1로 올리므로 화면은 같다).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Local Fog Volume", Category = "Rendering")
class ROCKS_WORLD_API LocalFogVolumeComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 기본값·범위다(LocalFogVolumeComponent.h:20–77).
    static constexpr float DefaultRadialFogExtinction = 1.0f;
    static constexpr float DefaultHeightFogExtinction = 1.0f;
    static constexpr float DefaultHeightFogFalloff = 1000.0f;
    static constexpr float DefaultFogPhaseG = 0.2f;
    static constexpr float MinHeightFogFalloff = 1.0f;
    static constexpr float MaxFogPhaseG = 0.999f;
    static constexpr int32 MaxFogSortPriority = 127;
    // 기본 부피 반경(cm — UE GetBaseVolumeSize, 바꿀 수 없음)이다.
    static constexpr double BaseVolumeRadius = 500.0;

    explicit LocalFogVolumeComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    float RadialFogExtinction() const noexcept {
        return radialFogExtinction_;
    }

    float HeightFogExtinction() const noexcept {
        return heightFogExtinction_;
    }

    float HeightFogFalloff() const noexcept {
        return heightFogFalloff_;
    }

    float HeightFogOffset() const noexcept {
        return heightFogOffset_;
    }

    float FogPhaseG() const noexcept {
        return fogPhaseG_;
    }

    const LinearColor& FogAlbedo() const noexcept {
        return fogAlbedo_;
    }

    const LinearColor& FogEmissive() const noexcept {
        return fogEmissive_;
    }

    float FogStartDistance() const noexcept {
        return fogStartDistance_;
    }

    int32 FogSortPriority() const noexcept {
        return fogSortPriority_;
    }

    // 0 아래는 0이다(소멸·시작 거리). 오류: 유한하지 않음(아래 setter 모두 같다).
    Result<void> SetRadialFogExtinction(float value) noexcept;
    Result<void> SetHeightFogExtinction(float value) noexcept;
    Result<void> SetFogStartDistance(float value) noexcept;
    // 1 아래는 1이다.
    Result<void> SetHeightFogFalloff(float value) noexcept;
    Result<void> SetHeightFogOffset(float value) noexcept;
    // [0, 0.999]로 자른다.
    Result<void> SetFogPhaseG(float value) noexcept;
    // 성분마다 [0, 1]로 자른다(alpha는 쓰지 않는다).
    Result<void> SetFogAlbedo(const LinearColor& value) noexcept;
    // 성분마다 0 아래는 0이다(휘도).
    Result<void> SetFogEmissive(const LinearColor& value) noexcept;
    // [−127, 127]로 자른다. 낮을수록 뒤에 합성된다.
    void SetFogSortPriority(int32 value) noexcept;

    // 구 반경(cm)이다: 500 × 월드 scale의 최대 절댓값 축(UE GetMaximumAxisScale ×
    // GetBaseVolumeSize).
    double FogRadius() const noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 값이 바뀌면 렌더 장면에 다시 보낸다.
    void MarkFogValuesDirty() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "radialFogExtinction",
                   Edit, Category = "Radial Fog Distribution", Min = 0, Max = 2,
                   Help = "Density of the radial fog at the center of the unit sphere.")
    float radialFogExtinction_ = DefaultRadialFogExtinction;
    ROCKS_SETTER(AssignRadialFogExtinction, radialFogExtinction_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "heightFogExtinction",
                   Edit, Category = "Height Fog Distribution", Min = 0, Max = 2,
                   Help =
                       "Density of the height fog at height 0 of the unit sphere. Its coverage is "
                       "combined with the radial fog coverage.")
    float heightFogExtinction_ = DefaultHeightFogExtinction;
    ROCKS_SETTER(AssignHeightFogExtinction, heightFogExtinction_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "heightFogFalloff", Edit,
                   Category = "Height Fog Distribution", Min = 1, Max = 5000,
                   Help = "How fast the height fog density decreases with height.")
    float heightFogFalloff_ = DefaultHeightFogFalloff;
    ROCKS_SETTER(AssignHeightFogFalloff, heightFogFalloff_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "heightFogOffset", Edit,
                   Category = "Height Fog Distribution", Min = -2, Max = 2,
                   Help = "Height offset in unit sphere space.")
    float heightFogOffset_ = 0.0f;
    ROCKS_SETTER(AssignHeightFogOffset, heightFogOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "fogPhaseG", Edit,
                   Category = "Shading", Min = 0, Max = 0.999,
                   Help = "Directionality of the scattering inside the volume.")
    float fogPhaseG_ = DefaultFogPhaseG;
    ROCKS_SETTER(AssignFogPhaseG, fogPhaseG_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "fogAlbedo", Edit,
                   Category = "Shading", Help = "Albedo of the fog medium.")
    LinearColor fogAlbedo_ = LinearColor::White();
    ROCKS_SETTER(AssignFogAlbedo, fogAlbedo_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "fogEmissive", Edit,
                   Category = "Shading", Help = "Emissive luminance of the fog medium.")
    LinearColor fogEmissive_ = LinearColor::Black();
    ROCKS_SETTER(AssignFogEmissive, fogEmissive_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "fogStartDistance", Edit,
                   Category = "Shading", Units = "Centimeters", Min = 0,
                   Help = "Distance from the camera where the volume starts to appear.")
    float fogStartDistance_ = 0.0f;
    ROCKS_SETTER(AssignFogStartDistance, fogStartDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkFogValuesDirty", Name = "fogSortPriority", Edit,
                   Category = "Sorting", Min = -127, Max = 127,
                   Help = "Lower priorities draw behind higher ones; equal priorities sort by "
                          "distance.")
    int32 fogSortPriority_ = 0;
    ROCKS_SETTER(AssignFogSortPriority, fogSortPriority_)
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderFogIndex_ = 0;
    ROCKS_NATIVE() uint32 renderFogGeneration_ = 0;
};

} // namespace rocks
