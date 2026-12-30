#include "RadiaOcclusionCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaOcclusionSettings.h>

// 짧은 거리 AO 설정이다(Docs/Design/Renderer 37.5n절 8 — UE
// r.Lumen.ScreenProbeGather.ShortRangeAO.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace radia_occlusion_cvars_detail {

constexpr RadiaOcclusionSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.short_range_ao", Defaults.enabled)
        .Help("Darken the indirect light in gaps smaller than the spacing of the probes, found "
              "in the depth of the screen (UE r.Lumen.ScreenProbeGather.ShortRangeAO).");

constinit CVar<int32> DownsampleVar =
    cvar::Var("render.radia.short_range_ao.downsample", static_cast<int32>(Defaults.downsample))
        .Help("Pixels along each side one value stands for. Without temporal accumulation every "
              "pixel gets its own (UE r.Lumen.ScreenProbeGather.ShortRangeAO.DownsampleFactor).")
        .Range(1, 2);

constinit CVar<int32> SlicesVar =
    cvar::Var("render.radia.short_range_ao.slices", static_cast<int32>(Defaults.slices))
        .Help("Directions searched around each pixel (UE "
              "r.Lumen.ScreenProbeGather.ShortRangeAO.SliceCount).")
        .Range(1, 16);

constinit CVar<int32> StepsVar =
    cvar::Var("render.radia.short_range_ao.steps", static_cast<int32>(Defaults.steps))
        .Help("Depths read on each side of a direction (UE "
              "r.Lumen.ScreenProbeGather.ShortRangeAO.StepsPerSlice).")
        .Range(1, 16);

constinit CVar<float> ForegroundFractionVar =
    cvar::Var("render.radia.short_range_ao.foreground_fraction", Defaults.foregroundFraction)
        .Help("Surfaces whose depth differs by more than this fraction of the depth do not "
              "occlude (UE "
              "r.Lumen.ScreenProbeGather.ShortRangeAO.ForegroundSampleRejectDistanceFraction).")
        .Range(0.001f, 100.0f);

constinit CVar<float> ForegroundPowerVar =
    cvar::Var("render.radia.short_range_ao.foreground_power", Defaults.foregroundPower)
        .Help("How the occlusion fades up to that depth. Larger values keep more of it (UE "
              "r.Lumen.ScreenProbeGather.ShortRangeAO.ForegroundSampleRejectPower).")
        .Range(0.1f, 10.0f);

constinit CVar<float> NeighborhoodClampVar =
    cvar::Var("render.radia.short_range_ao.neighborhood_clamp", Defaults.neighborhoodClamp)
        .Help("Standard deviations of the neighboring values the history may differ from their "
              "average. 0 keeps the history as it is (UE "
              "r.Lumen.ScreenProbeGather.ShortRangeAO.Temporal.NeighborhoodClampScale).")
        .Range(0.0f, 16.0f);

} // namespace radia_occlusion_cvars_detail

Result<void> RegisterRadiaOcclusionCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_occlusion_cvars_detail;
    return context.Register(cvars::EnabledVar, cvars::DownsampleVar, cvars::SlicesVar,
                            cvars::StepsVar, cvars::ForegroundFractionVar,
                            cvars::ForegroundPowerVar, cvars::NeighborhoodClampVar);
}

RadiaOcclusionSettings RadiaOcclusionSettingsFromCVars() noexcept {
    namespace cvars = radia_occlusion_cvars_detail;
    RadiaOcclusionSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.downsample = static_cast<uint32>(cvars::DownsampleVar.Get());
    settings.slices = static_cast<uint32>(cvars::SlicesVar.Get());
    settings.steps = static_cast<uint32>(cvars::StepsVar.Get());
    settings.foregroundFraction = cvars::ForegroundFractionVar.Get();
    settings.foregroundPower = cvars::ForegroundPowerVar.Get();
    settings.neighborhoodClamp = cvars::NeighborhoodClampVar.Get();
    return settings;
}

} // namespace rocks::render
