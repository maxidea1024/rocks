#include "PathTracingCVars.h"

#include <Config/CVar.h>
#include <Renderer/PathTracingSystemSettings.h>

// 경로 추적의 설정이다(Docs/Design/RayScene 10.9절 — UE r.PathTracing.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace path_tracing_cvars_detail {

constexpr PathTracingSystemSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.path_tracing.enabled", Defaults.enabled)
        .Help("Draw views that use the path tracing render mode. They are not drawn when it is "
              "off (UE r.PathTracing).");

constinit CVar<int32> SamplesPerPixelVar =
    cvar::Var("render.path_tracing.samples_per_pixel", Defaults.samplesPerPixel)
        .Help("Samples accumulated for each pixel in every view. 0 or less uses the setting of the "
              "view (UE r.PathTracing.SamplesPerPixel).")
        .Range(-1, 1000000);

constinit CVar<int32> MaxBouncesVar =
    cvar::Var("render.path_tracing.max_bounces", Defaults.maxBounces)
        .Help("Bounces of each path in every view. 0 shows only emission. -1 uses the setting of "
              "the view (UE r.PathTracing.MaxBounces).")
        .Range(-1, 1000);

constinit CVar<float> FilterWidthVar =
    cvar::Var("render.path_tracing.filter_width", Defaults.filterWidth)
        .Help("Width of the pixel filter, in pixels. 0 traces only the pixel center (UE "
              "r.PathTracing.FilterWidth).")
        .Range(0.0f, 16.0f);

constinit CVar<float> MaxPathIntensityVar =
    cvar::Var("render.path_tracing.max_path_intensity", Defaults.maxPathIntensity)
        .Help("Clamp for the exposed brightness that one bounced ray adds in every view. Lower "
              "values remove bright dots but lose energy. 0 does not clamp. -1 uses the setting of "
              "the view (UE r.PathTracing.MaxPathIntensity).")
        .Range(-1.0f, 65504.0f);

constinit CVar<int32> EmissiveMaterialsVar =
    cvar::Var("render.path_tracing.emissive_materials", Defaults.emissiveMaterials)
        .Help("Add the emission of surfaces that bounced rays hit. 0 is off and 1 is on in every "
              "view. -1 uses the setting of the view (UE r.PathTracing.EnableEmissive).")
        .Range(-1, 1);

constinit CVar<int32> ReferenceDepthOfFieldVar =
    cvar::Var("render.path_tracing.reference_depth_of_field", Defaults.referenceDepthOfField)
        .Help("Trace camera rays through a lens instead of blurring the image afterwards. 0 is off "
              "and 1 is on in every view that has depth of field. -1 uses the setting of the view "
              "(UE r.PathTracing.EnableReferenceDOF).")
        .Range(-1, 1);

constinit CVar<bool> ApproximateCausticsVar =
    cvar::Var("render.path_tracing.approximate_caustics", Defaults.approximateCaustics)
        .Help("Treat surfaces behind a rough bounce as at least as rough. Removes bright dots and "
              "blurs caustics (UE r.PathTracing.ApproximateCaustics).");

constinit CVar<int32> MaxTransparentLayersVar =
    cvar::Var("render.path_tracing.max_transparent_layers", Defaults.maxTransparentLayers)
        .Help("Translucent surfaces that a path can pass straight through in addition to its "
              "bounces. What lies behind further surfaces is black. Each one adds passes to every "
              "sample of a scene that has translucent surfaces.")
        .Range(0, 64);

constinit CVar<int32> MaxSubsurfaceBouncesVar =
    cvar::Var("render.path_tracing.max_subsurface_bounces", Defaults.maxSubsurfaceBounces)
        .Help("Times that light can scatter below a surface before it is dropped. 0 replaces "
              "subsurface scattering with diffuse reflection (UE r.PathTracing.MaxSSSBounces).")
        .Range(0, 4096);

