#pragma once

#include <Meta/Annotations.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>

namespace rocks {

// 방향광(태양)이다(UE UDirectionalLightComponent — Docs/Design/EngineRuntime 24.2.2절). 세기는
// lux다(UE GetLightUnits는 Unitless를 돌려주고 주석이 lux다). 위치는 쓰지 않고 Direction만 쓴다.
// 그림자 편향은 [0, MaxShadowBias]다.
// 데이터만 있다: 렌더 장면 등록(RS1·RS3) 전에는 아무것도 비추지 않는다(24.1절).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API DirectionalLightComponent : public LightComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(DirectionalLightComponent.cpp:1014–1083).
    static constexpr float DefaultDirectionalIntensity = 10.0f;
    static constexpr float DefaultLightSourceAngle = 0.5357f;
    static constexpr float DefaultDynamicShadowDistanceMovableLight = 40000.0f;
    static constexpr int32 DefaultDynamicShadowCascades = 4;
    static constexpr float DefaultCascadeDistributionExponent = 3.0f;
    static constexpr float DefaultCascadeFraction = 0.1f;
    static constexpr float DefaultFarShadowDistance = 300000.0f;
    // UE PostEditChange clamp 범위다(:1101–1105). transition 하한은 KINDA_SMALL_NUMBER다.
    static constexpr int32 MaxShadowCascades = 10;
    static constexpr float MinCascadeDistributionExponent = 0.1f;
    static constexpr float MaxCascadeDistributionExponent = 10.0f;
    static constexpr float MinCascadeTransitionFraction = 1.0e-4f;
    static constexpr float MaxCascadeTransitionFraction = 0.3f;
    // CSM depth bias의 world texel 크기 배율 보간 기본값이다(UE ShadowCascadeBiasDistribution 1 —
    // DirectionalLightComponent.cpp:1036, Renderer 26.3절).
    static constexpr float DefaultShadowCascadeBiasDistribution = 1.0f;
    // 대기 태양 번호 상한(UE AtmosphereSunLightIndex ClampMax 1 — 태양 둘)이다.
    static constexpr int32 MaxAtmosphereSunLightIndex = 1;

    explicit DirectionalLightComponent(Allocator& allocator) noexcept : LightComponent(allocator) {
        intensity_ = DefaultDirectionalIntensity;
        castTranslucentShadows_ = true;
        castVolumetricShadow_ = true;
    }

    // 태양 각지름(도)이다. 오류: 음수·비유한, Mobility. soft 각도 같다.
    float LightSourceAngle() const noexcept {
        return lightSourceAngle_;
    }

    Result<void> SetLightSourceAngle(float degrees) noexcept;

    float LightSourceSoftAngle() const noexcept {
        return lightSourceSoftAngle_;
    }

    Result<void> SetLightSourceSoftAngle(float degrees) noexcept;

