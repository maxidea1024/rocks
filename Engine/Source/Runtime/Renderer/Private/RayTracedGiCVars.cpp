#include "RayTracedGiCVars.h"

#include <Config/CVar.h>
#include <Renderer/RayTracedGiSettings.h>

// 광선 추적 GI의 설정이다(Docs/Design/RayScene 9.3.6절 — UE r.Lumen.ReSTIRGather.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace ray_traced_gi_cvars_detail {

constexpr RayTracedGiSettings Defaults;

constinit CVar<bool> EnabledVar = cvar::Var("render.ray_traced_gi.enabled", Defaults.enabled)
                                      .Help("Allow the ray traced global illumination method. "
                                            "Views that request it have no dynamic "
                                            "global illumination when it is off.");

constinit CVar<int32> DownsampleVar =
    cvar::Var("render.ray_traced_gi.downsample", static_cast<int32>(Defaults.downsample))
        .Help("Pixels per ray along each axis (UE r.Lumen.ReSTIRGather.DownsampleFactor).")
        .Range(1, 2);

constinit CVar<int32> MaxBouncesVar =
    cvar::Var("render.ray_traced_gi.max_bounces", Defaults.maxBounces)
        .Help("Ray hits lit along one path in every view. 0 sees only the sky. -1 uses the setting "
              "of the "
              "view.")
        .Range(-1, 64);

constinit CVar<float> MaxRayIntensityVar =
    cvar::Var("render.ray_traced_gi.max_ray_intensity", Defaults.maxRayIntensity)
        .Help(
            "Clamp for the exposed brightness of one ray. Lower values remove bright dots but lose "
            "energy (UE r.Lumen.ReSTIRGather.MaxRayIntensity).")
        .Range(0.0f, 65000.0f);

constinit CVar<bool> TemporalVar =
    cvar::Var("render.ray_traced_gi.temporal", Defaults.temporal)
        .Help("Reuse the rays of the previous frame (UE r.Lumen.ReSTIRGather.TemporalResampling).");

constinit CVar<int32> TemporalHistoryVar =
    cvar::Var("render.ray_traced_gi.temporal_history", static_cast<int32>(Defaults.temporalHistory))
        .Help("Rays a reused sample can stand for. Larger values are smoother and follow lighting "
              "changes more slowly.")
        .Range(1, 1000);

