#include "GlobalDistanceFieldCVars.h"

#include <Config/CVar.h>
#include <Renderer/GlobalDistanceFieldSettings.h>
#include <Renderer/RendererSettings.h>

// 전역 거리장 설정이다(Docs/Design/Renderer 37.5c절 3.5 — UE r.AOGlobalDistanceField*와
// r.LumenScene.GlobalSDF.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace global_distance_field_cvars_detail {

constexpr GlobalDistanceFieldSettings Defaults;

constinit CVar<bool> KeepVar =
    cvar::Var("render.distance_fields.global.keep", Defaults.keep)
        .Help("Build the global distance field for every view even when no feature reads it.");

constinit CVar<bool> KeepObjectGridVar =
    cvar::Var("render.distance_fields.global.keep_object_grid", Defaults.keepObjectGrid)
        .Help("Store the nearest objects of every global distance field page even when no view "
              "uses Radia, for debugging.");

constinit CVar<int32> ResolutionVar =
    cvar::Var("render.distance_fields.global.resolution", static_cast<int32>(Defaults.resolution))
        .Help("Voxels of one global distance field clipmap along each axis, rounded up to a "
              "multiple of 28 (UE r.LumenScene.GlobalSDF.Resolution).")
        .Range(28, 280);

constinit CVar<float> ClipmapExtentVar =
    cvar::Var("render.distance_fields.global.clipmap_extent", Defaults.clipmapExtent)
        .Help("Half size of the smallest global distance field clipmap in centimeters. Every "
              "following clipmap is twice as large (UE r.LumenScene.GlobalSDF.ClipmapExtent).")
        .Range(100.0f, 1000000.0f);

constinit CVar<int32> ClipmapsVar =
    cvar::Var("render.distance_fields.global.clipmaps", static_cast<int32>(Defaults.clipmaps))
        .Help("Number of global distance field clipmaps. Views that see further add up to two "
              "more (UE r.AOGlobalDistanceField.NumClipmaps).")
        .Range(1, 6);

constinit CVar<int32> UpdatesPerFrameVar =
    cvar::Var("render.distance_fields.global.updates_per_frame",
              static_cast<int32>(Defaults.updatesPerFrame))
        .Help("Global distance field clipmaps updated in one frame when updates are staggered "
              "(UE r.AOGlobalDistanceFieldClipmapUpdatesPerFrame).")
        .Range(1, 6);

constinit CVar<bool> StaggeredUpdatesVar =
    cvar::Var("render.distance_fields.global.staggered_updates", Defaults.staggeredUpdates)
        .Help("Update distant global distance field clipmaps less often instead of all of them "
              "every frame (UE r.AOGlobalDistanceFieldStaggeredUpdates).");

constinit CVar<bool> PartialUpdatesVar =
    cvar::Var("render.distance_fields.global.partial_updates", Defaults.partialUpdates)
        .Help("Rebuild only the changed parts of a global distance field clipmap (UE "
              "r.AOGlobalDistanceFieldPartialUpdates).");

constinit CVar<bool> FreezeVar =
    cvar::Var("render.distance_fields.global.freeze", Defaults.freeze)
        .Help("Stop updating the global distance field and keep what it holds (inverse of UE "
              "r.AOUpdateGlobalDistanceField).");

constinit CVar<bool> SeparateStaticVar =
    cvar::Var("render.distance_fields.global.separate_static", Defaults.separateStatic)
        .Help("Keep objects that never move in their own layer so that a moving object rebuilds "
              "less (UE r.AOGlobalDistanceFieldCacheMostlyStaticSeparately).");

constinit CVar<float> OccupancyVar =
    cvar::Var("render.distance_fields.global.occupancy", Defaults.occupancy)
        .Help("Fraction of the global distance field pages that the atlas can hold (UE "
              "r.AOGlobalDistanceField.OccupancyRatio).")
        .Range(0.1f, 1.0f);

constinit CVar<float> MinMeshRadiusVar =
    cvar::Var("render.distance_fields.global.min_mesh_radius", Defaults.minMeshRadius)
        .Help("Meshes with a smaller radius, in centimeters, are left out of the global distance "
              "field (UE r.AOGlobalDistanceField.MinMeshSDFRadius).")
        .Range(0.0f, 100000.0f);

