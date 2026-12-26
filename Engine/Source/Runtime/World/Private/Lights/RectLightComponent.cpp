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
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

float RectLightComponent::BrightnessFromIntensity(float intensity) const noexcept {
    // UE RectLightComponent.cpp:181–219(옛 EV 오식 호환 bLightRequiresBrokenEVMath는 없다).
    const float brightness = intensity;
    switch (intensityUnits_) {
    case LightUnits::Candelas:
        return brightness * light_math::SquareCentimetersPerSquareMeter;
    case LightUnits::Nits:
        return brightness * (sourceWidth_ * sourceHeight_);
    case LightUnits::Lumens:
        return brightness * (light_math::SquareCentimetersPerSquareMeter / math::Pi<float>);
    case LightUnits::EV:
        return light_math::Ev100ToLuminance(brightness) *
               light_math::SquareCentimetersPerSquareMeter;
    case LightUnits::Unitless:
    default:
        return brightness * light_math::LegacyUnitlessScale;
    }
}

Result<void> RectLightComponent::SetSourceWidth(float width) noexcept {
    if (!component_checks::InRange(width, MinSourceSize, MaxSourceSize)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignSourceWidth, width, "sourceWidth");
}

Result<void> RectLightComponent::SetSourceHeight(float height) noexcept {
    if (!component_checks::InRange(height, MinSourceSize, MaxSourceSize)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignSourceHeight, height, "sourceHeight");
}

Result<void> RectLightComponent::SetBarnDoorAngle(float degrees) noexcept {
    if (!component_checks::InRange(degrees, 0.0f, MaxBarnDoorAngle)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignBarnDoorAngle, degrees, "barnDoorAngle");
}

Result<void> RectLightComponent::SetLightFunctionConeAngle(float degrees) noexcept {
    if (!component_checks::InRange(degrees, 0.0f, MaxLightFunctionConeAngle)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignLightFunctionConeAngle, degrees,
                           "lightFunctionConeAngle");
}

Result<void> RectLightComponent::SetBarnDoorLength(float length) noexcept {
    if (!math::IsFinite(length) || length < MinBarnDoorLength) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignBarnDoorLength, length, "barnDoorLength");
}

Result<void> RectLightComponent::SetSourceTexture(const SoftObjectRef<Object>& texture) noexcept {
    if (auto valid = texture.Validate(); !valid) {
        return valid;
    }

    return ChangeLightData(&RectLightComponent::AssignSourceTexture, texture, "sourceTexture");
}

namespace {

// UV 배율·offset의 범위다(UE SourceTextureScale·Offset clamp [0, 1]).
bool RectTextureUvInRange(Vec2 value) noexcept {
    return component_checks::InRange(value.x, 0.0f, 1.0f) &&
           component_checks::InRange(value.y, 0.0f, 1.0f);
}

} // namespace

Result<void> RectLightComponent::SetSourceTextureScale(Vec2 scale) noexcept {
    if (!RectTextureUvInRange(scale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignSourceTextureScale, scale,
                           "sourceTextureScale");
}

Result<void> RectLightComponent::SetSourceTextureOffset(Vec2 offset) noexcept {
    if (!RectTextureUvInRange(offset)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&RectLightComponent::AssignSourceTextureOffset, offset,
                           "sourceTextureOffset");
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> RectLightComponent::SettleEditedField(Guid field) noexcept {
    // UE URectLightComponent::PostEditChangeProperty.
    using Type = GeneratedType<RectLightComponent>;
    if (field == Type::NotifyId<&RectLightComponent::sourceWidth_>()) {
        return AssignSourceWidth(math::Max(sourceWidth_, MinSourceSize));
    }

    if (field == Type::NotifyId<&RectLightComponent::sourceHeight_>()) {
        return AssignSourceHeight(math::Max(sourceHeight_, MinSourceSize));
    }

    // 아래 셋은 UE setter의 범위다(UE 편집은 맞추지 않는다).
    if (field == Type::NotifyId<&RectLightComponent::barnDoorAngle_>()) {
        return AssignBarnDoorAngle(math::Clamp(barnDoorAngle_, 0.0f, MaxBarnDoorAngle));
    }

    if (field == Type::NotifyId<&RectLightComponent::barnDoorLength_>()) {
        return AssignBarnDoorLength(math::Max(barnDoorLength_, MinBarnDoorLength));
    }

    if (field == Type::NotifyId<&RectLightComponent::lightFunctionConeAngle_>()) {
        return AssignLightFunctionConeAngle(
            math::Clamp(lightFunctionConeAngle_, 0.0f, MaxLightFunctionConeAngle));
    }

    return LocalLightComponent::SettleEditedField(field);
}

AssetId RectLightComponent::EditorSprite() const noexcept {
    return editor_sprites::RectLight;
}
#endif

} // namespace rocks
