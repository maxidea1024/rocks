#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightComponentBase.h>
#include <World/SceneComponent.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/ComponentValueChecks.h>
#include "LightUnitMath.h"

// 광원 컴포넌트다(Docs/Design/EngineRuntime 24.2절, D1). 데이터·순수 계산만 있고 렌더 연결은 RS
// 단계다.
namespace rocks {

Result<void> SkyLightComponent::SetRealTimeCapture(bool realTime) noexcept {
    return ChangeLightData(&SkyLightComponent::AssignRealTimeCapture, realTime, "realTimeCapture");
}

Result<void> SkyLightComponent::SetSourceType(SkyLightSourceType type) noexcept {
    if (static_cast<uint8>(type) > static_cast<uint8>(SkyLightSourceType::SpecifiedCubemap)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignSourceType, type, "sourceType");
}

Result<void> SkyLightComponent::SetCubemap(const SoftObjectRef<Object>& cubemap) noexcept {
    if (auto valid = cubemap.Validate(); !valid) {
        return valid;
    }

    return ChangeLightData(&SkyLightComponent::AssignCubemap, cubemap, "cubemap");
}

Result<void> SkyLightComponent::SetSourceCubemapAngle(float degrees) noexcept {
    // UE는 범위를 자르지 않는다(UIMin 0·UIMax 360은 편집기 슬라이더 범위).
    if (!math::IsFinite(degrees)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignSourceCubemapAngle, degrees,
                           "sourceCubemapAngle");
}

int32 SkyLightComponent::SanitizeCubemapResolution(int32 resolution) noexcept {
    // UE SanitizeCubemapSize: 2의 거듭제곱으로 올린 뒤 [8, 최대]로 자른다. 최대를 넘는 입력은 올림
    // 전에 잘라 넘침을 막는다(결과는 같다 — 최대가 2의 거듭제곱이다).
    const int32 wanted = resolution < MaxCubemapResolution ? resolution : MaxCubemapResolution;
    int32 sanitized = MinCubemapResolution;
    while (sanitized < wanted) {
        sanitized <<= 1;
    }

    return sanitized;
}

Result<void> SkyLightComponent::SetCubemapResolution(int32 resolution) noexcept {
    if (resolution < 1) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignCubemapResolution,
                           SanitizeCubemapResolution(resolution), "cubemapResolution");
}

Result<void> SkyLightComponent::SetSkyDistanceThreshold(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignSkyDistanceThreshold, distance,
                           "skyDistanceThreshold");
}

Result<void> SkyLightComponent::SetCaptureEmissiveOnly(bool emissiveOnly) noexcept {
    return ChangeLightData(&SkyLightComponent::AssignCaptureEmissiveOnly, emissiveOnly,
                           "captureEmissiveOnly");
}

Result<void> SkyLightComponent::SetLowerHemisphereIsBlack(bool black) noexcept {
    return ChangeLightData(&SkyLightComponent::AssignLowerHemisphereIsBlack, black,
                           "lowerHemisphereIsBlack");
}

Result<void> SkyLightComponent::SetLowerHemisphereColor(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignLowerHemisphereColor, color,
                           "lowerHemisphereColor");
}

Result<void> SkyLightComponent::SetCloudAmbientOcclusion(bool enabled) noexcept {
    return ChangeLightData(&SkyLightComponent::AssignCloudAmbientOcclusion, enabled,
                           "cloudAmbientOcclusion");
}

Result<void> SkyLightComponent::SetCloudAmbientOcclusionStrength(float strength) noexcept {
    if (!component_checks::NonNegative(strength)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignCloudAmbientOcclusionStrength, strength,
                           "cloudAmbientOcclusionStrength");
}

Result<void> SkyLightComponent::SetCloudAmbientOcclusionExtent(float extentKm) noexcept {
    if (!component_checks::AtLeast(extentKm, MinCloudAmbientOcclusionExtent)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignCloudAmbientOcclusionExtent, extentKm,
                           "cloudAmbientOcclusionExtent");
}

Result<void> SkyLightComponent::SetCloudAmbientOcclusionMapResolutionScale(float scale) noexcept {
    if (!component_checks::AtLeast(scale, MinCloudAmbientOcclusionMapResolutionScale)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignCloudAmbientOcclusionMapResolutionScale, scale,
                           "cloudAmbientOcclusionMapResolutionScale");
}

Result<void> SkyLightComponent::SetCloudAmbientOcclusionApertureScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return ChangeLightData(&SkyLightComponent::AssignCloudAmbientOcclusionApertureScale, scale,
                           "cloudAmbientOcclusionApertureScale");
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkyLightComponent::SettleEditedField(Guid field) noexcept {
    // UE USkyLightComponent::PostEditChangeProperty.
    using Type = GeneratedType<SkyLightComponent>;
    if (field == Type::NotifyId<&SkyLightComponent::cubemapResolution_>()) {
        return AssignCubemapResolution(SanitizeCubemapResolution(cubemapResolution_));
    }

    return LightComponentBase::SettleEditedField(field);
}

AssetId SkyLightComponent::EditorSprite() const noexcept {
    return editor_sprites::SkyLight;
}
#endif

} // namespace rocks
