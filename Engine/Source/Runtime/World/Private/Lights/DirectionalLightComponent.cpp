#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/Lights/LightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

Result<void> DirectionalLightComponent::SetLightSourceAngle(float degrees) noexcept {
    if (!component_checks::NonNegative(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignLightSourceAngle, degrees,
                           "lightSourceAngle");
}

Result<void> DirectionalLightComponent::SetLightSourceSoftAngle(float degrees) noexcept {
    if (!component_checks::NonNegative(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignLightSourceSoftAngle, degrees,
                           "lightSourceSoftAngle");
}

Result<void> DirectionalLightComponent::SetShadowSourceAngleFactor(float factor) noexcept {
    if (!component_checks::NonNegative(factor)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignShadowSourceAngleFactor, factor,
                           "shadowSourceAngleFactor");
}

Result<void> DirectionalLightComponent::SetShadowAmount(float amount) noexcept {
    if (!component_checks::InRange(amount, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignShadowAmount, amount, "shadowAmount");
}

Result<void>
DirectionalLightComponent::SetDynamicShadowDistanceMovableLight(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignDynamicShadowDistanceMovableLight,
                           distance, "dynamicShadowDistanceMovableLight");
}

Result<void>
DirectionalLightComponent::SetDynamicShadowDistanceStationaryLight(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignDynamicShadowDistanceStationaryLight,
                           distance, "dynamicShadowDistanceStationaryLight");
}

Result<void> DirectionalLightComponent::SetDynamicShadowCascades(int32 cascades) noexcept {
    if (cascades < 0 || cascades > MaxShadowCascades) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignDynamicShadowCascades, cascades,
                           "dynamicShadowCascades");
}

Result<void> DirectionalLightComponent::SetCascadeDistributionExponent(float exponent) noexcept {
    if (!component_checks::InRange(exponent, MinCascadeDistributionExponent,
                                   MaxCascadeDistributionExponent)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCascadeDistributionExponent, exponent,
                           "cascadeDistributionExponent");
}

Result<void> DirectionalLightComponent::SetCascadeTransitionFraction(float fraction) noexcept {
    if (!component_checks::InRange(fraction, MinCascadeTransitionFraction,
                                   MaxCascadeTransitionFraction)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCascadeTransitionFraction, fraction,
                           "cascadeTransitionFraction");
}

Result<void>
DirectionalLightComponent::SetShadowCascadeBiasDistribution(float distribution) noexcept {
    if (!component_checks::InRange(distribution, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignShadowCascadeBiasDistribution,
                           distribution, "shadowCascadeBiasDistribution");
}

Result<void> DirectionalLightComponent::SetShadowDistanceFadeoutFraction(float fraction) noexcept {
    if (!component_checks::InRange(fraction, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignShadowDistanceFadeoutFraction,
                           fraction, "shadowDistanceFadeoutFraction");
}

Result<void> DirectionalLightComponent::SetFarShadowCascadeCount(int32 count) noexcept {
    if (count < 0 || count > MaxShadowCascades) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignFarShadowCascadeCount, count,
                           "farShadowCascadeCount");
}

Result<void> DirectionalLightComponent::SetFarShadowDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignFarShadowDistance, distance,
                           "farShadowDistance");
}

Result<void> DirectionalLightComponent::SetForwardShadingPriority(int32 priority) noexcept {
    if (priority < 0) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignForwardShadingPriority, priority,
                           "forwardShadingPriority");
}

Result<void> DirectionalLightComponent::SetAtmosphereSunLight(bool sun) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignAtmosphereSunLight, sun,
                           "atmosphereSunLight");
}

Result<void> DirectionalLightComponent::SetAtmosphereSunLightIndex(int32 index) noexcept {
    if (index < 0 || index > MaxAtmosphereSunLightIndex) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignAtmosphereSunLightIndex, index,
                           "atmosphereSunLightIndex");
}

Result<void>
DirectionalLightComponent::SetAtmosphereSunDiskColorScale(const LinearColor& scale) noexcept {
    if (!scale.IsFinite()) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignAtmosphereSunDiskColorScale, scale,
                           "atmosphereSunDiskColorScale");
}

Result<void>
DirectionalLightComponent::SetCloudScatteredLuminanceScale(const LinearColor& scale) noexcept {
    if (!scale.IsFinite()) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudScatteredLuminanceScale, scale,
                           "cloudScatteredLuminanceScale");
}

Result<void> DirectionalLightComponent::SetEnableLightShaftOcclusion(bool enable) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignEnableLightShaftOcclusion, enable,
                           "enableLightShaftOcclusion");
}

Result<void> DirectionalLightComponent::SetOcclusionMaskDarkness(float darkness) noexcept {
    if (!component_checks::NonNegative(darkness) || darkness > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignOcclusionMaskDarkness, darkness,
                           "occlusionMaskDarkness");
}

Result<void> DirectionalLightComponent::SetCastCloudShadows(bool cast) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignCastCloudShadows, cast,
                           "castCloudShadows");
}

Result<void> DirectionalLightComponent::SetCloudShadowStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowStrength, strength,
                           "cloudShadowStrength");
}

Result<void>
DirectionalLightComponent::SetCloudShadowOnAtmosphereStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowOnAtmosphereStrength,
                           strength, "cloudShadowOnAtmosphereStrength");
}