constinit CVar<float> SubsurfaceGuidingRatioVar =
    cvar::Var("render.path_tracing.subsurface_guiding_ratio", Defaults.subsurfaceGuidingRatio)
        .Help("Share of the steps below a surface that are guided back toward it. Changes only "
              "the noise, not the result (UE r.PathTracing.SSSGuidingRatio).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> EnergyConservationVar =
    cvar::Var("render.path_tracing.energy_conservation", Defaults.energyConservation)
        .Help("Return the light that rough reflections and rough glass lose between their "
              "microfacets. Without it surfaces reflect the same light as in the raster renderer "
              "(UE r.Material.EnergyConservation).");

constinit CVar<float> DecalRoughnessCutoffVar =
    cvar::Var("render.path_tracing.decal_roughness_cutoff", Defaults.decalRoughnessCutoff)
        .Help("Decals are not evaluated behind a bounce that is at least this rough. 0 removes "
              "decals and 1 always evaluates them (UE r.PathTracing.DecalRoughnessCutoff).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> SkyLightSamplingVar =
    cvar::Var("render.path_tracing.sky_light_sampling", Defaults.skyLightSampling)
        .Help("Send shadow rays toward the bright parts of the sky. The result is the same without "
              "it, but small bright areas such as a sun in the sky cube become noisy.");

constinit CVar<int32> ReferenceAtmosphereVar =
    cvar::Var("render.path_tracing.reference_atmosphere", Defaults.referenceAtmosphere)
        .Help("Trace paths through the sky atmosphere instead of drawing the sky passes. The sky "
              "light is not used then. 0 is off and 1 is on in every view. -1 uses the setting of "
              "the view (UE r.PathTracing.EnableReferenceAtmosphere).")
        .Range(-1, 1);

constinit CVar<bool> AtmosphereGroundVar =
    cvar::Var("render.path_tracing.atmosphere_ground", Defaults.atmosphereGround)
        .Help("Show the ground of the planet to the camera when paths go through the atmosphere. "
              "Without it only light scattered in the air sees the ground (UE "
              "r.PathTracing.EnableAtmosphereGround).");

constinit CVar<bool> AnalyticTransmittanceVar =
    cvar::Var("render.path_tracing.analytic_transmittance", Defaults.analyticTransmittance)
        .Help("Compute how much light passes fog and air with a formula instead of estimating it "
              "by random steps. Changes only the noise and cost, not the result (UE "
              "r.PathTracing.UseAnalyticTransmittance).");

constinit CVar<int32> MaxVolumeStepsVar =
    cvar::Var("render.path_tracing.max_volume_steps", Defaults.maxVolumeSteps)
        .Help("Steps that one ray can take through fog and air. Light does not scatter beyond the "
              "last step (UE r.PathTracing.MaxRaymarchSteps).")
        .Range(1, 65536);

constinit CVar<float> FogDensityClampVar =
    cvar::Var("render.path_tracing.fog_density_clamp", Defaults.fogDensityClamp)
        .Help("How many times denser fog can become below its height. Lower values shorten the "
              "steps through deep valleys (UE r.PathTracing.FogDensityClamp).")
        .Range(1.0f, 256.0f);

constinit CVar<bool> VolumeLightSamplingVar =
    cvar::Var("render.path_tracing.volume_light_sampling", Defaults.volumeLightSampling)
        .Help("Pick a point light, spot light or rect light along every ray that goes through fog, "
              "air or volumes. Changes only the noise and cost, not the result (UE "
              "r.PathTracing.VolumeMISMode).");

constinit CVar<float> HeterogeneousVoxelSizeVar =
    cvar::Var("render.path_tracing.heterogeneous_voxel_size", Defaults.heterogeneousVoxelSize)
        .Help("Size in centimeters of the smallest cell of the grid that holds heterogeneous "
              "volumes. Smaller cells keep more detail and cost more memory and time (UE "
              "r.HeterogeneousVolumes.OrthoGrid.ShadingRate).")
        .Range(0.1f, 100.0f);

constinit CVar<bool> ReferenceCloudsVar =
    cvar::Var("render.path_tracing.reference_clouds", Defaults.referenceClouds)
        .Help("Trace paths through volumetric clouds in views whose paths go through the "
              "atmosphere. Without it the clouds of the raster renderer are drawn over the image "
              "(UE r.PathTracing.EnableReferenceClouds).");

constinit CVar<int32> CloudMapResolutionVar =
    cvar::Var("render.path_tracing.cloud_map_resolution", Defaults.cloudMapResolution)
        .Help("Cells along each side of the map that lets rays skip empty sky. More cells follow "
              "the clouds more closely and cost more memory (UE "
              "r.PathTracing.CloudAccelerationMap.Resolution).")
        .Range(16, 2048);

constinit CVar<int32> CloudMapSamplesVar =
    cvar::Var("render.path_tracing.cloud_map_samples", Defaults.cloudMapSamples)
        .Help("How many times the cloud material is measured in each cell of the map. Too few "
              "samples miss thin or dense parts of the clouds (UE "
              "r.PathTracing.CloudAccelerationMap.NumSamples).")
        .Range(1, 1024);

constinit CVar<int32> CloudMultipleScatteringVar =
    cvar::Var("render.path_tracing.cloud_multiple_scattering", Defaults.cloudMultipleScattering)
        .Help("How light bounces inside clouds. 0 scatters once. 1 approximates further bounces "
              "with the multiple scattering settings of the material. 2 follows every bounce, "
              "which is slow and needs many bounces (UE r.PathTracing.CloudMultipleScatterMode).")
        .Range(0, 2);

constinit CVar<float> CloudRoughnessCutoffVar =
    cvar::Var("render.path_tracing.cloud_roughness_cutoff", Defaults.cloudRoughnessCutoff)
        .Help("Paths that are rougher than this do not see clouds. 1 shows clouds to every path "
              "(UE r.PathTracing.CloudRoughnessCutoff).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> AdaptiveSamplingVar =
    cvar::Var("render.path_tracing.adaptive_sampling", Defaults.adaptiveSampling)
        .Help("Stop sampling pixels that are already smooth (UE r.PathTracing.AdaptiveSampling).");

constinit CVar<float> AdaptiveErrorThresholdVar =
    cvar::Var("render.path_tracing.adaptive_error_threshold", Defaults.adaptiveErrorThreshold)
        .Help("Adaptive sampling stops at a pixel when its error after tone mapping falls below "
              "this value (UE r.PathTracing.AdaptiveSampling.ErrorThreshold).")
        .Range(0.000001f, 1.0f);

constinit CVar<int32> DenoiserVar =
    cvar::Var("render.path_tracing.denoiser", Defaults.denoiser)
        .Help("Remove the noise that is left after the last sample. Needs a plugin that provides a "
              "denoiser. 0 is off and 1 is on in every view. -1 uses the setting of the view (UE "
              "r.PathTracing.Denoiser).")
        .Range(-1, 1);

} // namespace path_tracing_cvars_detail

Result<void> RegisterPathTracingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = path_tracing_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::SamplesPerPixelVar, cvars::MaxBouncesVar, cvars::FilterWidthVar,
        cvars::MaxPathIntensityVar, cvars::EmissiveMaterialsVar, cvars::ReferenceDepthOfFieldVar,
        cvars::ApproximateCausticsVar, cvars::MaxTransparentLayersVar,
        cvars::MaxSubsurfaceBouncesVar, cvars::SubsurfaceGuidingRatioVar,
        cvars::EnergyConservationVar, cvars::DecalRoughnessCutoffVar, cvars::SkyLightSamplingVar,
        cvars::ReferenceAtmosphereVar, cvars::AtmosphereGroundVar, cvars::AnalyticTransmittanceVar,
        cvars::MaxVolumeStepsVar, cvars::FogDensityClampVar, cvars::VolumeLightSamplingVar,
        cvars::HeterogeneousVoxelSizeVar, cvars::ReferenceCloudsVar, cvars::CloudMapResolutionVar,
        cvars::CloudMapSamplesVar, cvars::CloudMultipleScatteringVar,
        cvars::CloudRoughnessCutoffVar, cvars::AdaptiveSamplingVar,
        cvars::AdaptiveErrorThresholdVar, cvars::DenoiserVar);
}

