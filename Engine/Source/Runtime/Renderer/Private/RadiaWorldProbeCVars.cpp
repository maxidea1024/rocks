#include "RadiaWorldProbeCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaWorldProbeSettings.h>

// world probe 캐시 설정이다(Docs/Design/Renderer 37.5n절 8 — UE r.Lumen.RadianceCache.*). 범위 밖
// 대입은 거부한다.
namespace rocks::render {

namespace radia_world_probe_cvars_detail {

constexpr RadiaWorldProbeSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.world_probe.enabled", Defaults.enabled)
        .Help("Keep the light of distant surfaces in probes placed around the camera. Off "
              "traces every ray of the screen probes to its end (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache).");

constinit CVar<int32> ClipmapsVar =
    cvar::Var("render.radia.world_probe.clipmaps", static_cast<int32>(Defaults.clipmaps))
        .Help("Grids of world probes around the camera (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.NumClipmaps).")
        .Range(1, 6);

constinit CVar<float> ClipmapExtentVar =
    cvar::Var("render.radia.world_probe.clipmap_extent", Defaults.clipmapExtent)
        .Help("Half size of the first grid, in centimeters (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.ClipmapWorldExtent).")
        .Range(1.0f, 1.0e6f);

constinit CVar<float> ClipmapScaleVar =
    cvar::Var("render.radia.world_probe.clipmap_scale", Defaults.clipmapScale)
        .Help("Size of a grid divided by the size of the one before it (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.ClipmapDistributionBase).")
        .Range(1.0f, 8.0f);

constinit CVar<int32> GridResolutionVar =
    cvar::Var("render.radia.world_probe.grid_resolution",
              static_cast<int32>(Defaults.gridResolution))
        .Help("Cells of one grid along each axis. Only the cells the screen uses have a probe "
              "(UE r.Lumen.ScreenProbeGather.RadianceCache.GridResolution).")
        .Range(8, 64);

constinit CVar<int32> AtlasResolutionVar =
    cvar::Var("render.radia.world_probe.atlas_resolution",
              static_cast<int32>(Defaults.atlasResolution))
        .Help("Probes along each side of the atlas, rounded up to a power of two. Its square is "
              "the largest number of world probes (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.ProbeAtlasResolutionInProbes).")
        .Range(16, 256);

constinit CVar<int32> ProbeResolutionVar =
    cvar::Var("render.radia.world_probe.probe_resolution",
              static_cast<int32>(Defaults.probeResolution))
        .Help("Rays of one world probe along each axis of its sphere, rounded up to a power of "
              "two (UE r.Lumen.ScreenProbeGather.RadianceCache.ProbeResolution).")
        .Range(8, 64);

constinit CVar<int32> TraceBudgetVar =
    cvar::Var("render.radia.world_probe.trace_budget", static_cast<int32>(Defaults.traceBudget))
        .Help("World probes traced again in one frame. A probe traced at half resolution counts "
              "as a quarter (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.NumProbesToTraceBudget).")
        .Range(1, 4096);

constinit CVar<int32> KeepFramesVar =
    cvar::Var("render.radia.world_probe.keep_frames", static_cast<int32>(Defaults.keepFrames))
        .Help("Frames a world probe stays after the screen stops using it (UE "
              "r.Lumen.RadianceCache.NumFramesToKeepCachedProbes).")
        .Range(0, 1024);

constinit CVar<float> ReprojectionRadiusVar =
    cvar::Var("render.radia.world_probe.reprojection_radius", Defaults.reprojectionRadius)
        .Help("Radius of the sphere the distant light is thought to be on when a world probe is "
              "read away from its center, as a multiple of the diagonal of its cell (UE "
              "r.Lumen.ScreenProbeGather.RadianceCache.ReprojectionRadiusScale).")
        .Range(1.0f, 10.0f);

constinit CVar<float> DownsampleDistanceVar =
    cvar::Var("render.radia.world_probe.downsample_distance", Defaults.downsampleDistance)
        .Help("World probes farther than this from the camera, in centimeters, are traced at "
              "half resolution (UE r.Lumen.RadianceCache.DownsampleDistanceFromCamera).")
        .Range(0.0f, 1.0e8f);

constinit CVar<bool> SpatialFilterVar =
    cvar::Var("render.radia.world_probe.spatial_filter", Defaults.spatialFilter)
        .Help("Blend the rays of neighboring world probes (UE "
              "r.Lumen.RadianceCache.SpatialFilterProbes).");

constinit CVar<float> SpatialFilterMaxHitAngleVar =
    cvar::Var("render.radia.world_probe.spatial_filter.max_hit_angle",
              Defaults.spatialFilterMaxHitAngle)
        .Help("Largest angle, in degrees, between a ray and the hit of the same ray of a "
              "neighbor that is still blended (UE "
              "r.Lumen.RadianceCache.SpatialFilterMaxRadianceHitAngle, in radians).")
        .Range(0.0f, 180.0f);

constinit CVar<bool> UpdateAllVar =
    cvar::Var("render.radia.world_probe.update_all", Defaults.updateAll)
        .Help("Trace every world probe the screen uses in every frame, for debugging (UE "
              "r.Lumen.RadianceCache.ForceFullUpdate).");

} // namespace radia_world_probe_cvars_detail

Result<void> RegisterRadiaWorldProbeCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_world_probe_cvars_detail;
    return context.Register(
        cvars::EnabledVar, cvars::ClipmapsVar, cvars::ClipmapExtentVar, cvars::ClipmapScaleVar,
        cvars::GridResolutionVar, cvars::AtlasResolutionVar, cvars::ProbeResolutionVar,
        cvars::TraceBudgetVar, cvars::KeepFramesVar, cvars::ReprojectionRadiusVar,
        cvars::DownsampleDistanceVar, cvars::SpatialFilterVar, cvars::SpatialFilterMaxHitAngleVar,
        cvars::UpdateAllVar);
}

RadiaWorldProbeSettings RadiaWorldProbeSettingsFromCVars() noexcept {
    namespace cvars = radia_world_probe_cvars_detail;
    RadiaWorldProbeSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.clipmaps = static_cast<uint32>(cvars::ClipmapsVar.Get());
    settings.clipmapExtent = cvars::ClipmapExtentVar.Get();
    settings.clipmapScale = cvars::ClipmapScaleVar.Get();
    settings.gridResolution = static_cast<uint32>(cvars::GridResolutionVar.Get());
    settings.atlasResolution = static_cast<uint32>(cvars::AtlasResolutionVar.Get());
    settings.probeResolution = static_cast<uint32>(cvars::ProbeResolutionVar.Get());
    settings.traceBudget = static_cast<uint32>(cvars::TraceBudgetVar.Get());
    settings.keepFrames = static_cast<uint32>(cvars::KeepFramesVar.Get());
    settings.reprojectionRadius = cvars::ReprojectionRadiusVar.Get();
    settings.downsampleDistance = cvars::DownsampleDistanceVar.Get();
    settings.spatialFilter = cvars::SpatialFilterVar.Get();
    settings.spatialFilterMaxHitAngle = cvars::SpatialFilterMaxHitAngleVar.Get();
    settings.updateAll = cvars::UpdateAllVar.Get();
    return settings;
}

} // namespace rocks::render
