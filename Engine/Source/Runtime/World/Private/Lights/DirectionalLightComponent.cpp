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

    return ChangeLightData(lightSourceAngle_, degrees, "lightSourceAngle");
}

Result<void> DirectionalLightComponent::SetLightSourceSoftAngle(float degrees) noexcept {
    if (!component_checks::NonNegative(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(lightSourceSoftAngle_, degrees, "lightSourceSoftAngle");
}

Result<void> DirectionalLightComponent::SetShadowAmount(float amount) noexcept {
    if (!component_checks::InRange(amount, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowAmount_, amount, "shadowAmount");
}

Result<void>
DirectionalLightComponent::SetDynamicShadowDistanceMovableLight(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(dynamicShadowDistanceMovableLight_, distance,
                           "dynamicShadowDistanceMovableLight");
}

Result<void>
DirectionalLightComponent::SetDynamicShadowDistanceStationaryLight(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(dynamicShadowDistanceStationaryLight_, distance,
                           "dynamicShadowDistanceStationaryLight");
}

Result<void> DirectionalLightComponent::SetDynamicShadowCascades(int32 cascades) noexcept {
    if (cascades < 0 || cascades > MaxShadowCascades) {
        return component_checks::Invalid();
    }

    return ChangeLightData(dynamicShadowCascades_, cascades, "dynamicShadowCascades");
}

Result<void> DirectionalLightComponent::SetCascadeDistributionExponent(float exponent) noexcept {
    if (!component_checks::InRange(exponent, MinCascadeDistributionExponent,
                                   MaxCascadeDistributionExponent)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cascadeDistributionExponent_, exponent, "cascadeDistributionExponent");
}

Result<void> DirectionalLightComponent::SetCascadeTransitionFraction(float fraction) noexcept {
    if (!component_checks::InRange(fraction, MinCascadeTransitionFraction,
                                   MaxCascadeTransitionFraction)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cascadeTransitionFraction_, fraction, "cascadeTransitionFraction");
}

Result<void>
DirectionalLightComponent::SetShadowCascadeBiasDistribution(float distribution) noexcept {
    if (!component_checks::InRange(distribution, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowCascadeBiasDistribution_, distribution,
                           "shadowCascadeBiasDistribution");
}

Result<void> DirectionalLightComponent::SetShadowDistanceFadeoutFraction(float fraction) noexcept {
    if (!component_checks::InRange(fraction, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(shadowDistanceFadeoutFraction_, fraction,
                           "shadowDistanceFadeoutFraction");
}

Result<void> DirectionalLightComponent::SetFarShadowCascadeCount(int32 count) noexcept {
    if (count < 0 || count > MaxShadowCascades) {
        return component_checks::Invalid();
    }

    return ChangeLightData(farShadowCascadeCount_, count, "farShadowCascadeCount");
}

Result<void> DirectionalLightComponent::SetFarShadowDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(farShadowDistance_, distance, "farShadowDistance");
}

Result<void> DirectionalLightComponent::SetForwardShadingPriority(int32 priority) noexcept {
    if (priority < 0) {
        return component_checks::Invalid();
    }

    return ChangeLightData(forwardShadingPriority_, priority, "forwardShadingPriority");
}

Result<void> DirectionalLightComponent::SetAtmosphereSunLight(bool sun) noexcept {
    return ChangeLightData(atmosphereSunLight_, sun, "atmosphereSunLight");
}

Result<void> DirectionalLightComponent::SetAtmosphereSunLightIndex(int32 index) noexcept {
    if (index < 0 || index > MaxAtmosphereSunLightIndex) {
        return component_checks::Invalid();
    }

    return ChangeLightData(atmosphereSunLightIndex_, index, "atmosphereSunLightIndex");
}

Result<void>
DirectionalLightComponent::SetAtmosphereSunDiskColorScale(const LinearColor& scale) noexcept {
    if (!scale.IsFinite()) {
        return component_checks::Invalid();
    }

    return ChangeLightData(atmosphereSunDiskColorScale_, scale, "atmosphereSunDiskColorScale");
}

Result<void>
DirectionalLightComponent::SetCloudScatteredLuminanceScale(const LinearColor& scale) noexcept {
    if (!scale.IsFinite()) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudScatteredLuminanceScale_, scale, "cloudScatteredLuminanceScale");
}

Result<void> DirectionalLightComponent::SetEnableLightShaftOcclusion(bool enable) noexcept {
    return ChangeLightData(enableLightShaftOcclusion_, enable, "enableLightShaftOcclusion");
}

Result<void> DirectionalLightComponent::SetOcclusionMaskDarkness(float darkness) noexcept {
    if (!component_checks::NonNegative(darkness) || darkness > 1.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(occlusionMaskDarkness_, darkness, "occlusionMaskDarkness");
}

Result<void> DirectionalLightComponent::SetCastCloudShadows(bool cast) noexcept {
    return ChangeLightData(castCloudShadows_, cast, "castCloudShadows");
}

Result<void> DirectionalLightComponent::SetCloudShadowStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowStrength_, strength, "cloudShadowStrength");
}

Result<void>
DirectionalLightComponent::SetCloudShadowOnAtmosphereStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowOnAtmosphereStrength_, strength,
                           "cloudShadowOnAtmosphereStrength");
}

Result<void> DirectionalLightComponent::SetCloudShadowOnSurfaceStrength(float strength) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowOnSurfaceStrength_, strength, "cloudShadowOnSurfaceStrength");
}