constinit CVar<float> MinMeshRadiusVoxelsVar =
    cvar::Var("render.distance_fields.global.min_mesh_radius_voxels", Defaults.minMeshRadiusVoxels)
        .Help("Meshes with a smaller radius, in voxels of the clipmap, are left out of that "
              "clipmap (UE r.AOGlobalDistanceField.MinMeshSDFRadiusInVoxels).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> ObjectsPerCellVar =
    cvar::Var("render.distance_fields.global.objects_per_cell",
              static_cast<int32>(Defaults.objectsPerCell))
        .Help("Average number of objects that one culling cell of a global distance field update "
              "can hold (UE r.AOGlobalDistanceField.AverageCulledObjectsPerCell).")
        .Range(1, 8192);

constinit CVar<int32> MipFactorVar =
    cvar::Var("render.distance_fields.global.mip_factor", static_cast<int32>(Defaults.mipFactor))
        .Help("How many times coarser the global distance field mip is than its clipmap (UE "
              "r.AOGlobalDistanceField.MipFactor).")
        .Range(1, 8);

constinit CVar<bool> RecompositeStreamedVar =
    cvar::Var("render.distance_fields.global.recomposite_streamed", Defaults.recompositeStreamed)
        .Help("Rebuild the two nearest global distance field clipmaps around meshes whose finer "
              "distance field mips were streamed in (UE "
              "r.AOGlobalDistanceField.RecacheClipmapsWithPendingStreaming).");

constinit CVar<bool> TerrainVar =
    cvar::Var("render.distance_fields.global.terrain", Defaults.terrain)
        .Help("Put terrain into the global distance field (UE "
              "r.AOGlobalDistanceFieldRepresentHeightfields).");

constinit CVar<float> TerrainThicknessVar =
    cvar::Var("render.distance_fields.global.terrain_thickness", Defaults.terrainThickness)
        .Help("Thickness of the terrain in the global distance field, in voxels of the clipmap "
              "(UE r.GlobalDistanceFieldHeightFieldThicknessScale).")
        .Range(1.0f, 64.0f);

constinit CVar<bool> FastCameraVar =
    cvar::Var("render.distance_fields.global.fast_camera", Defaults.fastCamera)
        .Help("Tune the global distance field for a fast camera: fewer updates, a larger area, "
              "fewer small meshes and clipmaps pushed ahead of the camera (UE "
              "r.AOGlobalDistanceField.FastCameraMode).");

constinit CVar<float> CameraOffsetDecayVar =
    cvar::Var("render.distance_fields.global.camera_offset_decay", Defaults.cameraOffsetDecay)
        .Help("Fraction of the clipmap push ahead of a fast camera that is left after one second "
              "(UE r.AOGlobalDistanceField.CameraPositionVelocityOffsetDecay).")
        .Range(0.0f, 1.0f);

constinit CVar<float> CoveredExpandScaleVar =
    cvar::Var("render.distance_fields.global.covered_expand_scale", Defaults.coveredExpandScale)
        .Help("How far rays push out solid surfaces of the global distance field, in half voxels "
              "(UE r.LumenScene.GlobalSDF.CoveredExpandSurfaceScale).")
        .Range(0.0f, 16.0f);

constinit CVar<float> NotCoveredExpandScaleVar =
    cvar::Var("render.distance_fields.global.not_covered_expand_scale",
              Defaults.notCoveredExpandScale)
        .Help("How far rays push out thin two-sided surfaces of the global distance field, in "
              "half voxels (UE r.LumenScene.GlobalSDF.NotCoveredExpandSurfaceScale).")
        .Range(0.0f, 16.0f);

constinit CVar<float> NotCoveredMinStepScaleVar =
    cvar::Var("render.distance_fields.global.not_covered_min_step_scale",
              Defaults.notCoveredMinStepScale)
        .Help("Scale of the shortest ray step near thin two-sided surfaces of the global distance "
              "field (UE r.LumenScene.GlobalSDF.NotCoveredMinStepScale).")
        .Range(1.0f, 4.0f);

constinit CVar<float> DitheredStepThresholdVar =
    cvar::Var("render.distance_fields.global.dithered_step_threshold",
              Defaults.ditheredStepThreshold)
        .Help("Per step threshold that lets dithered rays pass thin two-sided surfaces of the "
              "global distance field (UE "
              "r.LumenScene.GlobalSDF.DitheredTransparencyStepThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<float> DitheredTraceThresholdVar =
    cvar::Var("render.distance_fields.global.dithered_trace_threshold",
              Defaults.ditheredTraceThreshold)
        .Help("Per ray threshold that lets dithered rays pass thin two-sided surfaces of the "
              "global distance field (UE "
              "r.LumenScene.GlobalSDF.DitheredTransparencyTraceThreshold).")
        .Range(0.0f, 1.0f);

} // namespace global_distance_field_cvars_detail

Result<void> RegisterGlobalDistanceFieldCVars(config::ConfigContext& context) noexcept {
    namespace cvars = global_distance_field_cvars_detail;
    return context.Register(cvars::KeepVar, cvars::KeepObjectGridVar, cvars::ResolutionVar,
                            cvars::ClipmapExtentVar, cvars::ClipmapsVar, cvars::UpdatesPerFrameVar,
                            cvars::StaggeredUpdatesVar, cvars::PartialUpdatesVar, cvars::FreezeVar,
                            cvars::SeparateStaticVar, cvars::OccupancyVar, cvars::MinMeshRadiusVar,
                            cvars::MinMeshRadiusVoxelsVar, cvars::ObjectsPerCellVar,
                            cvars::MipFactorVar, cvars::RecompositeStreamedVar, cvars::TerrainVar,
                            cvars::TerrainThicknessVar, cvars::FastCameraVar,
                            cvars::CameraOffsetDecayVar, cvars::CoveredExpandScaleVar,
                            cvars::NotCoveredExpandScaleVar, cvars::NotCoveredMinStepScaleVar,
                            cvars::DitheredStepThresholdVar, cvars::DitheredTraceThresholdVar);
}

GlobalDistanceFieldSettings GlobalDistanceFieldSettingsFromCVars() noexcept {
    namespace cvars = global_distance_field_cvars_detail;
    GlobalDistanceFieldSettings settings;
    settings.keep = cvars::KeepVar.Get();
    settings.keepObjectGrid = cvars::KeepObjectGridVar.Get();
    settings.resolution = static_cast<uint32>(cvars::ResolutionVar.Get());
    settings.clipmapExtent = cvars::ClipmapExtentVar.Get();
    settings.clipmaps = static_cast<uint32>(cvars::ClipmapsVar.Get());
    settings.updatesPerFrame = static_cast<uint32>(cvars::UpdatesPerFrameVar.Get());
    settings.staggeredUpdates = cvars::StaggeredUpdatesVar.Get();
    settings.partialUpdates = cvars::PartialUpdatesVar.Get();
    settings.freeze = cvars::FreezeVar.Get();
    settings.separateStatic = cvars::SeparateStaticVar.Get();
    settings.occupancy = cvars::OccupancyVar.Get();
    settings.minMeshRadius = cvars::MinMeshRadiusVar.Get();
    settings.minMeshRadiusVoxels = cvars::MinMeshRadiusVoxelsVar.Get();
    settings.objectsPerCell = static_cast<uint32>(cvars::ObjectsPerCellVar.Get());
    settings.mipFactor = static_cast<uint32>(cvars::MipFactorVar.Get());
    settings.recompositeStreamed = cvars::RecompositeStreamedVar.Get();
    settings.terrain = cvars::TerrainVar.Get();
    settings.terrainThickness = cvars::TerrainThicknessVar.Get();
    settings.fastCamera = cvars::FastCameraVar.Get();
    settings.cameraOffsetDecay = cvars::CameraOffsetDecayVar.Get();
    settings.coveredExpandScale = cvars::CoveredExpandScaleVar.Get();
    settings.notCoveredExpandScale = cvars::NotCoveredExpandScaleVar.Get();
    settings.notCoveredMinStepScale = cvars::NotCoveredMinStepScaleVar.Get();
    settings.ditheredStepThreshold = cvars::DitheredStepThresholdVar.Get();
    settings.ditheredTraceThreshold = cvars::DitheredTraceThresholdVar.Get();
    return settings;
}

} // namespace rocks::render
