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

} // namespace radia_ray_tracing_cvars_detail

Result<void> RegisterRadiaRayTracingCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_ray_tracing_cvars_detail;
    return context.Register(cvars::EnabledVar, cvars::ProbesVar, cvars::ReflectionsVar,
                            cvars::BiasVar, cvars::NormalBiasVar, cvars::PullbackVar);
}

RadiaRayTracingSettings RadiaRayTracingSettingsFromCVars() noexcept {
    namespace cvars = radia_ray_tracing_cvars_detail;
    RadiaRayTracingSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.probes = cvars::ProbesVar.Get();
    settings.reflections = cvars::ReflectionsVar.Get();
    settings.bias = cvars::BiasVar.Get();
    settings.normalBias = cvars::NormalBiasVar.Get();
    settings.pullback = cvars::PullbackVar.Get();
    return settings;
}

} // namespace rocks::render
