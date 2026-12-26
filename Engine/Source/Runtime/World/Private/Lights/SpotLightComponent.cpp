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
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

float SpotLightComponent::BrightnessFromIntensity(float intensity) const noexcept {
    return BrightnessWithUnits(intensity, light_math::InverseConeSolidAngle(CosHalfConeAngle()));
}

Result<void> SpotLightComponent::SetInnerConeAngle(float degrees) noexcept {
    if (!math::IsFinite(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SpotLightComponent::AssignInnerConeAngle, degrees, "innerConeAngle",
                           true);
}

Result<void> SpotLightComponent::SetOuterConeAngle(float degrees) noexcept {
    if (!math::IsFinite(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SpotLightComponent::AssignOuterConeAngle, degrees, "outerConeAngle",
                           true);
}

SpotLightComponent::ConeAngles SpotLightComponent::ClampedConeAngles() const noexcept {
    // UE GetClampedConeAngles(SpotLightComponent.cpp:35–41).
    const float maxRadians = math::DegreesToRadians(MaxConeAngle);
    ConeAngles angles;
    angles.innerRadians = math::Clamp(math::DegreesToRadians(innerConeAngle_), 0.0f, maxRadians);
    angles.outerRadians = math::Clamp(math::DegreesToRadians(outerConeAngle_),
                                      angles.innerRadians + MinConeAngleGapRadians,
                                      maxRadians + MinConeAngleGapRadians);
    return angles;
}

float SpotLightComponent::CosHalfConeAngle() const noexcept {
    return math::Cos(HalfConeAngle());
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SpotLightComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    using Type = GeneratedType<SpotLightComponent>;
    constexpr Guid Inner = Type::NotifyId<&SpotLightComponent::innerConeAngle_>();
    constexpr Guid Outer = Type::NotifyId<&SpotLightComponent::outerConeAngle_>();
    if (field == Inner || field == Outer) {
        return out.Add(field == Inner ? Outer : Inner);
    }

    return PointLightComponent::AddLinkedFields(field, out);
}

Result<void> SpotLightComponent::SettleEditedField(Guid field) noexcept {
    // UE USpotLightComponent::PostEditChangeProperty.
    using Type = GeneratedType<SpotLightComponent>;
    if (field == Type::NotifyId<&SpotLightComponent::innerConeAngle_>()) {
        return AssignOuterConeAngle(math::Max(innerConeAngle_, outerConeAngle_));
    }

    if (field == Type::NotifyId<&SpotLightComponent::outerConeAngle_>()) {
        return AssignInnerConeAngle(math::Min(innerConeAngle_, outerConeAngle_));
    }

    return PointLightComponent::SettleEditedField(field);
}

AssetId SpotLightComponent::EditorSprite() const noexcept {
    return editor_sprites::SpotLight;
}

Optional<Color> SpotLightComponent::EditorArrowColor() const noexcept {
    return LightColor();
}
#endif

} // namespace rocks
