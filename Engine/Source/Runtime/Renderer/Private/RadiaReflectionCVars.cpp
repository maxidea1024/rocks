#include "RadiaReflectionCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaReflectionSettings.h>

// 추적하는 반사의 설정이다(Docs/Design/Renderer 37.5o절 7 — UE r.Lumen.Reflections.*). 범위 밖
// 대입은 거부한다.
namespace rocks::render {

namespace radia_reflection_cvars_detail {

constexpr RadiaReflectionSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.reflection.enabled", Defaults.enabled)
        .Help("Trace reflections for views that use the Radia reflection method. Off draws "
              "them with screen space reflections (UE r.Lumen.Reflections.Allow).");

constinit CVar<int32> DownsampleVar =
    cvar::Var("render.radia.reflection.downsample", static_cast<int32>(Defaults.downsample))
        .Help("Pixels along each side one ray stands for (UE "
              "r.Lumen.Reflections.DownsampleFactor).")
        .Range(1, 2);

constinit CVar<float> MaxRoughnessVar =
    cvar::Var("render.radia.reflection.max_roughness", Defaults.maxRoughness)
        .Help("Rougher surfaces read the screen probes instead of tracing. -1 uses the value "
              "of the view (UE r.Lumen.Reflections.MaxRoughnessToTrace).")
        .Range(-1.0f, 1.0f);

constinit CVar<int32> MaxBouncesVar =
    cvar::Var("render.radia.reflection.max_bounces", static_cast<int32>(Defaults.maxBounces))
        .Help("How many times a reflection ray may bounce: 1 = no reflections inside "
              "reflections, 0 = the value of the view. More than 1 needs hardware ray tracing "
              "that lights its hits (UE r.Lumen.Reflections.MaxBounces).")
        .Range(0, 64);

constinit CVar<float> FoliageMaxRoughnessVar =
    cvar::Var("render.radia.reflection.foliage_max_roughness", Defaults.foliageMaxRoughness)
        .Help("The same limit for foliage and subsurface materials, where the lower of the "
              "two is used (UE r.Lumen.Reflections.MaxRoughnessToTraceForFoliage).")
        .Range(0.0f, 1.0f);

constinit CVar<float> RoughnessFadeVar =
    cvar::Var("render.radia.reflection.roughness_fade", Defaults.roughnessFade)
        .Help("Width of the roughness range below the limit in which traced and probe "
              "reflections are mixed (UE r.Lumen.Reflections.RoughnessFadeLength).")
        .Range(0.001f, 1.0f);

constinit CVar<float> SamplingBiasVar =
    cvar::Var("render.radia.reflection.sampling_bias", Defaults.samplingBias)
        .Help("Fraction of the tail of the GGX lobe that is not sampled. Larger values are "
              "less noisy and sharper (UE r.Lumen.Reflections.GGXSamplingBias).")
        .Range(0.0f, 1.0f);

constinit CVar<float> MaxRayIntensityVar =
    cvar::Var("render.radia.reflection.max_ray_intensity", Defaults.maxRayIntensity)
        .Help("Brightest value one ray may return, after exposure (UE "
              "r.Lumen.Reflections.MaxRayIntensity).")
        .Range(0.0f, 65504.0f);

constinit CVar<bool> ScreenTracesVar =
    cvar::Var("render.radia.reflection.screen_traces", Defaults.screenTraces)
        .Help("Trace the depth of the screen before the distance fields (UE "
              "r.Lumen.Reflections.ScreenTraces).");

constinit CVar<int32> ScreenIterationsVar =
    cvar::Var("render.radia.reflection.screen_traces.iterations",
              static_cast<int32>(Defaults.screenIterations))
        .Help("Steps through the depth pyramid for each ray (UE "
              "r.Lumen.Reflections.HierarchicalScreenTraces.MaxIterations).")
        .Range(1, 256);

constinit CVar<float> ScreenThicknessVar =
    cvar::Var("render.radia.reflection.screen_traces.thickness", Defaults.screenThickness)
        .Help("Thickness of the surfaces on the screen, as a fraction of their depth (UE "
              "r.Lumen.Reflections.HierarchicalScreenTraces.RelativeDepthThickness).")
        .Range(0.0f, 1.0f);

constinit CVar<float> HistoryThicknessVar =
    cvar::Var("render.radia.reflection.screen_traces.history_thickness",
              Defaults.historyDepthThickness)
        .Help("How far the depth of the previous frame may differ from the hit, as a fraction "
              "of the depth (UE "
              "r.Lumen.Reflections.HierarchicalScreenTraces.HistoryDepthTestRelativeThickness).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> SceneColorAtHitVar =
    cvar::Var("render.radia.reflection.scene_color_at_hit", Defaults.sceneColorAtHit)
        .Help("Read the scene color of the previous frame where a distance field hit is "
              "visible on the screen (UE r.Lumen.Reflections.SampleSceneColorAtHit).");

constinit CVar<bool> DistantScreenTracesVar =
    cvar::Var("render.radia.reflection.distant_screen_traces", Defaults.distantScreenTraces)
        .Help("Trace the screen again beyond the distance fields (UE "
              "r.Lumen.Reflections.DistantScreenTraces).");

constinit CVar<float> DistantMaxDistanceVar =
    cvar::Var("render.radia.reflection.distant_screen_traces.max_distance",
              Defaults.distantMaxDistance)
        .Help("How far those traces go, in centimeters (UE "
              "r.Lumen.Reflections.DistantScreenTraces.MaxTraceDistance).")
        .Range(0.0f, 1.0e7f);

constinit CVar<bool> ReconstructionVar =
    cvar::Var("render.radia.reflection.reconstruction", Defaults.reconstruction)
        .Help("Reuse the rays of neighboring pixels (UE "
              "r.Lumen.Reflections.ScreenSpaceReconstruction).");

constinit CVar<int32> ReconstructionSamplesVar =
    cvar::Var("render.radia.reflection.reconstruction.samples",
              static_cast<int32>(Defaults.reconstructionSamples))
        .Help("Neighbors read for each pixel, scaled by the quality of the view (UE "
              "r.Lumen.Reflections.ScreenSpaceReconstruction.NumSamples).")
        .Range(1, 64);

constinit CVar<float> ReconstructionRadiusVar =
    cvar::Var("render.radia.reflection.reconstruction.radius", Defaults.reconstructionRadius)
        .Help("Farthest neighbor, in pixels (UE "
              "r.Lumen.Reflections.ScreenSpaceReconstruction.KernelRadius).")
        .Range(0.0f, 64.0f);

constinit CVar<bool> TemporalVar =
    cvar::Var("render.radia.reflection.temporal", Defaults.temporal)
        .Help("Accumulate the reflections over frames (UE r.Lumen.Reflections.Temporal).");

constinit CVar<int32> TemporalMaxFramesVar =
    cvar::Var("render.radia.reflection.temporal.max_frames",
              static_cast<int32>(Defaults.temporalMaxFrames))
        .Help("Most frames that are averaged. Fewer react faster and are noisier (UE "
              "r.Lumen.Reflections.Temporal.MaxFramesAccumulated).")
        .Range(1, 64);

constinit CVar<float> TemporalClampScaleVar =
    cvar::Var("render.radia.reflection.temporal.clamp_scale", Defaults.temporalClampScale)
        .Help("Standard deviations of the neighboring values the history may differ from "
              "their average (UE r.Lumen.Reflections.Temporal.NeighborhoodClampScale).")
        .Range(0.0f, 16.0f);

constinit CVar<float> TemporalDistanceThresholdVar =
    cvar::Var("render.radia.reflection.temporal.distance_threshold",
              Defaults.temporalDistanceThreshold)
        .Help("How far the depth of the history may differ, as a fraction of the depth (UE "
              "r.Lumen.Reflections.Temporal.DistanceThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> SpatialFilterVar =
    cvar::Var("render.radia.reflection.spatial_filter", Defaults.spatialFilter)
        .Help("Blur pixels that are still noisy with their neighbors (UE "
              "r.Lumen.Reflections.BilateralFilter).");

constinit CVar<float> SpatialFilterRadiusVar =
    cvar::Var("render.radia.reflection.spatial_filter.radius", Defaults.spatialFilterRadius)
        .Help("Farthest neighbor of that filter, in pixels (UE "
              "r.Lumen.Reflections.BilateralFilter.KernelRadius).")
        .Range(0.0f, 64.0f);

constinit CVar<int32> SpatialFilterSamplesVar =
    cvar::Var("render.radia.reflection.spatial_filter.samples",
              static_cast<int32>(Defaults.spatialFilterSamples))
        .Help("Neighbors read for each pixel, scaled by the quality of the view (UE "
              "r.Lumen.Reflections.BilateralFilter.NumSamples).")
        .Range(1, 64);

constinit CVar<bool> FeedbackVar =
    cvar::Var("render.radia.reflection.feedback", Defaults.feedback)
        .Help("Request finer surface cache pages for the surfaces seen in reflections (UE "
              "r.Lumen.Reflections.SurfaceCacheFeedback).");

constinit CVar<bool> FrontLayerVar =
    cvar::Var("render.radia.reflection.front_layer", Defaults.frontLayer)
        .Help("Trace reflections for the closest translucent surface of every view with Radia "
              "reflections, not only where the post process settings ask for it (UE "
              "r.Lumen.TranslucencyReflections.FrontLayer.Enable).");

constinit CVar<bool> FrontLayerAllowedVar =
    cvar::Var("render.radia.reflection.front_layer.allowed", Defaults.frontLayerAllowed)
        .Help("Allow those reflections. Off ignores the variable above and the post process "
              "settings (UE r.Lumen.TranslucencyReflections.FrontLayer.Allow).");

} // namespace radia_reflection_cvars_detail

Result<void> RegisterRadiaReflectionCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_reflection_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::DownsampleVar, cvars::MaxRoughnessVar, cvars::MaxBouncesVar,
        cvars::FoliageMaxRoughnessVar, cvars::RoughnessFadeVar, cvars::SamplingBiasVar,
        cvars::MaxRayIntensityVar, cvars::ScreenTracesVar, cvars::ScreenIterationsVar,
        cvars::ScreenThicknessVar, cvars::HistoryThicknessVar, cvars::SceneColorAtHitVar,
        cvars::DistantScreenTracesVar, cvars::DistantMaxDistanceVar, cvars::ReconstructionVar,
        cvars::ReconstructionSamplesVar, cvars::ReconstructionRadiusVar, cvars::TemporalVar,
        cvars::TemporalMaxFramesVar, cvars::TemporalClampScaleVar,
        cvars::TemporalDistanceThresholdVar, cvars::SpatialFilterVar, cvars::SpatialFilterRadiusVar,
        cvars::SpatialFilterSamplesVar, cvars::FeedbackVar, cvars::FrontLayerVar,
        cvars::FrontLayerAllowedVar);
}

RadiaReflectionSettings RadiaReflectionSettingsFromCVars() noexcept {
    namespace cvars = radia_reflection_cvars_detail;
    RadiaReflectionSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.downsample = static_cast<uint32>(cvars::DownsampleVar.Get());
    settings.maxRoughness = cvars::MaxRoughnessVar.Get();
    settings.maxBounces = static_cast<uint32>(cvars::MaxBouncesVar.Get());
    settings.foliageMaxRoughness = cvars::FoliageMaxRoughnessVar.Get();
    settings.roughnessFade = cvars::RoughnessFadeVar.Get();
    settings.samplingBias = cvars::SamplingBiasVar.Get();
    settings.maxRayIntensity = cvars::MaxRayIntensityVar.Get();
    settings.screenTraces = cvars::ScreenTracesVar.Get();
    settings.screenIterations = static_cast<uint32>(cvars::ScreenIterationsVar.Get());
    settings.screenThickness = cvars::ScreenThicknessVar.Get();
    settings.historyDepthThickness = cvars::HistoryThicknessVar.Get();
    settings.sceneColorAtHit = cvars::SceneColorAtHitVar.Get();
    settings.distantScreenTraces = cvars::DistantScreenTracesVar.Get();
    settings.distantMaxDistance = cvars::DistantMaxDistanceVar.Get();
    settings.reconstruction = cvars::ReconstructionVar.Get();
    settings.reconstructionSamples = static_cast<uint32>(cvars::ReconstructionSamplesVar.Get());
    settings.reconstructionRadius = cvars::ReconstructionRadiusVar.Get();
    settings.temporal = cvars::TemporalVar.Get();
    settings.temporalMaxFrames = static_cast<uint32>(cvars::TemporalMaxFramesVar.Get());
    settings.temporalClampScale = cvars::TemporalClampScaleVar.Get();
    settings.temporalDistanceThreshold = cvars::TemporalDistanceThresholdVar.Get();
    settings.spatialFilter = cvars::SpatialFilterVar.Get();
    settings.spatialFilterRadius = cvars::SpatialFilterRadiusVar.Get();
    settings.spatialFilterSamples = static_cast<uint32>(cvars::SpatialFilterSamplesVar.Get());
    settings.feedback = cvars::FeedbackVar.Get();
    settings.frontLayer = cvars::FrontLayerVar.Get();
    settings.frontLayerAllowed = cvars::FrontLayerAllowedVar.Get();
    return settings;
}

} // namespace rocks::render
