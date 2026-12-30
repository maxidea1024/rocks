#include "RaySceneCVars.h"

#include <Config/CVar.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/TerrainSharedGeometry.h>

// 광선 추적 장면의 설정이다(Docs/Design/RayScene 4.5절 — UE r.RayTracing.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace ray_scene_cvars_detail {

constexpr RaySceneSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.ray_scene.enabled", Defaults.enabled)
        .Help("Build the ray scene for features that can trace rays with the hardware. Off makes "
              "every feature trace distance fields (UE r.RayTracing.Enable).");

constinit CVar<float> CullingRadiusVar =
    cvar::Var("render.ray_scene.culling_radius", static_cast<float>(Defaults.cullingRadius))
        .Help("Instances farther from the camera than this distance, in centimeters, are left out "
              "of the ray scene (UE r.RayTracing.Culling.Radius).")
        .Range(0.0f, 100000000.0f);

constinit CVar<float> CullingAngleVar =
    cvar::Var("render.ray_scene.culling_angle", static_cast<float>(Defaults.cullingAngleDegrees))
        .Help("Instances that look smaller than this angle, in degrees, are left out of the ray "
              "scene. 0 keeps them (UE r.RayTracing.Culling.Angle).")
        .Range(0.0f, 89.0f);

constinit CVar<int32> BuildTrianglesPerFrameVar =
    cvar::Var("render.ray_scene.build_triangles_per_frame",
              static_cast<int32>(Defaults.buildTrianglesPerFrame))
        .Help("Mesh triangles whose acceleration structures are built in one frame. One mesh is "
              "always built (UE r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame).")
        .Range(1, 1000000000);

constinit CVar<bool> FastBuildVar =
    cvar::Var("render.ray_scene.fast_build", Defaults.fastBuild)
        .Help("Build the ray scene of each view for build speed instead of trace speed (UE "
              "r.RayTracing.Scene.BuildMode).");

constinit CVar<bool> SkinnedMeshesVar =
    cvar::Var("render.ray_scene.skinned_meshes", Defaults.skinnedMeshes)
        .Help("Put skinned meshes into the ray scene. Each one has its own acceleration structure "
              "that is updated every frame (UE r.RayTracing.Geometry.SkeletalMeshes).");

constinit CVar<int32> WorldOffsetVar =
    cvar::Var("render.ray_scene.wpo", static_cast<int32>(Defaults.worldOffset))
        .Help("Static and spline meshes with an active world position offset: 0 leaves them out of "
              "the ray scene, 1 evaluates the offset for each instance, 2 traces them without the "
              "offset (UE r.RayTracing.Geometry.StaticMeshes.WPO).")
        .Range(0, RayWorldOffsetModeCount - 1);

constinit CVar<float> WorldOffsetRadiusVar =
    cvar::Var("render.ray_scene.wpo_radius", static_cast<float>(Defaults.worldOffsetRadius))
        .Help("Static meshes farther from every camera than this distance, in centimeters, plus "
              "their bounding sphere radius are traced without their world position offset. 0 "
              "evaluates it at any distance (UE "
              "r.RayTracing.Geometry.StaticMeshes.WPO.CullingRadius).")
        .Range(0.0f, 100000000.0f);

constinit CVar<bool> InstancedMeshesVar =
    cvar::Var("render.ray_scene.instanced_meshes", Defaults.instancedMeshes)
        .Help("Put instanced static meshes into the ray scene. They are traced without their world "
              "position offset (UE r.RayTracing.Geometry.InstancedStaticMeshes).");

constinit CVar<bool> SplineMeshesVar =
    cvar::Var("render.ray_scene.spline_meshes", Defaults.splineMeshes)
        .Help("Put spline meshes into the ray scene. Each one has its own acceleration structure "
              "that is updated when its spline changes (UE r.RayTracing.Geometry.SplineMeshes).");

constinit CVar<bool> TerrainVar =
    cvar::Var("render.ray_scene.terrain", Defaults.terrain)
        .Help("Put terrain into the ray scene. Each view has its own acceleration structure for "
              "each terrain component (UE r.RayTracing.Geometry.Landscape).");

