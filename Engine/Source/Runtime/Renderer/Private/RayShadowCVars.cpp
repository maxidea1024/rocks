#include "RayShadowCVars.h"

#include <Config/CVar.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RayShadowSettings.h>
#include <Renderer/RendererSettings.h>

// 광선 추적 그림자의 설정이다(Docs/Design/RayScene 7장 — UE r.RayTracing.Shadows.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace ray_shadow_cvars_detail {

constexpr RayShadowSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.ray_shadows.enabled", Defaults.enabled)
        .Help("Trace the shadows of lights that follow the project setting with the ray scene "
              "instead of reading shadow maps (UE r.RayTracing.Shadows).");

constinit CVar<bool> DirectionalVar =
    cvar::Var("render.ray_shadows.directional", Defaults.directional)
        .Help("Allow ray traced shadows for directional lights (UE "
              "r.RayTracing.Shadows.Lights.Directional).");

constinit CVar<bool> PointVar =
    cvar::Var("render.ray_shadows.point", Defaults.point)
        .Help("Allow ray traced shadows for point lights (UE r.RayTracing.Shadows.Lights.Point).");

constinit CVar<bool> SpotVar =
    cvar::Var("render.ray_shadows.spot", Defaults.spot)
        .Help("Allow ray traced shadows for spot lights (UE r.RayTracing.Shadows.Lights.Spot).");

constinit CVar<bool> RectVar =
    cvar::Var("render.ray_shadows.rect", Defaults.rect)
        .Help("Allow ray traced shadows for rect lights (UE r.RayTracing.Shadows.Lights.Rect).");

constinit CVar<int32> MaxLightsVar =
    cvar::Var("render.ray_shadows.max_lights", static_cast<int32>(Defaults.maxLights))
        .Help("Lights of one view that trace their shadows. Directional lights come first, then "
              "the local lights that look largest. The others read shadow maps.")
        .Range(0, static_cast<int32>(RayShadowMaxLights));

constinit CVar<int32> SamplesVar =
    cvar::Var("render.ray_shadows.samples", Defaults.samples)
        .Help("Rays per pixel for every light. -1 uses the value of each light, 0 traces no rays "
              "and reads shadow maps (UE r.RayTracing.Shadows.SamplesPerPixel).")
        .Range(-1, static_cast<int32>(RenderLightMaxRayShadowSamples));