    float ShadowAmount() const noexcept {
        return shadowAmount_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetShadowAmount(float amount) noexcept;

    // cascade 그림자 거리(cm)다. Movable·Stationary일 때 각각 쓴다. 오류: 음수·비유한, Mobility.
    float DynamicShadowDistanceMovableLight() const noexcept {
        return dynamicShadowDistanceMovableLight_;
    }

    Result<void> SetDynamicShadowDistanceMovableLight(float distance) noexcept;

    float DynamicShadowDistanceStationaryLight() const noexcept {
        return dynamicShadowDistanceStationaryLight_;
    }

    Result<void> SetDynamicShadowDistanceStationaryLight(float distance) noexcept;

    int32 DynamicShadowCascades() const noexcept {
        return dynamicShadowCascades_;
    }

    // 오류: [0, MaxShadowCascades] 밖, Mobility. far cascade 수도 같다.
    Result<void> SetDynamicShadowCascades(int32 cascades) noexcept;

    float CascadeDistributionExponent() const noexcept {
        return cascadeDistributionExponent_;
    }

    // 오류: [0.1, 10] 밖·비유한, Mobility.
    Result<void> SetCascadeDistributionExponent(float exponent) noexcept;

    float CascadeTransitionFraction() const noexcept {
        return cascadeTransitionFraction_;
    }

    // 오류: [MinCascadeTransitionFraction, 0.3] 밖·비유한, Mobility.
    Result<void> SetCascadeTransitionFraction(float fraction) noexcept;

    // CSM depth bias를 단의 world texel 크기 쪽으로 보간하는 비율이다(0 — 단마다 같은 bias, 1 —
    // texel 크기에 비례, UE ShadowCascadeBiasDistribution).
    float ShadowCascadeBiasDistribution() const noexcept {
        return shadowCascadeBiasDistribution_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetShadowCascadeBiasDistribution(float distribution) noexcept;

    float ShadowDistanceFadeoutFraction() const noexcept {
        return shadowDistanceFadeoutFraction_;
    }

    // 오류: [0, 1] 밖·비유한, Mobility.
    Result<void> SetShadowDistanceFadeoutFraction(float fraction) noexcept;

    int32 FarShadowCascadeCount() const noexcept {
        return farShadowCascadeCount_;
    }

    Result<void> SetFarShadowCascadeCount(int32 count) noexcept;

    float FarShadowDistance() const noexcept {
        return farShadowDistance_;
    }

    // 오류: 음수·비유한, Mobility.
    Result<void> SetFarShadowDistance(float distance) noexcept;

    // Forward 경로에서 주 방향광을 고르는 우선순위다(큰 값 우선).
    int32 ForwardShadingPriority() const noexcept {
        return forwardShadingPriority_;
    }

    // 오류: 음수, Mobility.
    Result<void> SetForwardShadingPriority(int32 priority) noexcept;

    bool IsAtmosphereSunLight() const noexcept {
        return atmosphereSunLight_;
    }

    Result<void> SetAtmosphereSunLight(bool sun) noexcept;

    int32 AtmosphereSunLightIndex() const noexcept {
        return atmosphereSunLightIndex_;
    }

    // 오류: [0, MaxAtmosphereSunLightIndex] 밖, Mobility.
    Result<void> SetAtmosphereSunLightIndex(int32 index) noexcept;

    const LinearColor& AtmosphereSunDiskColorScale() const noexcept {
        return atmosphereSunDiskColorScale_;
    }

    // 오류: 비유한 성분, Mobility.
    Result<void> SetAtmosphereSunDiskColorScale(const LinearColor& scale) noexcept;

protected:
    bool LimitsShadowBias() const noexcept override {
        return true;
    }

private:
    ROCKS_PROPERTY(ReadOnly, Name = "lightSourceAngle", Edit, Category = "Light", Min = 0,
                   SliderMax = 5, Units = "Degrees", DisplayName = "Source Angle",
                   Help = "Angle subtended by the light source. Softens shadows.")
    float lightSourceAngle_ = DefaultLightSourceAngle;
    ROCKS_PROPERTY(ReadOnly, Name = "lightSourceSoftAngle", Edit, Category = "Light", Min = 0,
                   SliderMax = 5, Units = "Degrees", DisplayName = "Source Soft Angle",
                   Help = "Soft angle of the light source.")
    float lightSourceSoftAngle_ = 0.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "shadowAmount", Edit, Advanced, Category = "Light", Min = 0,
                   Max = 1, Help = "Amount of shadowing. Zero removes shadows.")
    float shadowAmount_ = 1.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "dynamicShadowDistanceMovableLight", Edit,
                   Category = "Cascaded Shadow Maps",
                   EnableIf = "castShadows && castDynamicShadows", Min = 0, SliderMax = 20000,
                   Units = "Centimeters", DisplayName = "Dynamic Shadow Distance MovableLight",
                   Help = "Distance covered by cascaded shadows when the light is movable.")
    float dynamicShadowDistanceMovableLight_ = DefaultDynamicShadowDistanceMovableLight;
    ROCKS_PROPERTY(ReadOnly, Name = "dynamicShadowDistanceStationaryLight", Edit,
                   Category = "Cascaded Shadow Maps",
                   EnableIf = "castShadows && castDynamicShadows", Min = 0, SliderMax = 20000,
                   Units = "Centimeters", DisplayName = "Dynamic Shadow Distance StationaryLight",
                   Help = "Distance covered by cascaded shadows when the light is stationary.")
    float dynamicShadowDistanceStationaryLight_ = 0.0f;
    ROCKS_PROPERTY(
        ReadOnly, Name = "dynamicShadowCascades", Edit, Category = "Cascaded Shadow Maps",
        EnableIf = "castShadows && castDynamicShadows && mobility != ComponentMobility::Static",
        Min = 0, Max = 10, SliderMax = 4, DisplayName = "Num Dynamic Shadow Cascades",
        Help = "Number of cascades for the shadow distance.")
    int32 dynamicShadowCascades_ = DefaultDynamicShadowCascades;
    ROCKS_PROPERTY(
        ReadOnly, Name = "cascadeDistributionExponent", Edit, Category = "Cascaded Shadow Maps",
        EnableIf = "castShadows && castDynamicShadows && mobility != ComponentMobility::Static",
        Min = 0.1, Max = 10, SliderMin = 1, SliderMax = 4, DisplayName = "Distribution Exponent",
        Help = "How cascades are spread. Higher values put more resolution near the camera.")
    float cascadeDistributionExponent_ = DefaultCascadeDistributionExponent;
    ROCKS_PROPERTY(
        ReadOnly, Name = "cascadeTransitionFraction", Edit, Category = "Cascaded Shadow Maps",
        EnableIf = "castShadows && castDynamicShadows && mobility != ComponentMobility::Static",
        Min = 0.0001, Max = 0.3, DisplayName = "Transition Fraction",
        Help = "Fraction of each cascade used to blend into the next one.")
    float cascadeTransitionFraction_ = DefaultCascadeFraction;
    ROCKS_PROPERTY(
        ReadOnly, Name = "shadowDistanceFadeoutFraction", Edit, Category = "Cascaded Shadow Maps",
        EnableIf = "castShadows && castDynamicShadows && mobility != ComponentMobility::Static",
        Min = 0, Max = 1, DisplayName = "Distance Fadeout Fraction",
        Help = "Fraction of the shadow distance over which shadows fade out.")
    float shadowDistanceFadeoutFraction_ = DefaultCascadeFraction;
    ROCKS_PROPERTY(ReadOnly, Name = "shadowCascadeBiasDistribution", Edit, Advanced,
                   Category = "Light", Min = 0, Max = 1,
                   Help = "How depth bias is spread across cascades.")
    float shadowCascadeBiasDistribution_ = DefaultShadowCascadeBiasDistribution;
    ROCKS_PROPERTY(
        ReadOnly, Name = "farShadowCascadeCount", Edit, Advanced, Category = "Cascaded Shadow Maps",
        EnableIf = "castShadows && castDynamicShadows && mobility != ComponentMobility::Static",
        Min = 0, Max = 10, SliderMax = 4,
        Help = "Number of far cascades for primitives that cast far shadows.")
    int32 farShadowCascadeCount_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "farShadowDistance", Edit, Advanced,
                   Category = "Cascaded Shadow Maps",
                   EnableIf = "castShadows && castDynamicShadows && mobility != "
                              "ComponentMobility::Static && farShadowCascadeCount > 0",
                   Min = 0, SliderMax = 800000, Units = "Centimeters",
                   Help = "Distance covered by far shadow cascades.")
    float farShadowDistance_ = DefaultFarShadowDistance;
    ROCKS_PROPERTY(ReadOnly, Name = "forwardShadingPriority", Edit, Advanced, Category = "Light",
                   Min = 0,
                   Help = "Priority for being the main directional light in forward shading.")
    int32 forwardShadingPriority_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "atmosphereSunLight", Edit, Category = "Atmosphere And Cloud",
                   Help = "Use the light as a sun for the sky atmosphere and clouds.")
    bool atmosphereSunLight_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "atmosphereSunLightIndex", Edit, Advanced,
                   Category = "Atmosphere And Cloud", Min = 0, Max = 1,
                   Help = "Index of the atmosphere sun light.")
    int32 atmosphereSunLightIndex_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "atmosphereSunDiskColorScale", Edit, Advanced,
                   Category = "Atmosphere And Cloud", Help = "Color scale of the sun disk.")
    LinearColor atmosphereSunDiskColorScale_ = LinearColor::White();
};

} // namespace rocks
