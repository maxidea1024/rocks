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
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/RenderVisualizerScene.h>
#include <World/World.h>
#include "../SchemaFieldId.h"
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

    return ChangeLightData(&LightComponent::AssignIesTexture, texture, "iesTexture");
}

Result<void> LightComponent::SetUseIesBrightness(bool use) noexcept {
    return ChangeLightData(&LightComponent::AssignUseIesBrightness, use, "useIesBrightness");
}

Result<void> LightComponent::SetIesBrightnessScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignIesBrightnessScale, scale, "iesBrightnessScale");
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> LightComponent::SetLightBakeSettings(const LightBakeLightSettings& settings) noexcept {
    // 굽기 입력만 바뀌므로 렌더 광원 자료는 다시 보내지 않는다.
    if (!math::IsFinite(settings.indirectLightingSaturation) ||
        settings.indirectLightingSaturation < 0.0f) {
        return component_checks::Invalid();
    }

    return AssignLightBakeSettings(settings);
}
#endif

Result<void>
LightComponent::SetLightFunctionMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    return ChangeLightData(&LightComponent::AssignLightFunctionMaterial, material,
                           "lightFunctionMaterial", true);
}

Result<void> LightComponent::SetLightFunctionScale(const Vec3d& scale) noexcept {
    if (!math::IsFinite(scale.x) || !math::IsFinite(scale.y) || !math::IsFinite(scale.z) ||
        !(scale.x > 0.0) || !(scale.y > 0.0) || !(scale.z > 0.0)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignLightFunctionScale, scale, "lightFunctionScale",
                           true);
}

Result<void> LightComponent::SetLightFunctionFadeDistance(float distance) noexcept {
    if (!math::IsFinite(distance) || !(distance > 0.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignLightFunctionFadeDistance, distance,
                           "lightFunctionFadeDistance", true);
}

Result<void> LightComponent::SetDisabledBrightness(float brightness) noexcept {
    if (!math::IsFinite(brightness) || brightness < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignDisabledBrightness, brightness,
                           "disabledBrightness", true);
}

Result<void> LightComponent::SetEnableLightShaftBloom(bool enable) noexcept {
    return ChangeLightData(&LightComponent::AssignEnableLightShaftBloom, enable,
                           "enableLightShaftBloom");
}

Result<void> LightComponent::SetBloomScale(float scale) noexcept {
    if (!component_checks::NonNegative(scale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignBloomScale, scale, "bloomScale");
}

Result<void> LightComponent::SetBloomThreshold(float threshold) noexcept {
    if (!component_checks::NonNegative(threshold)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignBloomThreshold, threshold, "bloomThreshold");
}

Result<void> LightComponent::SetBloomMaxBrightness(float brightness) noexcept {
    if (!component_checks::NonNegative(brightness)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignBloomMaxBrightness, brightness,
                           "bloomMaxBrightness");
}

Result<void> LightComponent::SetBloomTint(Color tint) noexcept {
    return ChangeLightData(&LightComponent::AssignBloomTint, tint, "bloomTint");
}

Result<void> LightComponent::SetTemperature(float kelvin) noexcept {
    if (!math::IsFinite(kelvin)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignTemperature, kelvin, "temperature");
}

Result<void> LightComponent::SetUseTemperature(bool use) noexcept {
    return ChangeLightData(&LightComponent::AssignUseTemperature, use, "useTemperature");
}

Result<void> LightComponent::SetMaxDrawDistance(float distance) noexcept {
    if (!math::IsFinite(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignMaxDrawDistance, distance, "maxDrawDistance");
}

Result<void> LightComponent::SetMaxDistanceFadeRange(float range) noexcept {
    if (!math::IsFinite(range)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignMaxDistanceFadeRange, range,
                           "maxDistanceFadeRange");
}

Result<void> LightComponent::SetSpecularScale(float scale) noexcept {
    // UE PostEditChangeProperty clamp [0, 1](LightComponent.cpp:785).
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignSpecularScale, scale, "specularScale");
}

Result<void> LightComponent::SetDiffuseScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignDiffuseScale, scale, "diffuseScale");
}

Result<void> LightComponent::SetShadowResolutionScale(float scale) noexcept {
    if (!component_checks::NonNegative(scale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignShadowResolutionScale, scale,
                           "shadowResolutionScale");
}

Result<void> LightComponent::SetShadowBias(float bias) noexcept {
    if (!math::IsFinite(bias) ||
        (LimitsShadowBias() && !component_checks::InRange(bias, 0.0f, MaxShadowBias))) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignShadowBias, bias, "shadowBias");
}

Result<void> LightComponent::SetShadowSlopeBias(float bias) noexcept {
    if (!math::IsFinite(bias) ||
        (LimitsShadowBias() && !component_checks::InRange(bias, 0.0f, MaxShadowBias))) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignShadowSlopeBias, bias, "shadowSlopeBias");
}

Result<void> LightComponent::SetShadowSharpen(float sharpen) noexcept {
    if (!math::IsFinite(sharpen)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignShadowSharpen, sharpen, "shadowSharpen");
}

Result<void> LightComponent::SetContactShadowLength(float length) noexcept {
    if (!component_checks::NonNegative(length)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignContactShadowLength, length,
                           "contactShadowLength");
}