constinit CVar<int32> TerrainLodBiasVar =
    cvar::Var("render.ray_scene.terrain_lod_bias", static_cast<int32>(Defaults.terrainLodBias))
        .Help("Added to the terrain LOD of the view when the ray scene traces terrain. Larger "
              "values are coarser and cheaper (UE r.RayTracing.Geometry.Landscape.LODBias).")
        .Range(0, static_cast<int32>(TerrainMaxLodCount) - 1);

constinit CVar<int32> TerrainWpoLodVar =
    cvar::Var("render.ray_scene.terrain_wpo_lod", Defaults.terrainWpoLastLod)
        .Help("Terrain whose material moves vertices is updated every frame up to this LOD. "
              "Coarser terrain is updated only when its shape changes. -1 never updates every "
              "frame (UE r.RayTracing.Geometry.Landscape.LODsUpdateEveryFrame).")
        .Range(-1, static_cast<int32>(TerrainMaxLodCount) - 1);

constinit CVar<bool> OpacityVar =
    cvar::Var("render.ray_scene.opacity.enabled", Defaults.opacity)
        .Help("Let rays pass through the holes of masked materials. The mask is evaluated into a "
              "table for each mesh section and material. When off, masked surfaces are solid.");

constinit CVar<int32> OpacityMemoryVar =
    cvar::Var("render.ray_scene.opacity.memory_megabytes",
              static_cast<int32>(Defaults.opacityMemoryMegabytes))
        .Help("Memory for the opacity tables of masked materials, in megabytes. Tables get coarser "
              "when it runs out.")
        .Range(1, 512);

constinit CVar<int32> OpacityEvaluationsVar =
    cvar::Var("render.ray_scene.opacity.evaluations_per_frame",
              static_cast<int32>(Defaults.opacityEvaluationsPerFrame))
        .Help("Micro triangles whose mask is evaluated in one frame. New tables come first; the "
              "rest evaluates existing tables again so that changing masks are followed.")
        .Range(1, 1000000000);

} // namespace ray_scene_cvars_detail

Result<void> RegisterRaySceneCVars(config::ConfigContext& context) noexcept {
    namespace cvars = ray_scene_cvars_detail;
    return context.Register(cvars::EnabledVar, cvars::CullingRadiusVar, cvars::CullingAngleVar,
                            cvars::BuildTrianglesPerFrameVar, cvars::FastBuildVar,
                            cvars::SkinnedMeshesVar, cvars::WorldOffsetVar,
                            cvars::WorldOffsetRadiusVar, cvars::InstancedMeshesVar,
                            cvars::SplineMeshesVar, cvars::TerrainVar, cvars::TerrainLodBiasVar,
                            cvars::TerrainWpoLodVar, cvars::OpacityVar, cvars::OpacityMemoryVar,
                            cvars::OpacityEvaluationsVar);
}

RaySceneSettings RaySceneSettingsFromCVars() noexcept {
    namespace cvars = ray_scene_cvars_detail;
    RaySceneSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.cullingRadius = static_cast<double>(cvars::CullingRadiusVar.Get());
    settings.cullingAngleDegrees = static_cast<double>(cvars::CullingAngleVar.Get());
    settings.buildTrianglesPerFrame = static_cast<uint32>(cvars::BuildTrianglesPerFrameVar.Get());
    settings.fastBuild = cvars::FastBuildVar.Get();
    settings.skinnedMeshes = cvars::SkinnedMeshesVar.Get();
    settings.worldOffset = static_cast<RayWorldOffsetMode>(cvars::WorldOffsetVar.Get());
    settings.worldOffsetRadius = static_cast<double>(cvars::WorldOffsetRadiusVar.Get());
    settings.instancedMeshes = cvars::InstancedMeshesVar.Get();
    settings.splineMeshes = cvars::SplineMeshesVar.Get();
    settings.terrain = cvars::TerrainVar.Get();
    settings.terrainLodBias = static_cast<uint32>(cvars::TerrainLodBiasVar.Get());
    settings.terrainWpoLastLod = cvars::TerrainWpoLodVar.Get();
    settings.opacity = cvars::OpacityVar.Get();
    settings.opacityMemoryMegabytes = static_cast<uint32>(cvars::OpacityMemoryVar.Get());
    settings.opacityEvaluationsPerFrame = static_cast<uint32>(cvars::OpacityEvaluationsVar.Get());
    return settings;
}

} // namespace rocks::render
