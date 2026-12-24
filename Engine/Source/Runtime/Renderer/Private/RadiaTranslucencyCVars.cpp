#include "RadiaTranslucencyCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaTranslucencySettings.h>

// 간접광 볼륨의 설정이다(Docs/Design/Renderer 37.5p절 6 — UE r.Lumen.TranslucencyVolume.*). 범위 밖
// 대입은 거부한다.
namespace rocks::render {

namespace radia_translucency_cvars_detail {

constexpr RadiaTranslucencySettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.translucency.enabled", Defaults.enabled)
        .Help("Light translucency and volumetric fog with an indirect lighting volume "
              "in Radia views. Off lights them with the unoccluded sky (UE "
              "r.Lumen.TranslucencyVolume.Enable).");

constinit CVar<bool> ReflectionsVar =
    cvar::Var("render.radia.translucency.reflections", Defaults.reflections)
        .Help("Reflect the world space probes of the volume in translucent surfaces. "
              "Off uses the reflection captures and the sky.");

constinit CVar<int32> GridPixelSizeVar =
    cvar::Var("render.radia.translucency.grid_pixel_size",
              static_cast<int32>(Defaults.gridPixelSize))
        .Help("Pixels along each side of one cell, rounded up to a power of two (UE "
              "r.Lumen.TranslucencyVolume.GridPixelSize).")
        .Range(8, 256);

constinit CVar<float> EndDistanceVar =
    cvar::Var("render.radia.translucency.end_distance", Defaults.endDistance)
        .Help("View depth where the volume ends, in centimeters. It grows with the "
              "trace distance of the view (UE "
              "r.Lumen.TranslucencyVolume.EndDistanceFromCamera).")
        .Range(1.0f, 100000.0f);

constinit CVar<bool> TraceVar =
    cvar::Var("render.radia.translucency.trace", Defaults.trace)
        .Help("Trace the global distance field from each cell up to where the world space probes "
              "take over. Off reads the probes, or the sky, right away (UE "
              "r.Lumen.TranslucencyVolume.TraceFromVolume).");

constinit CVar<int32> RaysVar =
    cvar::Var("render.radia.translucency.rays", static_cast<int32>(Defaults.rays))
        .Help("Rays along each side of the sphere of directions of one cell (UE "
              "r.Lumen.TranslucencyVolume.TracingOctahedronResolution).")
        .Range(1, 8);

constinit CVar<int32> RayDirectionsVar =
    cvar::Var("render.radia.translucency.ray_directions",
              static_cast<int32>(Defaults.rayDirections))
        .Help("Frames after which the ray directions repeat (UE "
              "r.Lumen.TranslucencyVolume.Temporal.MaxRayDirections).")
        .Range(1, 64);

constinit CVar<float> MaxRayIntensityVar =
    cvar::Var("render.radia.translucency.max_ray_intensity", Defaults.maxRayIntensity)
        .Help("Brightest value one ray may return, after exposure (UE "
              "r.Lumen.TranslucencyVolume.MaxRayIntensity).")
        .Range(0.0f, 65504.0f);

constinit CVar<float> DepthOffsetVar =
    cvar::Var("render.radia.translucency.depth_offset", Defaults.depthOffset)
        .Help("Slices in front of the scene depth to which samples behind it are moved. "
              "Negative values do not move them (UE "
              "r.Lumen.TranslucencyVolume.GridCenterOffsetFromDepthBuffer).")
        .Range(-1.0f, 16.0f);

constinit CVar<float> DepthOffsetThresholdVar =
    cvar::Var("render.radia.translucency.depth_offset_threshold", Defaults.depthOffsetThreshold)
        .Help("Most slices a sample may be moved (UE "
              "r.Lumen.TranslucencyVolume.OffsetThresholdToAcceptDepthBufferOffset).")
        .Range(0.0f, 16.0f);

constinit CVar<bool> SpatialFilterVar =
    cvar::Var("render.radia.translucency.spatial_filter", Defaults.spatialFilter)
        .Help("Blur the volume with its neighboring cells (UE "
              "r.Lumen.TranslucencyVolume.SpatialFilter).");

constinit CVar<int32> SpatialFilterSamplesVar =
    cvar::Var("render.radia.translucency.spatial_filter.samples",
              static_cast<int32>(Defaults.spatialFilterSamples))
        .Help("Neighbors read on each side along every axis (UE "
              "r.Lumen.TranslucencyVolume.SpatialFilter.SampleCount).")
        .Range(1, 16);

constinit CVar<float> SpatialFilterDeviationVar =
    cvar::Var("render.radia.translucency.spatial_filter.deviation", Defaults.spatialFilterDeviation)
        .Help("Standard deviation of that blur, in cells (UE "
              "r.Lumen.TranslucencyVolume.SpatialFilter.StandardDeviation).")
        .Range(0.01f, 64.0f);

constinit CVar<bool> TemporalVar =
    cvar::Var("render.radia.translucency.temporal", Defaults.temporal)
        .Help("Accumulate the volume over frames (UE "
              "r.Lumen.TranslucencyVolume.TemporalReprojection).");

constinit CVar<bool> JitterVar =
    cvar::Var("render.radia.translucency.temporal.jitter", Defaults.jitter)
        .Help("Move the traced place inside each cell every frame (UE "
              "r.Lumen.TranslucencyVolume.Temporal.Jitter).");

constinit CVar<float> HistoryWeightVar =
    cvar::Var("render.radia.translucency.temporal.history_weight", Defaults.historyWeight)
        .Help("Weight of the previous frame. Larger values are smoother and slower (UE "
              "r.Lumen.TranslucencyVolume.Temporal.HistoryWeight).")
        .Range(0.0f, 0.99f);

constinit CVar<bool> WorldProbeVar =
    cvar::Var("render.radia.translucency.world_probe", Defaults.worldProbe)
        .Help("Read distant light from world space probes placed around the volume. Off "
              "traces every ray to its end (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache).");

constinit CVar<float> ProbeClipmapExtentVar =
    cvar::Var("render.radia.translucency.world_probe.clipmap_extent", Defaults.probeClipmapExtent)
        .Help("Half size of the finest clipmap of those probes, in centimeters (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.ClipmapWorldExtent).")
        .Range(1.0f, 100000.0f);

constinit CVar<float> ProbeClipmapScaleVar =
    cvar::Var("render.radia.translucency.world_probe.clipmap_scale", Defaults.probeClipmapScale)
        .Help("How much larger each next clipmap is (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.ClipmapDistributionBase).")
        .Range(1.0f, 8.0f);

constinit CVar<int32> ProbeGridResolutionVar =
    cvar::Var("render.radia.translucency.world_probe.grid_resolution",
              static_cast<int32>(Defaults.probeGridResolution))
        .Help("Probes along each side of a clipmap (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.GridResolution).")
        .Range(8, 64);

constinit CVar<int32> ProbeResolutionVar =
    cvar::Var("render.radia.translucency.world_probe.probe_resolution",
              static_cast<int32>(Defaults.probeResolution))
        .Help("Rays along each side of one probe, rounded up to a power of two (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.ProbeResolution).")
        .Range(8, 64);

constinit CVar<int32> ProbeAtlasResolutionVar =
    cvar::Var("render.radia.translucency.world_probe.atlas_resolution",
              static_cast<int32>(Defaults.probeAtlasResolution))
        .Help("Probes along each side of the atlas, rounded up to a power of two (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.ProbeAtlasResolutionInProbes).")
        .Range(16, 256);

constinit CVar<int32> ProbeTraceBudgetVar =
    cvar::Var("render.radia.translucency.world_probe.trace_budget",
              static_cast<int32>(Defaults.probeTraceBudget))
        .Help("Probes traced in one frame (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.NumProbesToTraceBudget).")
        .Range(1, 65536);

constinit CVar<float> ProbeReprojectionRadiusVar =
    cvar::Var("render.radia.translucency.world_probe.reprojection_radius",
              Defaults.probeReprojectionRadius)
        .Help("Radius of the sphere that distant light is assumed to lie on, in "
              "diagonals of a probe cell (UE "
              "r.Lumen.TranslucencyVolume.RadianceCache.ReprojectionRadiusScale).")
        .Range(1.0f, 1000.0f);

} // namespace radia_translucency_cvars_detail

Result<void> RegisterRadiaTranslucencyCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_translucency_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::ReflectionsVar, cvars::GridPixelSizeVar, cvars::EndDistanceVar,
        cvars::TraceVar, cvars::RaysVar, cvars::RayDirectionsVar, cvars::MaxRayIntensityVar,
        cvars::DepthOffsetVar, cvars::DepthOffsetThresholdVar, cvars::SpatialFilterVar,
        cvars::SpatialFilterSamplesVar, cvars::SpatialFilterDeviationVar, cvars::TemporalVar,
        cvars::JitterVar, cvars::HistoryWeightVar, cvars::WorldProbeVar,
        cvars::ProbeClipmapExtentVar, cvars::ProbeClipmapScaleVar, cvars::ProbeGridResolutionVar,
        cvars::ProbeResolutionVar, cvars::ProbeAtlasResolutionVar, cvars::ProbeTraceBudgetVar,
        cvars::ProbeReprojectionRadiusVar);
}

