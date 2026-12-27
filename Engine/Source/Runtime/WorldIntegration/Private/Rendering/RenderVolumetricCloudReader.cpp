#include <WorldIntegration/Rendering/RenderVolumetricCloudReader.h>

#include <Core/Math/Color.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>

namespace rocks {

// UE FVolumetricCloudSceneProxy다: 거리는 km 그대로, 지면 albedo는 sRGB 8비트 → 선형이다. UE는
// 보이지 않는 구름을 장면에 넣지 않는다.
render::RenderVolumetricCloudDesc
MakeRenderVolumetricCloudDesc(const VolumetricCloudComponent& cloud) noexcept {
    render::RenderVolumetricCloudDesc desc;
    desc.present = cloud.IsVisible();
    desc.layerBottomAltitudeKm = cloud.LayerBottomAltitude();
    desc.layerHeightKm = cloud.LayerHeight();
    desc.tracingStartMaxDistanceKm = cloud.TracingStartMaxDistance();
    desc.tracingStartDistanceFromCameraKm = cloud.TracingStartDistanceFromCamera();
    desc.tracingMaxDistanceMode =
        cloud.TracingMaxDistanceMode() ==
                VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView
            ? render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView
            : render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
    desc.tracingMaxDistanceKm = cloud.TracingMaxDistance();
    desc.planetRadiusKm = cloud.PlanetRadius();
    const LinearColor albedo = LinearColor::FromSRGB(cloud.GroundAlbedo());
    desc.groundAlbedo = Vec3d(albedo.r, albedo.g, albedo.b);
    desc.usePerSampleAtmosphericLightTransmittance =
        cloud.UsesPerSampleAtmosphericLightTransmittance();
    desc.skyLightCloudBottomOcclusion = cloud.SkyLightCloudBottomOcclusion();
    desc.viewSampleCountScale = cloud.ViewSampleCountScale();
    desc.reflectionViewSampleCountScale = cloud.ReflectionViewSampleCountScale();
    desc.shadowViewSampleCountScale = cloud.ShadowViewSampleCountScale();
    desc.shadowReflectionViewSampleCountScale = cloud.ShadowReflectionViewSampleCountScale();
    desc.shadowTracingDistanceKm = cloud.ShadowTracingDistance();
    desc.stopTracingTransmittanceThreshold = cloud.StopTracingTransmittanceThreshold();
    desc.aerialPerspectiveRayleighScatteringStartDistanceKm =
        cloud.AerialPerspectiveRayleighScatteringStartDistance();
    desc.aerialPerspectiveRayleighScatteringFadeDistanceKm =
        cloud.AerialPerspectiveRayleighScatteringFadeDistance();
    desc.aerialPerspectiveMieScatteringStartDistanceKm =
        cloud.AerialPerspectiveMieScatteringStartDistance();
    desc.aerialPerspectiveMieScatteringFadeDistanceKm =
        cloud.AerialPerspectiveMieScatteringFadeDistance();
    desc.holdout = cloud.IsHoldout();
    desc.renderInMainPass = cloud.RendersInMainPass();
    desc.visibleInRealTimeSkyCaptures = cloud.IsVisibleInRealTimeSkyCaptures();
    desc.windVelocity = cloud.WindVelocity();
    return desc;
}

void FillRenderCloudLight(const DirectionalLightComponent& sun,
                          render::RenderLightDesc& desc) noexcept {
    const LinearColor scattered = sun.CloudScatteredLuminanceScale();
    desc.cloudScatteredLuminanceScale = Vec3d(scattered.r, scattered.g, scattered.b);
    // 구름 그림자(Renderer 44.5d절 VC4) — 값 그대로(km), 쓰는 조건은 렌더러가 본다.
    desc.castCloudShadows = sun.CastsCloudShadows();
    desc.cloudShadowStrength = sun.CloudShadowStrength();
    desc.cloudShadowOnAtmosphereStrength = sun.CloudShadowOnAtmosphereStrength();
    desc.cloudShadowOnSurfaceStrength = sun.CloudShadowOnSurfaceStrength();
    desc.cloudShadowDepthBias = sun.CloudShadowDepthBias();
    desc.cloudShadowExtent = sun.CloudShadowExtent();
    desc.cloudShadowMapResolutionScale = sun.CloudShadowMapResolutionScale();
    desc.cloudShadowRaySampleCountScale = sun.CloudShadowRaySampleCountScale();
    desc.castShadowsOnClouds = sun.CastsShadowsOnClouds();
}

void FillRenderCloudAmbientOcclusion(const SkyLightComponent& sky,
                                     render::RenderSkyLightDesc& desc) noexcept {
    desc.cloudAmbientOcclusion = sky.UsesCloudAmbientOcclusion();
    desc.cloudAmbientOcclusionStrength = sky.CloudAmbientOcclusionStrength();
    desc.cloudAmbientOcclusionExtentKm = sky.CloudAmbientOcclusionExtent();
    desc.cloudAmbientOcclusionMapResolutionScale = sky.CloudAmbientOcclusionMapResolutionScale();
    desc.cloudAmbientOcclusionApertureScale = sky.CloudAmbientOcclusionApertureScale();
}

} // namespace rocks
