#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

bool LightComponent::ShouldAddToRenderScene() const noexcept {
    return LightComponentBase::ShouldAddToRenderScene() &&
           (intensity_ > 0.0f || IntensityUnits() == LightUnits::EV);
}

float LightComponent::ComputeLightBrightness(const LightProfileBrightness& profile) const noexcept {
    float brightness = intensity_;
    if (profile.present) {
        // UE LightComponent.cpp:560–577: EV는 휘도로 바꿔 IES를 적용한 뒤 다시 EV로 둔다.
        const bool ev = IntensityUnits() == LightUnits::EV;
        if (ev) {
            brightness = light_math::Ev100ToLuminance(brightness);
        }

        if (useIesBrightness_) {
            brightness = profile.brightness * iesBrightnessScale_;
        }

        brightness *= profile.textureMultiplier;
        if (ev) {
            brightness = light_math::LuminanceToEv100(brightness);
        }
    }

    return BrightnessFromIntensity(brightness);
}

Vec3d LightComponent::Direction() const noexcept {
    // UE GetComponentTransform().GetUnitAxis(X): 월드 행렬 0행(scale 포함)을 정규화한다.
    auto axis = WorldMatrix().GetScaledAxis(0).TryNormalize();
    return axis ? axis.Value() : Vec3d(1.0, 0.0, 0.0);
}

Result<void> LightComponent::SetIesTexture(const SoftObjectRef<Object>& texture) noexcept {
    if (auto valid = texture.Validate(); !valid) {
        return valid;
    }

    if (auto allowed = CheckDynamicDataChange("iesTexture", false); !allowed) {
        return allowed;
    }

    if (iesTexture_ == texture) {
        return Result<void>::Success();
    }

    if (auto assigned = iesTexture_.TryAssign(texture); !assigned) {
        return assigned;
    }

    MarkLightDataChanged();
    return Result<void>::Success();
}

Result<void> LightComponent::SetUseIesBrightness(bool use) noexcept {
    return ChangeLightData(useIesBrightness_, use, "useIesBrightness");
}

Result<void> LightComponent::SetIesBrightnessScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(iesBrightnessScale_, scale, "iesBrightnessScale");
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> LightComponent::SetLightBakeSettings(const LightBakeLightSettings& settings) noexcept {
    // 굽기 입력만 바뀌므로 렌더 광원 자료는 다시 보내지 않는다.
    if (!math::IsFinite(settings.indirectLightingSaturation) ||
        settings.indirectLightingSaturation < 0.0f) {
        return component_checks::Invalid();
    }

    lightBakeSettings_ = settings;
    return Result<void>::Success();
}
#endif

Result<void>
LightComponent::SetLightFunctionMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (auto allowed = CheckDynamicDataChange("lightFunctionMaterial", true); !allowed) {
        return allowed;
    }

    if (lightFunctionMaterial_ == material) {
        return Result<void>::Success();
    }

    if (auto assigned = lightFunctionMaterial_.TryAssign(material); !assigned) {
        return assigned;
    }

    MarkLightDataChanged();
    return Result<void>::Success();
}

