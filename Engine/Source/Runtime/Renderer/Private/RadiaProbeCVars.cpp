#include "RadiaProbeCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaProbeSettings.h>

// 화면 probe 설정이다(Docs/Design/Renderer 37.5m절 7 — UE r.Lumen.ScreenProbeGather.*). 범위 밖
// 대입은 거부한다.
namespace rocks::render {

namespace radia_probe_cvars_detail {

constexpr RadiaProbeSettings Defaults;

constinit CVar<int32> DownsampleVar =
    cvar::Var("render.radia.probe.downsample", static_cast<int32>(Defaults.downsample))
        .Help("Pixels along each side of the screen tile one probe stands for (UE "
              "r.Lumen.ScreenProbeGather.DownsampleFactor).")
        .Range(4, 64);

constinit CVar<int32> TraceResolutionVar =
    cvar::Var("render.radia.probe.trace_resolution", static_cast<int32>(Defaults.traceResolution))
        .Help("Rays of one probe along each axis of its sphere, rounded up to a power of two "
              "(UE r.Lumen.ScreenProbeGather.TracingOctahedronResolution).")
        .Range(4, 16);

constinit CVar<bool> AdaptiveVar =
    cvar::Var("render.radia.probe.adaptive", Defaults.adaptive)
        .Help("Place more probes on surfaces the probes around them cannot represent (UE "
              "r.Lumen.ScreenProbeGather.AdaptiveProbeAllocationFraction above 0).");

constinit CVar<float> AdaptiveFractionVar =
    cvar::Var("render.radia.probe.adaptive_fraction", Defaults.adaptiveFraction)
        .Help("Most of these additional probes, as a fraction of the probes of the screen "
              "tiles (UE r.Lumen.ScreenProbeGather.AdaptiveProbeAllocationFraction).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> ImportanceSamplingVar =
    cvar::Var("render.radia.probe.importance_sampling", Defaults.importanceSampling)
        .Help("Aim the rays where the surface and the last frame expect the most light (UE "
              "r.Lumen.ScreenProbeGather.ImportanceSample).");

constinit CVar<float> MinTracePdfVar =
    cvar::Var("render.radia.probe.min_trace_pdf", Defaults.minTracePdf)
        .Help("Directions less likely than this, where 1 is the average, are not traced and "
              "make others finer (UE r.Lumen.ScreenProbeGather.ImportanceSample.MinPDFToTrace).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> ScreenTracesVar =
    cvar::Var("render.radia.probe.screen_traces", Defaults.screenTraces)
        .Help("Trace the rays against the depth of the screen before the distance fields (UE "
              "r.Lumen.ScreenProbeGather.ScreenTraces).");

constinit CVar<int32> ScreenIterationsVar =
    cvar::Var("render.radia.probe.screen_iterations", static_cast<int32>(Defaults.screenIterations))
        .Help("Most steps one ray takes on the screen (UE "
              "r.Lumen.ScreenProbeGather.ScreenTraces.HZBTraversal.MaxIterations).")
        .Range(1, 1000);

constinit CVar<float> ScreenThicknessVar =
    cvar::Var("render.radia.probe.screen_thickness", Defaults.screenThickness)
        .Help("Thickness of what the screen shows, as a fraction of its depth (UE "
              "r.Lumen.ScreenProbeGather.ScreenTraces.HZBTraversal.RelativeDepthThickness).")
        .Range(0.0f, 1.0f);

constinit CVar<float> HistoryDepthThicknessVar =
    cvar::Var("render.radia.probe.history_depth_thickness", Defaults.historyDepthThickness)
        .Help("Largest depth difference, as a fraction of the depth, at which a ray may read "
              "the color of the last frame (UE "
              "r.Lumen.ScreenProbeGather.ScreenTraces.HZBTraversal."
              "HistoryDepthTestRelativeThickness).")
        .Range(0.0f, 1.0f);

constinit CVar<float> MeshTraceDistanceVar =
    cvar::Var("render.radia.probe.mesh_trace_distance", Defaults.meshTraceDistance)
        .Help("Distance, in centimeters, a ray traces the distance field of each mesh before "
              "it uses the global distance field. 0 uses only the global one (UE "
              "r.Lumen.ScreenProbeGather.TraceMeshSDFs and "
              "r.Lumen.TraceMeshSDFs.TraceDistance).")
        .Range(0.0f, 100000.0f);

constinit CVar<float> MaxRayIntensityVar =
    cvar::Var("render.radia.probe.max_ray_intensity", Defaults.maxRayIntensity)
        .Help("Brightest value, after the exposure of the view, one ray can bring. Lower "
              "values lose light and remove fireflies (UE "
              "r.Lumen.ScreenProbeGather.MaxRayIntensity).")
        .Range(0.0f, 1.0e6f);

constinit CVar<bool> SpatialFilterVar =
    cvar::Var("render.radia.probe.spatial_filter", Defaults.spatialFilter)
        .Help("Blend the rays of neighboring probes (UE "
              "r.Lumen.ScreenProbeGather.SpatialFilterProbes).");

constinit CVar<int32> SpatialFilterPassesVar =
    cvar::Var("render.radia.probe.spatial_filter.passes",
              static_cast<int32>(Defaults.spatialFilterPasses))
        .Help("Times the rays of neighboring probes are blended (UE "
              "r.Lumen.ScreenProbeGather.SpatialFilterNumPasses).")
        .Range(1, 10);

constinit CVar<float> SpatialFilterMaxHitAngleVar =
    cvar::Var("render.radia.probe.spatial_filter.max_hit_angle", Defaults.spatialFilterMaxHitAngle)
        .Help("Largest angle, in degrees, between a ray and the hit of the same ray of a "
              "neighbor that is still blended (UE "
              "r.Lumen.ScreenProbeGather.SpatialFilterMaxRadianceHitAngle).")
        .Range(0.0f, 180.0f);

constinit CVar<float> SpatialFilterPositionScaleVar =
    cvar::Var("render.radia.probe.spatial_filter.position_scale",
              Defaults.spatialFilterPositionScale)
        .Help("How strictly probes off the plane of a probe are left out of its blend (UE "
              "r.Lumen.ScreenProbeGather.SpatialFilterPositionWeightScale).")
        .Range(0.0f, 1.0e6f);

constinit CVar<bool> TemporalVar = cvar::Var("render.radia.probe.temporal", Defaults.temporal)
                                       .Help("Blend the indirect lighting with the last frames (UE "
                                             "r.Lumen.ScreenProbeGather.Temporal).");

constinit CVar<int32> TemporalMaxFramesVar =
    cvar::Var("render.radia.probe.temporal.max_frames",
              static_cast<int32>(Defaults.temporalMaxFrames))
        .Help("Frames the indirect lighting accumulates (UE "
              "r.Lumen.ScreenProbeGather.Temporal.MaxFramesAccumulated).")
        .Range(1, 63);

constinit CVar<float> TemporalDistanceThresholdVar =
    cvar::Var("render.radia.probe.temporal.distance_threshold", Defaults.temporalDistanceThreshold)
        .Help("Largest depth difference, as a fraction of the depth, at which a pixel keeps "
              "its history (UE r.Lumen.ScreenProbeGather.Temporal.DistanceThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<float> TemporalFastUpdateVar =
    cvar::Var("render.radia.probe.temporal.fast_update", Defaults.temporalFastUpdate)
        .Help("Largest fraction of the history dropped where the light comes from moving "
              "surfaces (UE r.Lumen.ScreenProbeGather.Temporal.MaxFastUpdateModeAmount).")
        .Range(0.0f, 1.0f);

constinit CVar<float> TemporalMovingFractionVar =
    cvar::Var("render.radia.probe.temporal.moving_fraction", Defaults.temporalMovingFraction)
        .Help("Fraction of the light that has to come from moving surfaces before the history "
              "is dropped faster (UE "
              "r.Lumen.ScreenProbeGather.Temporal.FractionOfLightingMovingForFastUpdateMode).")
        .Range(0.001f, 1.0f);

constinit CVar<int32> FixedJitterVar =
    cvar::Var("render.radia.probe.fixed_jitter", Defaults.fixedJitter)
        .Help("Use only this index of the probe jitter pattern, for debugging. -1 uses every "
              "index (UE r.Lumen.ScreenProbeGather.FixedJitterIndex).")
        .Range(-1, 7);

} // namespace radia_probe_cvars_detail

Result<void> RegisterRadiaProbeCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_probe_cvars_detail;
    return context.Register(
        cvars::DownsampleVar, cvars::TraceResolutionVar, cvars::AdaptiveVar,
        cvars::AdaptiveFractionVar, cvars::ImportanceSamplingVar, cvars::MinTracePdfVar,
        cvars::ScreenTracesVar, cvars::ScreenIterationsVar, cvars::ScreenThicknessVar,
        cvars::HistoryDepthThicknessVar, cvars::MeshTraceDistanceVar, cvars::MaxRayIntensityVar,
        cvars::SpatialFilterVar, cvars::SpatialFilterPassesVar, cvars::SpatialFilterMaxHitAngleVar,
        cvars::SpatialFilterPositionScaleVar, cvars::TemporalVar, cvars::TemporalMaxFramesVar,
        cvars::TemporalDistanceThresholdVar, cvars::TemporalFastUpdateVar,
        cvars::TemporalMovingFractionVar, cvars::FixedJitterVar);
}

RadiaProbeSettings RadiaProbeSettingsFromCVars() noexcept {
    namespace cvars = radia_probe_cvars_detail;
    RadiaProbeSettings settings;
    settings.downsample = static_cast<uint32>(cvars::DownsampleVar.Get());
    settings.traceResolution = static_cast<uint32>(cvars::TraceResolutionVar.Get());
    settings.adaptive = cvars::AdaptiveVar.Get();
    settings.adaptiveFraction = cvars::AdaptiveFractionVar.Get();
    settings.importanceSampling = cvars::ImportanceSamplingVar.Get();
    settings.minTracePdf = cvars::MinTracePdfVar.Get();
    settings.screenTraces = cvars::ScreenTracesVar.Get();
    settings.screenIterations = static_cast<uint32>(cvars::ScreenIterationsVar.Get());
    settings.screenThickness = cvars::ScreenThicknessVar.Get();
    settings.historyDepthThickness = cvars::HistoryDepthThicknessVar.Get();
    settings.meshTraceDistance = cvars::MeshTraceDistanceVar.Get();
    settings.maxRayIntensity = cvars::MaxRayIntensityVar.Get();
    settings.spatialFilter = cvars::SpatialFilterVar.Get();
    settings.spatialFilterPasses = static_cast<uint32>(cvars::SpatialFilterPassesVar.Get());
    settings.spatialFilterMaxHitAngle = cvars::SpatialFilterMaxHitAngleVar.Get();
    settings.spatialFilterPositionScale = cvars::SpatialFilterPositionScaleVar.Get();
    settings.temporal = cvars::TemporalVar.Get();
    settings.temporalMaxFrames = static_cast<uint32>(cvars::TemporalMaxFramesVar.Get());
    settings.temporalDistanceThreshold = cvars::TemporalDistanceThresholdVar.Get();
    settings.temporalFastUpdate = cvars::TemporalFastUpdateVar.Get();
    settings.temporalMovingFraction = cvars::TemporalMovingFractionVar.Get();
    settings.fixedJitter = cvars::FixedJitterVar.Get();
    return settings;
}

} // namespace rocks::render