Result<void> LightComponent::SetContactShadowLengthInWorldSpace(bool worldSpace) noexcept {
    return ChangeLightData(&LightComponent::AssignContactShadowLengthInWorldSpace, worldSpace,
                           "contactShadowLengthInWorldSpace");
}

Result<void> LightComponent::SetContactShadowCastingIntensity(float intensity) noexcept {
    if (!component_checks::NonNegative(intensity) || intensity > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignContactShadowCastingIntensity, intensity,
                           "contactShadowCastingIntensity");
}

Result<void> LightComponent::SetContactShadowNonCastingIntensity(float intensity) noexcept {
    if (!component_checks::NonNegative(intensity) || intensity > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignContactShadowNonCastingIntensity, intensity,
                           "contactShadowNonCastingIntensity");
}

Result<void> LightComponent::SetCastTranslucentShadows(bool cast) noexcept {
    return ChangeLightData(&LightComponent::AssignCastTranslucentShadows, cast,
                           "castTranslucentShadows");
}

Result<void> LightComponent::SetCastRayTracedShadows(RayTracedShadowMode mode) noexcept {
    return ChangeLightData(&LightComponent::AssignCastRayTracedShadows, mode,
                           "castRayTracedShadows");
}

Result<void> LightComponent::SetRayTracedShadowSamples(int32 samples) noexcept {
    if (samples < 1 || samples > MaxRayTracedShadowSamples) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&LightComponent::AssignRayTracedShadowSamples, samples,
                           "rayTracedShadowSamples");
}

Result<void> LightComponent::SetLightingChannels(const rocks::LightingChannels& channels) noexcept {
    // UE SetLightingChannels는 Mobility를 보지 않는다(LightComponent.cpp:1366).
    return AssignLightingChannels(channels);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> LightComponent::SettleEditedField(Guid field) noexcept {
    // UE LightComponent.cpp:785·786, LocalLightComponent.cpp:122,
    // DirectionalLightComponent.cpp:1107. 광원 함수 값은 UE가 맞추지 않는다(렌더러가 광원을
    // 거부하지 않게 하는 Rocks 범위다).
    using Type = GeneratedType<LightComponent>;
    if (field == Type::NotifyId<&LightComponent::specularScale_>()) {
        return AssignSpecularScale(math::Clamp(specularScale_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&LightComponent::diffuseScale_>()) {
        return AssignDiffuseScale(math::Clamp(diffuseScale_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&LightComponent::shadowBias_>() && LimitsShadowBias()) {
        return AssignShadowBias(math::Clamp(shadowBias_, 0.0f, MaxShadowBias));
    }

    if (field == Type::NotifyId<&LightComponent::shadowSlopeBias_>() && LimitsShadowBias()) {
        return AssignShadowSlopeBias(math::Clamp(shadowSlopeBias_, 0.0f, MaxShadowBias));
    }

    if (field == Type::NotifyId<&LightComponent::rayTracedShadowSamples_>()) {
        return AssignRayTracedShadowSamples(
            math::Clamp(rayTracedShadowSamples_, 1, MaxRayTracedShadowSamples));
    }

    if (field == Type::NotifyId<&LightComponent::lightFunctionScale_>()) {
        return AssignLightFunctionScale(
            Vec3d(math::Max(lightFunctionScale_.x, MinLightFunctionScale),
                  math::Max(lightFunctionScale_.y, MinLightFunctionScale),
                  math::Max(lightFunctionScale_.z, MinLightFunctionScale)));
    }

    if (field == Type::NotifyId<&LightComponent::lightFunctionFadeDistance_>()) {
        return AssignLightFunctionFadeDistance(
            math::Max(lightFunctionFadeDistance_, MinLightFunctionFadeDistance));
    }

    if (field == Type::NotifyId<&LightComponent::disabledBrightness_>()) {
        return AssignDisabledBrightness(math::Max(disabledBrightness_, 0.0f));
    }

    // EditorOnly 필드는 통지 id가 없다.
    static const Guid lightBake = SchemaFieldId<LightComponent>("lightBakeSettings_");
    if (field == lightBake && lightBakeSettings_.indirectLightingSaturation < 0.0f) {
        LightBakeLightSettings settings = lightBakeSettings_;
        settings.indirectLightingSaturation = 0.0f;
        return AssignLightBakeSettings(settings);
    }

    return LightComponentBase::SettleEditedField(field);
}

Color LightComponent::EditorSpriteTint() const noexcept {
    return editorShadowChannelMissing_ ? Color::White()
                                       : LightColor().ReinterpretAsLinear().ToSRGB();
}

AssetId LightComponent::EditorSpriteOverride() const noexcept {
    return editorShadowChannelMissing_ ? editor_sprites::LightNoShadowChannel : AssetId{};
}

void LightComponent::SetEditorShadowChannelMissing(bool missing) noexcept {
    if (editorShadowChannelMissing_ == missing) {
        return;
    }

    editorShadowChannelMissing_ = missing;
    RenderVisualizerScene* const scene =
        HasWorld() ? GetWorld().GetRenderVisualizerScene() : nullptr;
    if (scene != nullptr) {
        scene->NotifyVisualizersChanged();
    }
}
#endif

} // namespace rocks