PathTracingSystemSettings PathTracingSystemSettingsFromCVars() noexcept {
    namespace cvars = path_tracing_cvars_detail;
    PathTracingSystemSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.samplesPerPixel = cvars::SamplesPerPixelVar.Get();
    settings.maxBounces = cvars::MaxBouncesVar.Get();
    settings.filterWidth = cvars::FilterWidthVar.Get();
    settings.maxPathIntensity = cvars::MaxPathIntensityVar.Get();
    settings.emissiveMaterials = cvars::EmissiveMaterialsVar.Get();
    settings.referenceDepthOfField = cvars::ReferenceDepthOfFieldVar.Get();
    settings.approximateCaustics = cvars::ApproximateCausticsVar.Get();
    settings.maxTransparentLayers = cvars::MaxTransparentLayersVar.Get();
    settings.maxSubsurfaceBounces = cvars::MaxSubsurfaceBouncesVar.Get();
    settings.subsurfaceGuidingRatio = cvars::SubsurfaceGuidingRatioVar.Get();
    settings.energyConservation = cvars::EnergyConservationVar.Get();
    settings.decalRoughnessCutoff = cvars::DecalRoughnessCutoffVar.Get();
    settings.skyLightSampling = cvars::SkyLightSamplingVar.Get();
    settings.referenceAtmosphere = cvars::ReferenceAtmosphereVar.Get();
    settings.atmosphereGround = cvars::AtmosphereGroundVar.Get();
    settings.analyticTransmittance = cvars::AnalyticTransmittanceVar.Get();
    settings.maxVolumeSteps = cvars::MaxVolumeStepsVar.Get();
    settings.fogDensityClamp = cvars::FogDensityClampVar.Get();
    settings.volumeLightSampling = cvars::VolumeLightSamplingVar.Get();
    settings.heterogeneousVoxelSize = cvars::HeterogeneousVoxelSizeVar.Get();
    settings.referenceClouds = cvars::ReferenceCloudsVar.Get();
    settings.cloudMapResolution = cvars::CloudMapResolutionVar.Get();
    settings.cloudMapSamples = cvars::CloudMapSamplesVar.Get();
    settings.cloudMultipleScattering = cvars::CloudMultipleScatteringVar.Get();
    settings.cloudRoughnessCutoff = cvars::CloudRoughnessCutoffVar.Get();
    settings.adaptiveSampling = cvars::AdaptiveSamplingVar.Get();
    settings.adaptiveErrorThreshold = cvars::AdaptiveErrorThresholdVar.Get();
    settings.denoiser = cvars::DenoiserVar.Get();
    return settings;
}

} // namespace rocks::render
