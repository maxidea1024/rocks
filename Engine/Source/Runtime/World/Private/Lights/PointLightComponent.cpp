#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

float PointLightComponent::BrightnessWithUnits(float intensity, float lumensFactor) const noexcept {
    // UE PointLightComponent.cpp:127–157(Spot은 lumensFactor만 다르다).
    const float brightness = intensity;
    if (!useInverseSquaredFalloff_) {
        return brightness;
    }

    switch (intensityUnits_) {
    case LightUnits::Candelas:
        return brightness * light_math::SquareCentimetersPerSquareMeter;
    case LightUnits::Nits:
        // 캡슐 면적(구 + 원통, cm²)이다.
        return brightness *
               (4.0f * math::Pi<float> * sourceRadius_ * (sourceRadius_ + 0.5f * sourceLength_));
    case LightUnits::Lumens:
        return brightness * light_math::SquareCentimetersPerSquareMeter * lumensFactor;
    case LightUnits::EV:
        return light_math::Ev100ToLuminance(brightness) *
               light_math::SquareCentimetersPerSquareMeter;
    case LightUnits::Unitless:
    default:
        return brightness * light_math::LegacyUnitlessScale;
    }
}

float PointLightComponent::BrightnessFromIntensity(float intensity) const noexcept {
    return BrightnessWithUnits(intensity, 1.0f / (4.0f * math::Pi<float>));
}

Result<void> PointLightComponent::SetUseInverseSquaredFalloff(bool use) noexcept {
    if (auto allowed = CheckDynamicDataChange("useInverseSquaredFalloff", false); !allowed) {
        return allowed;
    }

    if (useInverseSquaredFalloff_ == use) {
        return Result<void>::Success();
    }

    // 대입은 값을 쓴 뒤에도 실패할 수 있다(통지 실패). 딸린 필드를 마저 맞추고 첫 오류를 낸다.
    auto assigned = AssignUseInverseSquaredFalloff(use);
    auto reset = ResetUnitsForFalloff();
    return assigned ? Move(reset) : Move(assigned);
}

Result<void> PointLightComponent::ResetUnitsForFalloff() noexcept {
    // UE: 1/r²가 꺼지면 단위가 Unitless로 돌아간다(PointLightComponent.cpp:230·270).
    if (useInverseSquaredFalloff_) {
        return Result<void>::Success();
    }

    auto assigned = AssignIntensityUnits(LightUnits::Unitless);
    auto clamped = ClampIntensityForUnits();
    return assigned ? Move(clamped) : Move(assigned);
}

#if ROCKS_WITH_EDITOR_DATA
bool PointLightComponent::CanEditField(const EditQuery& query) const noexcept {
    // UE UPointLightComponent::CanEditChange.
    if (query.memberField ==
        GeneratedType<LocalLightComponent>::NotifyId<&PointLightComponent::intensityUnits_>()) {
        return useInverseSquaredFalloff_;
    }

    return LocalLightComponent::CanEditField(query);
}

Result<void> PointLightComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    if (field != GeneratedType<PointLightComponent>::NotifyId<
                     &PointLightComponent::useInverseSquaredFalloff_>()) {
        return LocalLightComponent::AddLinkedFields(field, out);
    }

    if (auto added = out.Add(
            GeneratedType<LocalLightComponent>::NotifyId<&PointLightComponent::intensityUnits_>());
        !added) {
        return added;
    }

    return out.Add(GeneratedType<LightComponentBase>::NotifyId<&PointLightComponent::intensity_>());
}

Result<void> PointLightComponent::SettleEditedField(Guid field) noexcept {
    // UE UPointLightComponent::PostEditChangeProperty. 크기의 위쪽 끝은 두지 않는다(UE와 같다).
    using Type = GeneratedType<PointLightComponent>;
    if (field == Type::NotifyId<&PointLightComponent::useInverseSquaredFalloff_>()) {
        return ResetUnitsForFalloff();
    }

    if (field == Type::NotifyId<&PointLightComponent::lightFalloffExponent_>()) {
        return AssignLightFalloffExponent(
            math::Max(lightFalloffExponent_, MinLightFalloffExponent));
    }

    if (field == Type::NotifyId<&PointLightComponent::sourceRadius_>()) {
        return AssignSourceRadius(math::Max(sourceRadius_, 0.0f));
    }

    if (field == Type::NotifyId<&PointLightComponent::softSourceRadius_>()) {
        return AssignSoftSourceRadius(math::Max(softSourceRadius_, 0.0f));
    }

    if (field == Type::NotifyId<&PointLightComponent::sourceLength_>()) {
        return AssignSourceLength(math::Max(sourceLength_, 0.0f));
    }

    return LocalLightComponent::SettleEditedField(field);
}
#endif

Result<void> PointLightComponent::SetLightFalloffExponent(float exponent) noexcept {
    if (!math::IsFinite(exponent) || exponent < MinLightFalloffExponent) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&PointLightComponent::AssignLightFalloffExponent, exponent,
                           "lightFalloffExponent");
}

Result<void> PointLightComponent::SetSourceRadius(float radius) noexcept {
    if (!component_checks::InRange(radius, 0.0f, MaxSourceSize)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&PointLightComponent::AssignSourceRadius, radius, "sourceRadius");
}

Result<void> PointLightComponent::SetSoftSourceRadius(float radius) noexcept {
    if (!component_checks::InRange(radius, 0.0f, MaxSourceSize)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&PointLightComponent::AssignSoftSourceRadius, radius,
                           "softSourceRadius");
}

Result<void> PointLightComponent::SetSourceLength(float length) noexcept {
    if (!component_checks::InRange(length, 0.0f, MaxSourceSize)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&PointLightComponent::AssignSourceLength, length, "sourceLength");
}

#if ROCKS_WITH_EDITOR_DATA
AssetId PointLightComponent::EditorSprite() const noexcept {
    return editor_sprites::PointLight;
}
#endif

} // namespace rocks