constinit CVar<float> TemporalDepthThresholdVar =
    cvar::Var("render.ray_traced_gi.temporal_depth_threshold", Defaults.temporalDepthThreshold)
        .Help("Relative depth difference that rejects a sample of the previous frame (UE "
              "r.Lumen.ReSTIRGather.TemporalResampling.DistanceThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<int32> SpatialPassesVar =
    cvar::Var("render.ray_traced_gi.spatial_passes", static_cast<int32>(Defaults.spatialPasses))
        .Help("Passes that reuse the rays of nearby pixels. 0 turns the reuse off (UE "
              "r.Lumen.ReSTIRGather.SpatialResampling.NumPasses).")
        .Range(0, 4);

constinit CVar<int32> SpatialSamplesVar =
    cvar::Var("render.ray_traced_gi.spatial_samples", static_cast<int32>(Defaults.spatialSamples))
        .Help("Nearby pixels read by each pass (UE "
              "r.Lumen.ReSTIRGather.SpatialResampling.NumSamples).")
        .Range(1, 16);

constinit CVar<float> SpatialRadiusVar =
    cvar::Var("render.ray_traced_gi.spatial_radius", Defaults.spatialRadius)
        .Help("Radius of the reuse as a fraction of the view width (UE "
              "r.Lumen.ReSTIRGather.SpatialResampling.KernelRadius).")
        .Range(0.0f, 1.0f);

constinit CVar<float> SpatialNormalAngleVar =
    cvar::Var("render.ray_traced_gi.spatial_normal_angle", Defaults.spatialNormalAngle)
        .Help("Nearby pixels whose normals differ by more than this angle, in degrees, are skipped "
              "(UE "
              "r.Lumen.ReSTIRGather.SpatialResampling.ResamplingAngleThreshold).")
        .Range(0.0f, 90.0f);

constinit CVar<float> SpatialDepthThresholdVar =
    cvar::Var("render.ray_traced_gi.spatial_depth_threshold", Defaults.spatialDepthThreshold)
        .Help("Nearby pixels farther from the surface plane than this fraction of the depth are "
              "skipped (UE r.Lumen.ReSTIRGather.SpatialResampling.ResamplingDepthErrorThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> VisibilityVar =
    cvar::Var("render.ray_traced_gi.visibility", Defaults.visibility)
        .Help("Trace one ray to the chosen sample and drop it when something is in the way. "
              "Corners get "
              "too bright when it is off.");

constinit CVar<bool> FilterVar =
    cvar::Var("render.ray_traced_gi.filter", Defaults.filter)
        .Help("Blend each pixel with nearby pixels after the temporal accumulation (UE "
              "r.Lumen.ReSTIRGather.SpatialFilter).");

constinit CVar<float> FilterRadiusVar =
    cvar::Var("render.ray_traced_gi.filter_radius", Defaults.filterRadius)
        .Help("Radius of the filter as a fraction of the view width (UE "
              "r.Lumen.ReSTIRGather.SpatialFilter.KernelRadius).")
        .Range(0.0f, 0.1f);

constinit CVar<int32> FilterSamplesVar =
    cvar::Var("render.ray_traced_gi.filter_samples", static_cast<int32>(Defaults.filterSamples))
        .Help(
            "Nearby pixels read by the filter (UE r.Lumen.ReSTIRGather.SpatialFilter.NumSamples).")
        .Range(1, 64);

} // namespace ray_traced_gi_cvars_detail

Result<void> RegisterRayTracedGiCVars(config::ConfigContext& context) noexcept {
    namespace cvars = ray_traced_gi_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::DownsampleVar, cvars::MaxBouncesVar, cvars::MaxRayIntensityVar,
        cvars::TemporalVar, cvars::TemporalHistoryVar, cvars::TemporalDepthThresholdVar,
        cvars::SpatialPassesVar, cvars::SpatialSamplesVar, cvars::SpatialRadiusVar,
        cvars::SpatialNormalAngleVar, cvars::SpatialDepthThresholdVar, cvars::VisibilityVar,
        cvars::FilterVar, cvars::FilterRadiusVar, cvars::FilterSamplesVar);
}

RayTracedGiSettings RayTracedGiSettingsFromCVars() noexcept {
    namespace cvars = ray_traced_gi_cvars_detail;
    RayTracedGiSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.downsample = static_cast<uint32>(cvars::DownsampleVar.Get());
    settings.maxBounces = cvars::MaxBouncesVar.Get();
    settings.maxRayIntensity = cvars::MaxRayIntensityVar.Get();
    settings.temporal = cvars::TemporalVar.Get();
    settings.temporalHistory = static_cast<uint32>(cvars::TemporalHistoryVar.Get());
    settings.temporalDepthThreshold = cvars::TemporalDepthThresholdVar.Get();
    settings.spatialPasses = static_cast<uint32>(cvars::SpatialPassesVar.Get());
    settings.spatialSamples = static_cast<uint32>(cvars::SpatialSamplesVar.Get());
    settings.spatialRadius = cvars::SpatialRadiusVar.Get();
    settings.spatialNormalAngle = cvars::SpatialNormalAngleVar.Get();
    settings.spatialDepthThreshold = cvars::SpatialDepthThresholdVar.Get();
    settings.visibility = cvars::VisibilityVar.Get();
    settings.filter = cvars::FilterVar.Get();
    settings.filterRadius = cvars::FilterRadiusVar.Get();
    settings.filterSamples = static_cast<uint32>(cvars::FilterSamplesVar.Get());
    return settings;
}

} // namespace rocks::render
