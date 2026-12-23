#include <WorldIntegration/Rendering/RenderHeightFogReader.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeightFogSettings.generated.h>

namespace rocks {

namespace render_height_fog_reader {

namespace {

Vec3d ToVector(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

} // namespace

} // namespace render_height_fog_reader

render::RenderHeightFogDesc MakeRenderHeightFogDesc(const HeightFogComponent& fog) noexcept {
    using namespace render_height_fog_reader;
    const HeightFogSettings& settings = fog.Settings();
    render::RenderHeightFogDesc desc;
    desc.present = fog.IsFogVisible();
    desc.density[0] = settings.fogDensity / HeightFogComponent::DensityArtistScale;
    desc.heightFalloff[0] = settings.fogHeightFalloff / HeightFogComponent::DensityArtistScale;
    desc.density[1] = settings.secondFogData.fogDensity / HeightFogComponent::DensityArtistScale;
    desc.heightFalloff[1] =
        settings.secondFogData.fogHeightFalloff / HeightFogComponent::DensityArtistScale;
    desc.height[0] = fog.FogHeight();
    desc.height[1] = fog.SecondFogHeight();
    desc.inscatteringColor = ToVector(settings.fogInscatteringLuminance);
    desc.directionalInscatteringColor = ToVector(settings.directionalInscatteringLuminance);
    desc.skyAtmosphereAmbientContributionColorScale =
        ToVector(settings.skyAtmosphereAmbientContributionColorScale);
    desc.directionalInscatteringExponent = settings.directionalInscatteringExponent;
    desc.directionalInscatteringStartDistance = settings.directionalInscatteringStartDistance;
    desc.maxOpacity = settings.fogMaxOpacity;
    desc.startDistance = settings.startDistance;
    desc.endDistance = settings.endDistance;
    desc.cutoffDistance = settings.fogCutoffDistance;
    desc.volumetricFog = settings.enableVolumetricFog;
    // 볼륨 안개 값(Renderer 40.5a절 VF1 — UE SceneCore.cpp:404–430)이다.
    desc.volumetricFogScatteringDistribution =
        math::Clamp(settings.volumetricFogScatteringDistribution,
                    -render::RenderVolumetricFogMaxPhaseG, render::RenderVolumetricFogMaxPhaseG);
    const LinearColor albedo = LinearColor::FromSRGB(settings.volumetricFogAlbedo);
    desc.volumetricFogAlbedo = Vec3d(albedo.r, albedo.g, albedo.b);
    desc.volumetricFogEmissive =
        ToVector(settings.volumetricFogEmissive) * render::RenderVolumetricFogEmissiveScale;
    desc.volumetricFogExtinctionScale = settings.volumetricFogExtinctionScale;
    desc.volumetricFogDistance =
        math::Max(settings.volumetricFogStartDistance + settings.volumetricFogDistance, 0.0f);
    desc.volumetricFogStartDistance = settings.volumetricFogStartDistance;
    desc.volumetricFogNearFadeInDistanceInv = settings.volumetricFogNearFadeInDistance > 0.0f
                                                  ? 1.0f / settings.volumetricFogNearFadeInDistance
                                                  : render::RenderVolumetricFogNoNearFadeInv;
    desc.volumetricFogStaticLightingScatteringIntensity =
        settings.volumetricFogStaticLightingScatteringIntensity;
    desc.overrideLightColorsWithFogInscatteringColors =
        settings.overrideLightColorsWithFogInscatteringColors;
    desc.renderInMainPass = settings.renderInMainPass;
    desc.visibleInReflectionCaptures = settings.visibleInReflectionCaptures;
    desc.visibleInRealTimeSkyCaptures = settings.visibleInRealTimeSkyCaptures;
    desc.holdout = settings.holdout;
    return desc;
}

} // namespace rocks