RadiaTranslucencySettings RadiaTranslucencySettingsFromCVars() noexcept {
    namespace cvars = radia_translucency_cvars_detail;
    RadiaTranslucencySettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.reflections = cvars::ReflectionsVar.Get();
    settings.gridPixelSize = static_cast<uint32>(cvars::GridPixelSizeVar.Get());
    settings.endDistance = cvars::EndDistanceVar.Get();
    settings.trace = cvars::TraceVar.Get();
    settings.rays = static_cast<uint32>(cvars::RaysVar.Get());
    settings.rayDirections = static_cast<uint32>(cvars::RayDirectionsVar.Get());
    settings.maxRayIntensity = cvars::MaxRayIntensityVar.Get();
    settings.depthOffset = cvars::DepthOffsetVar.Get();
    settings.depthOffsetThreshold = cvars::DepthOffsetThresholdVar.Get();
    settings.spatialFilter = cvars::SpatialFilterVar.Get();
    settings.spatialFilterSamples = static_cast<uint32>(cvars::SpatialFilterSamplesVar.Get());
    settings.spatialFilterDeviation = cvars::SpatialFilterDeviationVar.Get();
    settings.temporal = cvars::TemporalVar.Get();
    settings.jitter = cvars::JitterVar.Get();
    settings.historyWeight = cvars::HistoryWeightVar.Get();
    settings.worldProbe = cvars::WorldProbeVar.Get();
    settings.probeClipmapExtent = cvars::ProbeClipmapExtentVar.Get();
    settings.probeClipmapScale = cvars::ProbeClipmapScaleVar.Get();
    settings.probeGridResolution = static_cast<uint32>(cvars::ProbeGridResolutionVar.Get());
    settings.probeResolution = static_cast<uint32>(cvars::ProbeResolutionVar.Get());
    settings.probeAtlasResolution = static_cast<uint32>(cvars::ProbeAtlasResolutionVar.Get());
    settings.probeTraceBudget = static_cast<uint32>(cvars::ProbeTraceBudgetVar.Get());
    settings.probeReprojectionRadius = cvars::ProbeReprojectionRadiusVar.Get();
    return settings;
}

} // namespace rocks::render