Result<void> DirectionalLightComponent::SetCloudShadowOnSurfaceStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowOnSurfaceStrength, strength,
                           "cloudShadowOnSurfaceStrength");
}

Result<void> DirectionalLightComponent::SetCloudShadowDepthBias(float bias) noexcept {
    if (!math::IsFinite(bias)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowDepthBias, bias,
                           "cloudShadowDepthBias");
}

Result<void> DirectionalLightComponent::SetCloudShadowExtent(float extent) noexcept {
    if (!math::IsFinite(extent) || extent < MinCloudShadowExtent || extent > MaxCloudShadowExtent) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowExtent, extent,
                           "cloudShadowExtent");
}

Result<void> DirectionalLightComponent::SetCloudShadowMapResolutionScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < MinCloudShadowScale) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowMapResolutionScale, scale,
                           "cloudShadowMapResolutionScale");
}

Result<void> DirectionalLightComponent::SetCloudShadowRaySampleCountScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < MinCloudShadowScale) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignCloudShadowRaySampleCountScale, scale,
                           "cloudShadowRaySampleCountScale");
}

Result<void> DirectionalLightComponent::SetUseInsetShadowsForMovableObjects(bool use) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignUseInsetShadowsForMovableObjects, use,
                           "useInsetShadowsForMovableObjects");
}

Result<void> DirectionalLightComponent::SetCastShadowsOnClouds(bool cast) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignCastShadowsOnClouds, cast,
                           "castShadowsOnClouds");
}

Result<void> DirectionalLightComponent::SetCastShadowsOnAtmosphere(bool cast) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignCastShadowsOnAtmosphere, cast,
                           "castShadowsOnAtmosphere");
}

Result<void> DirectionalLightComponent::SetPerPixelAtmosphereTransmittance(bool enable) noexcept {
    return ChangeLightData(&DirectionalLightComponent::AssignPerPixelAtmosphereTransmittance,
                           enable, "perPixelAtmosphereTransmittance");
}

Result<void> DirectionalLightComponent::SetOcclusionDepthRange(float range) noexcept {
    if (!math::IsFinite(range) || !(range > 0.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignOcclusionDepthRange, range,
                           "occlusionDepthRange");
}

Result<void>
DirectionalLightComponent::SetLightShaftOverrideDirection(const Vec3d& direction) noexcept {
    if (!math::IsFinite(direction.x) || !math::IsFinite(direction.y) ||
        !math::IsFinite(direction.z)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&DirectionalLightComponent::AssignLightShaftOverrideDirection, direction,
                           "lightShaftOverrideDirection");
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> DirectionalLightComponent::SettleEditedField(Guid field) noexcept {
    // UE UDirectionalLightComponent::PostEditChangeProperty.
    using Type = GeneratedType<DirectionalLightComponent>;
    if (field == Type::NotifyId<&DirectionalLightComponent::lightSourceAngle_>()) {
        return AssignLightSourceAngle(math::Max(lightSourceAngle_, 0.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::lightSourceSoftAngle_>()) {
        return AssignLightSourceSoftAngle(math::Max(lightSourceSoftAngle_, 0.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::shadowSourceAngleFactor_>()) {
        return AssignShadowSourceAngleFactor(math::Max(shadowSourceAngleFactor_, 0.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::dynamicShadowDistanceMovableLight_>()) {
        return AssignDynamicShadowDistanceMovableLight(
            math::Max(dynamicShadowDistanceMovableLight_, 0.0f));
    }

    if (field ==
        Type::NotifyId<&DirectionalLightComponent::dynamicShadowDistanceStationaryLight_>()) {
        return AssignDynamicShadowDistanceStationaryLight(
            math::Max(dynamicShadowDistanceStationaryLight_, 0.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::shadowCascadeBiasDistribution_>()) {
        return AssignShadowCascadeBiasDistribution(
            math::Clamp(shadowCascadeBiasDistribution_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::dynamicShadowCascades_>()) {
        return AssignDynamicShadowCascades(
            math::Clamp(dynamicShadowCascades_, 0, MaxShadowCascades));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::farShadowCascadeCount_>()) {
        return AssignFarShadowCascadeCount(
            math::Clamp(farShadowCascadeCount_, 0, MaxShadowCascades));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::cascadeDistributionExponent_>()) {
        return AssignCascadeDistributionExponent(math::Clamp(cascadeDistributionExponent_,
                                                             MinCascadeDistributionExponent,
                                                             MaxCascadeDistributionExponent));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::cascadeTransitionFraction_>()) {
        return AssignCascadeTransitionFraction(math::Clamp(cascadeTransitionFraction_,
                                                           MinCascadeTransitionFraction,
                                                           MaxCascadeTransitionFraction));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::shadowDistanceFadeoutFraction_>()) {
        return AssignShadowDistanceFadeoutFraction(
            math::Clamp(shadowDistanceFadeoutFraction_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&DirectionalLightComponent::shadowAmount_>()) {
        return AssignShadowAmount(math::Clamp(shadowAmount_, 0.0f, 1.0f));
    }

    return LightComponent::SettleEditedField(field);
}

AssetId DirectionalLightComponent::EditorSprite() const noexcept {
    return editor_sprites::DirectionalLight;
}

Optional<Color> DirectionalLightComponent::EditorArrowColor() const noexcept {
    return LightColor();
}
#endif

} // namespace rocks