constinit CVar<float> NormalBiasVar =
    cvar::Var("render.ray_shadows.normal_bias", Defaults.normalBias)
        .Help("Distance in centimeters that lifts the start of a shadow ray off the surface (UE "
              "r.RayTracing.NormalBias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> SelfIntersectionDistanceVar =
    cvar::Var("render.ray_shadows.self_intersection_distance", Defaults.selfIntersectionDistance)
        .Help("Shadow rays pass through back faces up to this distance in centimeters. 0 traces "
              "one ray without that step (UE "
              "r.RayTracing.Shadows.AvoidSelfIntersectionTraceDistance).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> PolyteErrorScaleVar =
    cvar::Var("render.ray_shadows.polyte_error_scale", Defaults.polyteErrorScale)
        .Help("On surfaces drawn with Polyte, shadow rays pass through back faces up to this many "
              "times the error between the drawn clusters and the fallback mesh that the rays "
              "meet. 0 uses render.ray_shadows.self_intersection_distance alone.")
        .Range(0.0f, 100.0f);

constinit CVar<float> PolyteErrorMaxDistanceVar =
    cvar::Var("render.ray_shadows.polyte_error_max_distance", Defaults.polyteErrorMaxDistance)
        .Help("Longest distance in centimeters that render.ray_shadows.polyte_error_scale can "
              "give.")
        .Range(0.0f, 10000.0f);

constinit CVar<bool> TwoSidedVar = cvar::Var("render.ray_shadows.two_sided", Defaults.twoSided)
                                       .Help("Back faces block shadow rays too (UE "
                                             "r.RayTracing.Shadows.EnableTwoSidedGeometry).");

constinit CVar<bool> AcceptFirstHitVar =
    cvar::Var("render.ray_shadows.accept_first_hit", Defaults.acceptFirstHit)
        .Help("Stop a shadow ray at the first surface it meets instead of the closest one (UE "
              "r.RayTracing.Shadows.AcceptFirstHit).");

constinit CVar<float> SubsurfaceDistanceVar =
    cvar::Var("render.ray_shadows.subsurface_distance", Defaults.subsurfaceDistance)
        .Help("Length in centimeters of the ray that measures how thick subsurface and hair "
              "materials are toward a directional light.")
        .Range(0.0f, 1000000.0f);

constinit CVar<float> SubsurfaceFadeStartVar =
    cvar::Var("render.ray_shadows.subsurface_fade_start", Defaults.subsurfaceFadeStart)
        .Help("Camera distance in centimeters where the shadows of subsurface and hair materials "
              "start to turn into their transmission (UE "
              "r.RayTracing.Shadows.LODTransitionStart).")
        .Range(0.0f, 100000000.0f);

constinit CVar<float> SubsurfaceFadeEndVar =
    cvar::Var("render.ray_shadows.subsurface_fade_end", Defaults.subsurfaceFadeEnd)
        .Help("Camera distance in centimeters where that change ends. A value that is not beyond "
              "the start keeps the shadows (UE r.RayTracing.Shadows.LODTransitionEnd).")
        .Range(0.0f, 100000000.0f);

constinit CVar<bool> DenoiserEnabledVar =
    cvar::Var("render.ray_shadows.denoiser.enabled", Defaults.denoiser.enabled)
        .Help("Remove the noise of traced shadows of lights that have a size (UE "
              "r.Shadow.Denoiser).");

constinit CVar<int32> DenoiserReconstructionSamplesVar =
    cvar::Var("render.ray_shadows.denoiser.reconstruction_samples",
              static_cast<int32>(Defaults.denoiser.reconstructionSamples))
        .Help("Most neighbors that the first spatial pass gathers for a pixel (UE "
              "r.Shadow.Denoiser.ReconstructionSamples).")
        .Range(1, static_cast<int32>(RayShadowMaxFilterSamples));

constinit CVar<int32> DenoiserPrefilterPassesVar =
    cvar::Var("render.ray_shadows.denoiser.prefilter_passes",
              static_cast<int32>(Defaults.denoiser.prefilterPasses))
        .Help("Wide spatial passes before the frames are blended. Each one doubles the distance "
              "between its samples (UE r.Shadow.Denoiser.PreConvolution).")
        .Range(0, static_cast<int32>(RayShadowMaxPrefilterPasses));

constinit CVar<bool> DenoiserTemporalVar =
    cvar::Var("render.ray_shadows.denoiser.temporal", Defaults.denoiser.temporal)
        .Help("Blend the shadows of a view with those of its previous frames (UE "
              "r.Shadow.Denoiser.TemporalAccumulation).");

constinit CVar<int32> DenoiserHistorySamplesVar =
    cvar::Var("render.ray_shadows.denoiser.history_samples",
              static_cast<int32>(Defaults.denoiser.historySamples))
        .Help("Most neighbors gathered once more after the frames are blended. 1 skips that pass "
              "(UE r.Shadow.Denoiser.HistoryConvolutionSamples).")
        .Range(1, static_cast<int32>(RayShadowMaxFilterSamples));

constinit CVar<bool> DenoiserTransmissionVar =
    cvar::Var("render.ray_shadows.denoiser.transmission", Defaults.denoiser.transmission)
        .Help("Remove the noise of the light that passes through subsurface materials too (UE "
              "r.Shadow.Denoiser.Transmission).");

} // namespace ray_shadow_cvars_detail

Result<void> RegisterRayShadowCVars(config::ConfigContext& context) noexcept {
    namespace cvars = ray_shadow_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::DirectionalVar, cvars::PointVar, cvars::SpotVar, cvars::RectVar,
        cvars::MaxLightsVar, cvars::SamplesVar, cvars::NormalBiasVar,
        cvars::SelfIntersectionDistanceVar, cvars::PolyteErrorScaleVar,
        cvars::PolyteErrorMaxDistanceVar, cvars::TwoSidedVar, cvars::AcceptFirstHitVar,
        cvars::SubsurfaceDistanceVar, cvars::SubsurfaceFadeStartVar, cvars::SubsurfaceFadeEndVar,
        cvars::DenoiserEnabledVar, cvars::DenoiserReconstructionSamplesVar,
        cvars::DenoiserPrefilterPassesVar, cvars::DenoiserTemporalVar,
        cvars::DenoiserHistorySamplesVar, cvars::DenoiserTransmissionVar);
}

RayShadowSettings RayShadowSettingsFromCVars() noexcept {
    namespace cvars = ray_shadow_cvars_detail;
    RayShadowSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.directional = cvars::DirectionalVar.Get();
    settings.point = cvars::PointVar.Get();
    settings.spot = cvars::SpotVar.Get();
    settings.rect = cvars::RectVar.Get();
    settings.maxLights = static_cast<uint32>(cvars::MaxLightsVar.Get());
    settings.samples = cvars::SamplesVar.Get();
    settings.normalBias = cvars::NormalBiasVar.Get();
    settings.selfIntersectionDistance = cvars::SelfIntersectionDistanceVar.Get();
    settings.polyteErrorScale = cvars::PolyteErrorScaleVar.Get();
    settings.polyteErrorMaxDistance = cvars::PolyteErrorMaxDistanceVar.Get();
    settings.twoSided = cvars::TwoSidedVar.Get();
    settings.acceptFirstHit = cvars::AcceptFirstHitVar.Get();
    settings.subsurfaceDistance = cvars::SubsurfaceDistanceVar.Get();
    settings.subsurfaceFadeStart = cvars::SubsurfaceFadeStartVar.Get();
    settings.subsurfaceFadeEnd = cvars::SubsurfaceFadeEndVar.Get();
    RayShadowDenoiserSettings& denoiser = settings.denoiser;
    denoiser.enabled = cvars::DenoiserEnabledVar.Get();
    denoiser.reconstructionSamples =
        static_cast<uint32>(cvars::DenoiserReconstructionSamplesVar.Get());
    denoiser.prefilterPasses = static_cast<uint32>(cvars::DenoiserPrefilterPassesVar.Get());
    denoiser.temporal = cvars::DenoiserTemporalVar.Get();
    denoiser.historySamples = static_cast<uint32>(cvars::DenoiserHistorySamplesVar.Get());
    denoiser.transmission = cvars::DenoiserTransmissionVar.Get();
    return settings;
}

} // namespace rocks::render
