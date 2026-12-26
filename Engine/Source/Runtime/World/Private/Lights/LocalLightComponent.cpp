#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LocalLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

Result<void> LocalLightComponent::SetIntensityUnits(LightUnits units) noexcept {
    if (!light_math::IsKnownUnits(units) || !AcceptsIntensityUnits(units)) {
        return component_checks::Invalid();
    }

    auto changed =
        ChangeLightData(&LocalLightComponent::AssignIntensityUnits, units, "intensityUnits");
    if (!changed && intensityUnits_ != units) {
        return changed;
    }

    // clamp는 단위 대입 뒤다. 렌더 장면 판정(다시 만들기·값 읽기)은 프레임 끝이라 최종 세기를 본다.
    // 값을 쓴 뒤 통지가 실패했어도 세기를 마저 맞추고 첫 오류를 낸다.
    auto clamped = ClampIntensityForUnits();
    return changed ? Move(clamped) : Move(changed);
}

bool LocalLightComponent::ShouldAddToRenderScene() const noexcept {
    return LightComponent::ShouldAddToRenderScene() && attenuationRadius_ > 0.0f;
}

Result<void> LocalLightComponent::ClampIntensityForUnits() noexcept {
    // UE PostEditChangeProperty(LightComponent.cpp:781): EV가 아니면 세기를 0 이상으로 둔다.
    return IntensityUnits() != LightUnits::EV && intensity_ < 0.0f ? AssignIntensity(0.0f)
                                                                   : Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> LocalLightComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    if (field ==
        GeneratedType<LocalLightComponent>::NotifyId<&LocalLightComponent::intensityUnits_>()) {
        return out.Add(
            GeneratedType<LightComponentBase>::NotifyId<&LocalLightComponent::intensity_>());
    }

    return LightComponent::AddLinkedFields(field, out);
}

Result<void> LocalLightComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<LocalLightComponent>;
    if (field == Type::NotifyId<&LocalLightComponent::intensityUnits_>()) {
        return ClampIntensityForUnits();
    }

    if (field == Type::NotifyId<&LocalLightComponent::inverseExposureBlend_>()) {
        return AssignInverseExposureBlend(math::Clamp(inverseExposureBlend_, 0.0f, 1.0f));
    }

    return LightComponent::SettleEditedField(field);
}
#endif

Result<void> LocalLightComponent::SetAttenuationRadius(float radius) noexcept {
    // 음수 반경은 경계 구가 뒤집힌다(UE UIMin 8 — 거부는 0 미만만).
    if (!component_checks::NonNegative(radius)) {
        return component_checks::Invalid();
    }

    // UE SetAttenuationRadius는 AreDynamicDataChangesAllowed(false)다(Stationary도 막는다).
    return ChangeLightData(&LocalLightComponent::AssignAttenuationRadius, radius,
                           "attenuationRadius", true);
}

Result<void> LocalLightComponent::SetInverseExposureBlend(float blend) noexcept {
    if (!component_checks::InRange(blend, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LocalLightComponent::AssignInverseExposureBlend, blend,
                           "inverseExposureBlend");
}

float LocalLightComponent::UnitsConversionFactor(LightUnits from, LightUnits to,
                                                 float cosHalfConeAngle) noexcept {
    // UE GetUnitsConversionFactor(LocalLightComponent.cpp:146–225)와 같은 식·순서다.
    cosHalfConeAngle = math::Clamp(cosHalfConeAngle, -1.0f, 1.0f - light_math::ConeCosineMargin);
    if (from == to) {
        return 1.0f;
    }

    float factor = 1.0f;
    switch (from) {
    case LightUnits::Nits:
        break;
    case LightUnits::Candelas:
    case LightUnits::EV:
        factor = light_math::SquareCentimetersPerSquareMeter;
        break;
    case LightUnits::Lumens:
        factor = light_math::SquareCentimetersPerSquareMeter *
                 light_math::InverseConeSolidAngle(cosHalfConeAngle);
        break;
    case LightUnits::Unitless:
    default:
        factor = light_math::LegacyUnitlessScale;
        break;
    }

    switch (to) {
    case LightUnits::Nits:
        break;
    case LightUnits::Candelas:
    case LightUnits::EV:
        factor *= 1.0f / light_math::SquareCentimetersPerSquareMeter;
        break;
    case LightUnits::Lumens:
        factor *= 2.0f * math::Pi<float> * (1.0f - cosHalfConeAngle) /
                  light_math::SquareCentimetersPerSquareMeter;
        break;
    case LightUnits::Unitless:
    default:
        factor *= 1.0f / light_math::LegacyUnitlessScale;
        break;
    }

    return factor;
}

Sphere<double> LocalLightComponent::BoundingSphere() const noexcept {
    return Sphere<double>(WorldLocation(), static_cast<double>(attenuationRadius_));
}

bool LocalLightComponent::AffectsBounds(const ComponentBounds& bounds) const noexcept {
    const double reach = static_cast<double>(attenuationRadius_) + bounds.sphereRadius;
    return (bounds.origin - WorldLocation()).LengthSquared() <= reach * reach;
}

} // namespace rocks