Result<void> DirectionalLightComponent::SetCloudShadowDepthBias(float bias) noexcept {
    if (!math::IsFinite(bias)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowDepthBias_, bias, "cloudShadowDepthBias");
}

Result<void> DirectionalLightComponent::SetCloudShadowExtent(float extent) noexcept {
    if (!math::IsFinite(extent) || extent < MinCloudShadowExtent || extent > MaxCloudShadowExtent) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowExtent_, extent, "cloudShadowExtent");
}

Result<void> DirectionalLightComponent::SetCloudShadowMapResolutionScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < MinCloudShadowScale) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowMapResolutionScale_, scale, "cloudShadowMapResolutionScale");
}

Result<void> DirectionalLightComponent::SetCloudShadowRaySampleCountScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale < MinCloudShadowScale) {
        return component_checks::Invalid();
    }

    return ChangeLightData(cloudShadowRaySampleCountScale_, scale,
                           "cloudShadowRaySampleCountScale");
}

Result<void> DirectionalLightComponent::SetUseInsetShadowsForMovableObjects(bool use) noexcept {
    return ChangeLightData(useInsetShadowsForMovableObjects_, use,
                           "useInsetShadowsForMovableObjects");
}

Result<void> DirectionalLightComponent::SetCastShadowsOnClouds(bool cast) noexcept {
    return ChangeLightData(castShadowsOnClouds_, cast, "castShadowsOnClouds");
}

Result<void> DirectionalLightComponent::SetCastShadowsOnAtmosphere(bool cast) noexcept {
    return ChangeLightData(castShadowsOnAtmosphere_, cast, "castShadowsOnAtmosphere");
}

Result<void> DirectionalLightComponent::SetPerPixelAtmosphereTransmittance(bool enable) noexcept {
    return ChangeLightData(perPixelAtmosphereTransmittance_, enable,
                           "perPixelAtmosphereTransmittance");
}

Result<void> DirectionalLightComponent::SetOcclusionDepthRange(float range) noexcept {
    if (!math::IsFinite(range) || !(range > 0.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(occlusionDepthRange_, range, "occlusionDepthRange");
}

Result<void>
DirectionalLightComponent::SetLightShaftOverrideDirection(const Vec3d& direction) noexcept {
    if (!math::IsFinite(direction.x) || !math::IsFinite(direction.y) ||
        !math::IsFinite(direction.z)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(lightShaftOverrideDirection_, direction, "lightShaftOverrideDirection");
}

#if ROCKS_WITH_EDITOR_DATA
AssetId DirectionalLightComponent::EditorSprite() const noexcept {
    return editor_sprites::DirectionalLight;
}

Optional<Color> DirectionalLightComponent::EditorArrowColor() const noexcept {
    return LightColor();
}
#endif

} // namespace rocks