Result<void> LightComponent::SetLightFunctionScale(const Vec3d& scale) noexcept {
    if (!math::IsFinite(scale.x) || !math::IsFinite(scale.y) || !math::IsFinite(scale.z) ||
        !(scale.x > 0.0) || !(scale.y > 0.0) || !(scale.z > 0.0)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(lightFunctionScale_, scale, "lightFunctionScale", true);
}

Result<void> LightComponent::SetLightFunctionFadeDistance(float distance) noexcept {
    if (!math::IsFinite(distance) || !(distance > 0.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(lightFunctionFadeDistance_, distance, "lightFunctionFadeDistance", true);
}

Result<void> LightComponent::SetDisabledBrightness(float brightness) noexcept {
    if (!math::IsFinite(brightness) || brightness < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(disabledBrightness_, brightness, "disabledBrightness", true);
}

Result<void> LightComponent::SetEnableLightShaftBloom(bool enable) noexcept {
    return ChangeLightData(enableLightShaftBloom_, enable, "enableLightShaftBloom");
}

Result<void> LightComponent::SetBloomScale(float scale) noexcept {
    if (!component_checks::NonNegative(scale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(bloomScale_, scale, "bloomScale");
}

Result<void> LightComponent::SetBloomThreshold(float threshold) noexcept {
    if (!component_checks::NonNegative(threshold)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(bloomThreshold_, threshold, "bloomThreshold");
}

Result<void> LightComponent::SetBloomMaxBrightness(float brightness) noexcept {
    if (!component_checks::NonNegative(brightness)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(bloomMaxBrightness_, brightness, "bloomMaxBrightness");
}

Result<void> LightComponent::SetBloomTint(Color tint) noexcept {
    return ChangeLightData(bloomTint_, tint, "bloomTint");
}

Result<void> LightComponent::SetTemperature(float kelvin) noexcept {
    if (!math::IsFinite(kelvin)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(temperature_, kelvin, "temperature");
}

Result<void> LightComponent::SetUseTemperature(bool use) noexcept {
    return ChangeLightData(useTemperature_, use, "useTemperature");
}

Result<void> LightComponent::SetMaxDrawDistance(float distance) noexcept {
    if (!math::IsFinite(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(maxDrawDistance_, distance, "maxDrawDistance");
}

Result<void> LightComponent::SetMaxDistanceFadeRange(float range) noexcept {
    if (!math::IsFinite(range)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(maxDistanceFadeRange_, range, "maxDistanceFadeRange");
}

Result<void> LightComponent::SetSpecularScale(float scale) noexcept {
    // UE PostEditChangeProperty clamp [0, 1](LightComponent.cpp:785).
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(specularScale_, scale, "specularScale");
}

Result<void> LightComponent::SetDiffuseScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(diffuseScale_, scale, "diffuseScale");
}

Result<void> LightComponent::SetShadowResolutionScale(float scale) noexcept {
    if (!component_checks::NonNegative(scale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowResolutionScale_, scale, "shadowResolutionScale");
}

Result<void> LightComponent::SetShadowBias(float bias) noexcept {
    if (!math::IsFinite(bias) ||
        (LimitsShadowBias() && !component_checks::InRange(bias, 0.0f, MaxShadowBias))) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowBias_, bias, "shadowBias");
}

Result<void> LightComponent::SetShadowSlopeBias(float bias) noexcept {
    if (!math::IsFinite(bias) ||
        (LimitsShadowBias() && !component_checks::InRange(bias, 0.0f, MaxShadowBias))) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowSlopeBias_, bias, "shadowSlopeBias");
}

Result<void> LightComponent::SetShadowSharpen(float sharpen) noexcept {
    if (!math::IsFinite(sharpen)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowSharpen_, sharpen, "shadowSharpen");
}

Result<void> LightComponent::SetContactShadowLength(float length) noexcept {
    if (!component_checks::NonNegative(length)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(contactShadowLength_, length, "contactShadowLength");
}

Result<void> LightComponent::SetContactShadowLengthInWorldSpace(bool worldSpace) noexcept {
    return ChangeLightData(contactShadowLengthInWorldSpace_, worldSpace,
                           "contactShadowLengthInWorldSpace");
}

Result<void> LightComponent::SetContactShadowCastingIntensity(float intensity) noexcept {
    if (!component_checks::NonNegative(intensity) || intensity > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(contactShadowCastingIntensity_, intensity,
                           "contactShadowCastingIntensity");
}

Result<void> LightComponent::SetContactShadowNonCastingIntensity(float intensity) noexcept {
    if (!component_checks::NonNegative(intensity) || intensity > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(contactShadowNonCastingIntensity_, intensity,
                           "contactShadowNonCastingIntensity");
}

Result<void> LightComponent::SetCastTranslucentShadows(bool cast) noexcept {
    return ChangeLightData(castTranslucentShadows_, cast, "castTranslucentShadows");
}

Result<void> LightComponent::SetLightingChannels(const rocks::LightingChannels& channels) noexcept {
    // UE SetLightingChannels는 Mobility를 보지 않는다(LightComponent.cpp:1366).
    if (!(lightingChannels_ == channels)) {
        lightingChannels_ = channels;
        MarkLightDataChanged();
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Color LightComponent::EditorSpriteTint() const noexcept {
    return LightColor().ReinterpretAsLinear().ToSRGB();
}
#endif

} // namespace rocks
