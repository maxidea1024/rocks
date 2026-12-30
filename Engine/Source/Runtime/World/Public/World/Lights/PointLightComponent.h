#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/Lights/LightUnits.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>

namespace rocks {

// 점 광원이다(UE UPointLightComponent — Docs/Design/EngineRuntime 24.2.2절). 기본은 물리 1/r²
// 감쇠다. 1/r²를 끄면 lightFalloffExponent로 반경 감쇠하고 단위는 Unitless로 되돌아간다.
// 데이터만 있다: 렌더 장면 등록(RS1·RS3) 전에는 아무것도 비추지 않는다(24.1절).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Point Light", Category = "Lights")
class ROCKS_WORLD_API PointLightComponent : public LocalLightComponent {
    ROCKS_GENERATED_BODY()

public:
    // 1/r²가 꺼졌을 때의 기본 감쇠 지수(UE LightFalloffExponent 8)와 광원 크기 상한(cm, UE
    // SourceRadius 등 ClampMax 10000)이다. 감쇠 지수 하한은 UE PostEditChange의
    // KINDA_SMALL_NUMBER다.
    static constexpr float DefaultLightFalloffExponent = 8.0f;
    static constexpr float MinLightFalloffExponent = 1.0e-4f;
    static constexpr float MaxSourceSize = 10000.0f;

    explicit PointLightComponent(Allocator& allocator) noexcept : LocalLightComponent(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    // 단위별 배율을 더한 밝기다(1/r²일 때만 — UE PointLightComponent.cpp:127, 24.2.4절).
    float BrightnessFromIntensity(float intensity) const noexcept override;

    // 1/r²가 꺼져 있으면 저장 값과 무관하게 Unitless다(UE는 로드 때 되돌린다 — 저장 파일의 어긋난
    // 조합도 같은 뜻으로 읽힌다).
    LightUnits IntensityUnits() const noexcept override {
        return useInverseSquaredFalloff_ ? intensityUnits_ : LightUnits::Unitless;
    }

    bool UsesInverseSquaredFalloff() const noexcept {
        return useInverseSquaredFalloff_;
    }

    // 끄면 단위를 Unitless로 되돌린다(UE 로드·편집 규칙). 오류: Mobility.
    Result<void> SetUseInverseSquaredFalloff(bool use) noexcept;

    float LightFalloffExponent() const noexcept {
        return lightFalloffExponent_;
    }

    // 오류: MinLightFalloffExponent 미만·비유한, Mobility.
    Result<void> SetLightFalloffExponent(float exponent) noexcept;

    // 구 광원 반지름(cm)이다.
    float SourceRadius() const noexcept {
        return sourceRadius_;
    }

    // 오류: [0, MaxSourceSize] 밖·비유한, Mobility. 아래 둘도 같다.
    Result<void> SetSourceRadius(float radius) noexcept;

    float SoftSourceRadius() const noexcept {
        return softSourceRadius_;
    }

    Result<void> SetSoftSourceRadius(float radius) noexcept;

    // 캡슐 광원 길이(cm)다.
    float SourceLength() const noexcept {
        return sourceLength_;
    }

    Result<void> SetSourceLength(float length) noexcept;

protected:
    bool AcceptsIntensityUnits(LightUnits units) const noexcept override {
        return useInverseSquaredFalloff_ || units == LightUnits::Unitless;
    }

#if ROCKS_WITH_EDITOR_DATA
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 1/r²가 꺼져 있으면 단위를 Unitless로 되돌리고 세기를 0 이상으로 둔다.
    Result<void> ResetUnitsForFalloff() noexcept;

    // 1/r² 단위 배율이다. lumensFactor는 Lumens의 입체각 계수다(Point 1/(4π), Spot 원뿔).
    float BrightnessWithUnits(float intensity, float lumensFactor) const noexcept;

    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "useInverseSquaredFalloff", Edit,
        Advanced, Category = "Light",
        Help = "Use physically based inverse squared falloff instead of the falloff exponent.")
    bool useInverseSquaredFalloff_ = true;
    ROCKS_SETTER(AssignUseInverseSquaredFalloff, useInverseSquaredFalloff_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "lightFalloffExponent",
                   Edit, Advanced, Category = "Light", Min = 0.0001, SliderMin = 2, SliderMax = 16,
                   EnableIf = "!useInverseSquaredFalloff",
                   Help = "Falloff exponent when inverse squared falloff is off.")
    float lightFalloffExponent_ = DefaultLightFalloffExponent;
    ROCKS_SETTER(AssignLightFalloffExponent, lightFalloffExponent_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceRadius", Edit,
                   Category = "Light", Min = 0, Max = 10000, SliderMax = 1000,
                   Units = "Centimeters", Help = "Radius of the light source shape.")
    float sourceRadius_ = 0.0f;
    ROCKS_SETTER(AssignSourceRadius, sourceRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "softSourceRadius",
                   Edit, Category = "Light", Min = 0, Max = 10000, SliderMax = 1000,
                   Units = "Centimeters", Help = "Soft radius of the light source shape.")
    float softSourceRadius_ = 0.0f;
    ROCKS_SETTER(AssignSoftSourceRadius, softSourceRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkLightDataChanged", Name = "sourceLength", Edit,
                   Category = "Light", Min = 0, Max = 10000, SliderMax = 1000,
                   Units = "Centimeters", Help = "Length of the light source shape.")
    float sourceLength_ = 0.0f;
    ROCKS_SETTER(AssignSourceLength, sourceLength_)
};

} // namespace rocks
