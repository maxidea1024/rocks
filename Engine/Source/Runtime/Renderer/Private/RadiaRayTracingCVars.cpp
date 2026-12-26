#include "RadiaRayTracingCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaRayTracingSettings.h>

// Radia의 하드웨어 광선 추적 설정이다(Docs/Design/RayScene 5.1절 — UE
// r.Lumen.HardwareRayTracing.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace radia_ray_tracing_cvars_detail {

constexpr RadiaRayTracingSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.hardware_ray_tracing", Defaults.enabled)
        .Help("Trace the rays of Radia against the triangles of the scene with the ray tracing "
              "hardware. Off, or without such hardware, they trace distance fields (UE "
              "r.Lumen.HardwareRayTracing).");

constinit CVar<bool> ProbesVar =
    cvar::Var("render.radia.hardware_ray_tracing.probes", Defaults.probes)
        .Help("The screen probes of the diffuse global illumination use hardware ray tracing (UE "
              "r.Lumen.ScreenProbeGather.HardwareRayTracing).");

constinit CVar<bool> ReflectionsVar =
    cvar::Var("render.radia.hardware_ray_tracing.reflections", Defaults.reflections)
        .Help("The traced reflections use hardware ray tracing (UE "
              "r.Lumen.Reflections.HardwareRayTracing).");

constinit CVar<bool> DirectShadowsVar =
    cvar::Var("render.radia.hardware_ray_tracing.direct_shadows", Defaults.directShadows)
        .Help("The shadows of the direct light in the surface cache use hardware ray tracing (UE "
              "r.LumenScene.DirectLighting.HardwareRayTracing).");

constinit CVar<bool> RadiosityVar =
    cvar::Var("render.radia.hardware_ray_tracing.radiosity", Defaults.radiosity)
        .Help("The indirect light of the surface cache uses hardware ray tracing (UE "
              "r.LumenScene.Radiosity.HardwareRayTracing).");

constinit CVar<bool> WorldProbesVar =
    cvar::Var("render.radia.hardware_ray_tracing.world_probes", Defaults.worldProbes)
        .Help("The world probes use hardware ray tracing (UE "
              "r.Lumen.RadianceCache.HardwareRayTracing).");

constinit CVar<bool> TranslucencyVolumeVar =
    cvar::Var("render.radia.hardware_ray_tracing.translucency_volume", Defaults.translucencyVolume)
        .Help("The volume that lights translucent surfaces and fog uses hardware ray tracing (UE "
              "r.Lumen.TranslucencyVolume.HardwareRayTracing).");

constinit CVar<bool> ShortRangeOcclusionVar =
    cvar::Var("render.radia.hardware_ray_tracing.short_range_occlusion",
              Defaults.shortRangeOcclusion)
        .Help("The short range ambient occlusion uses hardware ray tracing instead of the depth "
              "of the screen (UE r.Lumen.ScreenProbeGather.ShortRangeAO.HardwareRayTracing).");

constinit CVar<float> BiasVar =
    cvar::Var("render.radia.hardware_ray_tracing.bias", Defaults.bias)
        .Help("Distance along a ray, in centimeters, from which it can hit surfaces (UE "
              "r.Lumen.Reflections.HardwareRayTracing.Bias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> NormalBiasVar =
    cvar::Var("render.radia.hardware_ray_tracing.normal_bias", Defaults.normalBias)
        .Help("Distance, in centimeters, the start of a ray is moved along the normal of its "
              "surface (UE r.Lumen.Reflections.HardwareRayTracing.NormalBias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> PullbackVar =
    cvar::Var("render.radia.hardware_ray_tracing.pullback", Defaults.pullback)
        .Help("Distance, in centimeters, a ray steps back from where its screen trace stopped "
              "(UE r.Lumen.HardwareRayTracing.PullbackBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> ShadowBiasVar =
    cvar::Var("render.radia.hardware_ray_tracing.shadow_bias", Defaults.shadowBias)
        .Help("Distance, in centimeters, a shadow ray of the surface cache starts away from its "
              "surface; rays that graze the surface start up to three times as far (UE "
              "r.LumenScene.DirectLighting.HardwareRayTracing.ShadowRayBias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> ShadowEndBiasVar =
    cvar::Var("render.radia.hardware_ray_tracing.shadow_end_bias", Defaults.shadowEndBias)
        .Help("Distance, in centimeters, a shadow ray of the surface cache stops before a local "
              "light (UE r.LumenScene.DirectLighting.HardwareRayTracing.EndBias).")
        .Range(0.0f, 100.0f);

constinit CVar<int32> LightingModeVar =
    cvar::Var("render.radia.hardware_ray_tracing.lighting_mode",
              static_cast<int32>(Defaults.lighting))
        .Help("How the surfaces that rays hit are lit: 0 = from the surface cache, 1 = their "
              "materials are evaluated and lit where the rays of the global illumination and the "
              "reflections hit, 2 = the same for reflections only. 1 and 2 need the project "
              "shaders cooked with shaderSettings.rayHitMaterials (UE "
              "r.Lumen.HardwareRayTracing.LightingMode).")
        .Range(0, 2);

constinit CVar<int32> HitShadowModeVar =
    cvar::Var("render.radia.hardware_ray_tracing.hit_lighting.shadow_mode",
              static_cast<int32>(Defaults.hitShadows))
        .Help("Shadows of the lights at ray hits when lighting_mode is 1 or 2: 0 = none, 1 = "
              "toward the center of the light, 2 = toward a random point on the light (UE "
              "r.Lumen.HardwareRayTracing.HitLighting.ShadowMode).")
        .Range(0, 2);

} // namespace radia_ray_tracing_cvars_detail

Result<void> RegisterRadiaRayTracingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_ray_tracing_cvars_detail;
    return context.Register(cvars::EnabledVar, cvars::ProbesVar, cvars::ReflectionsVar,
                            cvars::DirectShadowsVar, cvars::RadiosityVar, cvars::WorldProbesVar,
                            cvars::TranslucencyVolumeVar, cvars::ShortRangeOcclusionVar,
                            cvars::BiasVar, cvars::NormalBiasVar, cvars::PullbackVar,
                            cvars::ShadowBiasVar, cvars::ShadowEndBiasVar, cvars::LightingModeVar,
                            cvars::HitShadowModeVar);
}

RadiaRayTracingSettings RadiaRayTracingSettingsFromCVars() noexcept {
    namespace cvars = radia_ray_tracing_cvars_detail;
    RadiaRayTracingSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.probes = cvars::ProbesVar.Get();
    settings.reflections = cvars::ReflectionsVar.Get();
    settings.directShadows = cvars::DirectShadowsVar.Get();
    settings.radiosity = cvars::RadiosityVar.Get();
    settings.worldProbes = cvars::WorldProbesVar.Get();
    settings.translucencyVolume = cvars::TranslucencyVolumeVar.Get();
    settings.shortRangeOcclusion = cvars::ShortRangeOcclusionVar.Get();
    settings.bias = cvars::BiasVar.Get();
    settings.normalBias = cvars::NormalBiasVar.Get();
    settings.pullback = cvars::PullbackVar.Get();
    settings.shadowBias = cvars::ShadowBiasVar.Get();
    settings.shadowEndBias = cvars::ShadowEndBiasVar.Get();
    settings.lighting = static_cast<RadiaRayLighting>(cvars::LightingModeVar.Get());
    settings.hitShadows = static_cast<RadiaHitShadows>(cvars::HitShadowModeVar.Get());
    return settings;
}

} // namespace rocks::render
