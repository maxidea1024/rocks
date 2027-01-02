#include "RendererSystemCVars.h"

#include <Config/CVar.h>
#include <Core/Math/MathUtility.h>
#include <RenderBase/PipelineCompiler.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>

#include "GlobalDistanceFieldCVars.h"
#include "IndirectQualityCVars.h"
#include "ShadowQualityCVars.h"
#include "RadiaCVars.h"
#include "RaySceneCVars.h"
#include "IdleMovableShadowCVars.h"
#include "RayShadowCVars.h"
#include "VirtualShadowCVars.h"
#include "PathTracingCVars.h"
#include "RayTracedGiCVars.h"
#include "VirtualTextureCVars.h"

// 렌더러 시스템 설정이다(Docs/Design/Renderer 53.1절 FU1). 기본값은 UE와 같다(ShadowRendering.cpp·
// ShadowSetup.cpp·ConsoleManager.cpp·SceneVisibility.cpp·ScreenSpaceRayTracing.cpp·MobileSSR.cpp·
// RectLightTextureManager.cpp·IESTextureManager.cpp·LightFunctionAtlas.cpp). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace renderer_system_cvars_detail {

constinit CVar<int32> OcclusionVar =
    cvar::Var("render.occlusion", 1)
        .Help("Skip instances hidden behind the previous frame depth pyramid (UE "
              "r.HZBOcclusion).")
        .Range(0, 1);

constinit CVar<float> LightMinScreenRadiusVar =
    cvar::Var("render.light.min_screen_radius", 0.03f)
        .Help("Local lights smaller than this on screen fade out and are skipped (UE "
              "r.MinScreenRadiusForLights).")
        .Range(0.0f, 1.0f);

constinit CVar<float> LightMaxDrawDistanceScaleVar =
    cvar::Var("render.light.max_draw_distance_scale", 1.0f)
        .Help("Scale of the maximum draw distance and fade range of local lights (UE "
              "r.LightMaxDrawDistanceScale).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> ViewDistanceScaleVar =
    cvar::Var("render.view_distance_scale", 1.0f)
        .Help("Scale of the minimum and maximum draw distance of meshes and terrain and of the "
              "world position offset disable distance (UE r.ViewDistanceScale).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> ParticlesMaxValuesVar =
    cvar::Var("render.particles.max_values", 4 * 1024 * 1024)
        .Help("Particle values (one float or two half floats each) uploaded per frame at most. "
              "Particle batches that read values above it are not drawn.")
        .Range(0, 64 * 1024 * 1024);

constinit CVar<int32> ParticlesRadixSortThresholdVar =
    cvar::Var("render.particles.radix_sort_threshold", 400)
        .Help("Particle batches with more visible particles than this use radix sort, smaller "
              "ones a comparison sort. -1 always uses the comparison sort (UE "
              "Niagara.RadixSortThreshold).")
        .Range(-1, 16 * 1024 * 1024);

constinit CVar<bool> ParticlesRibbonTessellationVar =
    cvar::Var("render.particles.ribbon.tessellation", true)
        .Help("Splits ribbon segments by curvature and distance. Ribbons with a constant "
              "tessellation factor keep it (UE Niagara.Ribbon.Tessellation.Enabled).");

constinit CVar<int32> ParticlesRibbonMaxTessellationVar =
    cvar::Var("render.particles.ribbon.max_tessellation", 16)
        .Help("Splits per ribbon segment at most (UE Niagara.Ribbon.Tessellation.MaxInterp).")
        .Range(1, 256);

constinit CVar<float> ParticlesRibbonMinAngleVar =
    cvar::Var("render.particles.ribbon.min_angle", 15.0f)
        .Help("Ribbon segments that turn or twist by more than this angle in degrees are split. "
              "0 always splits to the maximum (UE Niagara.Ribbon.Tessellation.MinAngle, which is "
              "in radians).")
        .Range(0.0f, 180.0f);

constinit CVar<float> ParticlesRibbonMaxScreenErrorVar =
    cvar::Var("render.particles.ribbon.max_screen_error", 0.002f)
        .Help("Allowed distance between a ribbon and its curve as a fraction of the screen (UE "
              "Niagara.Ribbon.Tessellation.MaxErrorScreenPercentage).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ParticlesRibbonMinErrorVar =
    cvar::Var("render.particles.ribbon.min_error", 0.5f)
        .Help("Allowed distance between a ribbon and its curve in centimeters at any distance (UE "
              "Niagara.Ribbon.Tessellation.MinAbsoluteError).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> DistanceFieldsEnabledVar =
    cvar::Var("render.distance_fields.enabled", 1)
        .Help("Allow the renderer to keep mesh distance fields for the features that read them.")
        .Range(0, 1);

constinit CVar<int32> DistanceFieldsKeepSceneVar =
    cvar::Var("render.distance_fields.keep_scene", 0)
        .Help("Keep the scene distance fields even when no view needs them.")
        .Range(0, 1);

constinit CVar<int32> DistanceFieldsAtlasMaxDepthVar =
    cvar::Var("render.distance_fields.atlas_max_depth",
              static_cast<int32>(DistanceFieldSettings{}.atlasMaxDepth))
        .Help("Depth of the distance field atlas, in bricks, where streaming of finer mips stops "
              "(UE r.DistanceFields.BrickAtlasMaxSizeZ).")
        .Range(1, 256);

constinit CVar<int32> DistanceFieldsUploadLimitVar =
    cvar::Var("render.distance_fields.upload_limit_kb",
              static_cast<int32>(DistanceFieldSettings{}.uploadLimitBytes / 1024))
        .Help("Largest amount of streamed distance field data uploaded in one frame, in KiB (UE "
              "r.DistanceFields.TextureUploadLimitKBytes).")
        .Range(1, 1048576);

constinit CVar<int32> DistanceFieldsForceMipsVar =
    cvar::Var("render.distance_fields.force_mips", 0)
        .Help("Number of distance field mips every mesh loads, 0 decides by distance (UE "
              "r.DistanceFields.Debug.ForceNumMips).")
        .Range(0, 3);

constinit CVar<float> DistanceFieldsSurfaceExpandVar =
    cvar::Var("render.distance_fields.surface_expand", DistanceFieldSettings{}.surfaceExpand)
        .Help("How far distance field surfaces are pushed out, in voxels, so that rays do not "
              "miss surfaces between two voxels (UE r.DistanceFields.SurfaceBiasExpand).")
        .Range(0.0f, 8.0f);

constinit CVar<int32> DistanceFieldsVisualizeMonochromeVar =
    cvar::Var("render.distance_fields.visualize_monochrome", 0)
        .Help("Draw the mesh distance field visualization without a color per object (UE "
              "r.DistanceFields.Visualize.Monochrome).")
        .Range(0, 1);

constinit CVar<int32> PolyteEnabledVar =
    cvar::Var("render.polyte.enabled", 1)
        .Help("Draw meshes that have cooked Polyte data with Polyte. When it is off, or the device "
              "cannot run it, they are drawn with their fallback mesh (UE r.Nanite).")
        .Range(0, 1);

constinit CVar<int32> PolyteAllowMaskedVar =
    cvar::Var("render.polyte.allow_masked", 1)
        .Help("Allow masked materials on Polyte meshes. When it is off, instances that use a "
              "masked material are drawn with their fallback mesh unless the component forces "
              "Polyte (UE r.Nanite.AllowMaskedMaterials).")
        .Range(0, 1);

constinit CVar<int32> PolyteSkinnedVar =
    cvar::Var("render.polyte.skinned", 1)
        .Help("Draw skinned meshes that have cooked Polyte data with Polyte. When it is off they "
              "are drawn as regular skinned meshes (UE r.Nanite.AllowSkinnedMeshes).")
        .Range(0, 1);

constinit CVar<int32> PolyteMaterialOverridesVar =
    cvar::Var("render.polyte.material_overrides", 1)
        .Help("Draw Polyte meshes with the Polyte override material of their materials. When it is "
              "off they use the original materials (UE r.Nanite.MaterialOverrides).")
        .Range(0, 1);

constinit CVar<int32> PolyteStreamingPoolVar =
    cvar::Var("render.polyte.streaming.pool_mb",
              static_cast<int32>(PolyteSettings{}.streamingPoolMb))
        .Help("GPU memory in MiB for streamed Polyte pages. The root pages of every mesh are kept "
              "in addition to it (UE r.Nanite.Streaming.StreamingPoolSize).")
        .Range(1, 4095);

constinit CVar<int32> PolyteLoadAllPagesVar =
    cvar::Var("render.polyte.streaming.load_all_pages", 0)
        .Help("Load every page of the Polyte meshes instead of only the pages that the views ask "
              "for, up to the pool size. If this changes the picture, the difference comes from "
              "streaming.")
        .Range(0, 1);

constinit CVar<float> PolyteMaxPixelsPerEdgeVar =
    cvar::Var("render.polyte.max_pixels_per_edge", PolyteSettings{}.maxPixelsPerEdge)
        .Help("Triangle edge length in pixels that Polyte aims for. Smaller values keep more "
              "detail and draw more triangles (UE r.Nanite.MaxPixelsPerEdge). Radia cards "
              "always use 1.")
        .Range(0.05f, 64.0f);

constinit CVar<float> PolyteMinPixelsPerEdgeHardwareVar =
    cvar::Var("render.polyte.min_pixels_per_edge_hw", PolyteSettings{}.minPixelsPerEdgeHardware)
        .Help("Polyte clusters whose triangle edges are longer than this many pixels are drawn "
              "with the hardware rasterizer (UE r.Nanite.MinPixelsPerEdgeHW).")
        .Range(1.0f, 64.0f);

constinit CVar<int32> PolyteComputeRasterVar =
    cvar::Var("render.polyte.compute_raster", 1)
        .Help("Draw the Polyte clusters that have small triangles with a compute shader, in the "
              "views and in the virtual shadow maps. When it is off, the hardware rasterizer draws "
              "every cluster. The picture stays the same (UE r.Nanite.ComputeRasterization).")
        .Range(0, 1);

constinit CVar<int32> PolyteMaxNodesVar =
    cvar::Var("render.polyte.max_nodes", static_cast<int32>(PolyteSettings{}.maxNodes))
        .Help("Most hierarchy nodes that Polyte culling can hold in one frame. The list starts "
              "small and grows up to this size (UE r.Nanite.MaxNodes).")
        .Range(1024, 1 << 26);

constinit CVar<int32> PolyteMaxCandidateClustersVar =
    cvar::Var("render.polyte.max_candidate_clusters",
              static_cast<int32>(PolyteSettings{}.maxCandidateClusters))
        .Help("Most candidate clusters that Polyte culling can hold in one frame. The list starts "
              "small and grows up to this size (UE r.Nanite.MaxCandidateClusters).")
        .Range(1024, 1 << 26);

constinit CVar<int32> PolyteMaxVisibleClustersVar =
    cvar::Var("render.polyte.max_visible_clusters",
              static_cast<int32>(PolyteSettings{}.maxVisibleClusters))
        .Help("Most clusters that Polyte can draw in one frame. The list starts small and grows up "
              "to this size (UE r.Nanite.MaxVisibleClusters).")
        .Range(1024, (1 << 25) - 1);

constinit CVar<int32> PolyteMaxMaterialClustersVar =
    cvar::Var("render.polyte.max_material_clusters",
              static_cast<int32>(PolyteSettings{}.maxMaterialClusters))
        .Help("Most clusters that Polyte can draw in one frame with materials that set their own "
              "depth (masks, world position offset, pixel depth offset). A cluster counts once "
              "for each such material. The list starts small and grows up to this size.")
        .Range(1024, 1 << 26);

constinit CVar<int32> PolyteTessellationVar =
    cvar::Var("render.polyte.tessellation", 1)
        .Help("Divide the triangles of Polyte materials that use Displacement and move them. When "
              "it is off, these materials are drawn without displacement, and those that only "
              "displace use the ordinary raster, which does not count against "
              "render.polyte.max_patches (UE "
              "r.Nanite.Tessellation).")
        .Range(0, 1);

constinit CVar<float> PolyteDicingRateVar =
    cvar::Var("render.polyte.dicing_rate", PolyteSettings{}.dicingRate)
        .Help("Edge length of the triangles that displacement makes, in multiples of "
              "render.polyte.max_pixels_per_edge. Smaller values follow the displacement more "
              "closely and draw more triangles (UE r.Nanite.DicingRate).")
        .Range(0.25f, 64.0f);

constinit CVar<int32> PolyteMaxPatchesVar =
    cvar::Var("render.polyte.max_patches", static_cast<int32>(PolyteSettings{}.maxPatches))
        .Help("Most patches that Polyte displacement can hold in one pass. The list always has "
              "this size; surfaces that need more are split coarser (UE "
              "r.Nanite.MaxVisiblePatches).")
        .Range(1024, 1 << 25);

constinit CVar<int32> PolyteMaxMicroTrianglesVar =
    cvar::Var("render.polyte.max_micro_triangles",
              static_cast<int32>(PolyteSettings{}.maxMicroTriangles))
        .Help("Most triangles that Polyte displacement can make in one pass. The list always has "
              "this size; surfaces that need more are split coarser.")
        .Range(1024, 1 << 28);

constinit CVar<int32> PolyteDicingStatisticsVar =
    cvar::Var("render.polyte.dicing_statistics", 0)
        .Help(
            "Count how many of the triangles that displacement makes are hidden by other surfaces "
            "or cover no pixel, and report it in the Polyte view modes and the trace counters "
            "polyte.dicing.*. It costs GPU time and does not change the image.")
        .Range(0, 1);

constinit CVar<int32> PipelineHitchThresholdVar =
    cvar::Var("render.pipeline.hitch_threshold_ms", 20)
        .Help("Warn when creating a pipeline blocks the render lane for at least this many "
              "milliseconds. 0 turns the warning off.")
        .Range(0, 60'000);

constinit CVar<bool> PipelineReportVar =
    cvar::Var("render.pipeline.report", false)
        .Help("Write the pipelines created so far, the time they blocked the render lane and the "
              "slowest ones to the log once. Turn it off and on again to repeat.");

constinit CVar<bool> PipelinePrewarmVar =
    cvar::Var("render.pipeline_prewarm", PipelinePrewarmSettings{}.enabled)
        .Help("Create pipelines on worker threads before the objects that need them are first "
              "drawn (UE r.PSOPrecaching).");

constinit CVar<int32> PipelinePrewarmThreadsVar =
    cvar::Var("render.pipeline_prewarm.threads",
              static_cast<int32>(PipelinePrewarmSettings{}.threads))
        .Help("Number of threads that create pipelines. 0 uses three quarters of the hardware "
              "threads. Read when the first pipeline is requested (UE "
              "r.pso.PrecompileThreadPoolSize).")
        .Range(0, static_cast<int32>(PipelineCompiler::MaxThreads));

constinit CVar<bool> PipelinePrewarmRetryFailedVar =
    cvar::Var("render.pipeline_prewarm.retry_failed", PipelinePrewarmSettings{}.retryFailed)
        .Help("Forget the pipelines that could not be created once, so that they are tried "
              "again. Turn it off and on again to repeat.");

constinit CVar<bool> PipelinePrewarmEngineComputeVar =
    cvar::Var("render.pipeline_prewarm.engine_compute", PipelinePrewarmSettings{}.engineCompute)
        .Help("Create the compute pipelines of the engine and its plugins on worker threads when "
              "their shaders are opened.");

constinit CVar<int32> TransientAliasingVar =
    cvar::Var("render.graph.transient_aliasing", 1)
        .Help("Let render graph resources whose lifetimes do not overlap share memory on devices "
              "that support it (UE r.RDG.TransientAllocator).")
        .Range(0, 1);

constinit CVar<int32> VolumeLightmapMaxUploadVar =
    cvar::Var("render.volume_lightmap.max_upload_kib_per_frame",
              static_cast<int32>(DefaultVolumeLightmapMaxUploadKib))
        .Help("KiB of volume lightmap bricks uploaded to the GPU in one frame. A volume lights "
              "the scene once all of its bricks are uploaded.")
        .Range(64, 262144);

constinit CVar<float> VolumeLightmapSampleRadiusVar =
    cvar::Var("render.volume_lightmap.sample_radius_scale",
              VolumeLightmapSampleSettings{}.radiusScale)
        .Help("Radius of the spheres that show volume lightmap samples as a fraction of the size "
              "of their brick (UE r.VolumetricLightmap.VisualizationRadiusScale).")
        .Range(0.0001f, 1.0f);

constinit CVar<float> VolumeLightmapSampleMinScreenVar =
    cvar::Var("render.volume_lightmap.sample_min_screen_fraction",
              VolumeLightmapSampleSettings{}.minScreenFraction)
        .Help("Minimum screen size of the spheres that show volume lightmap samples (UE "
              "r.VolumetricLightmap.VisualizationMinScreenFraction).")
        .Range(0.0f, 0.1f);

constinit CVar<float> LightmapDensityIdealVar =
    cvar::Var("render.lightmap_density.ideal", LightmapDensitySettings{}.ideal)
        .Help("Lightmap texels per centimeter shown green in the Lightmap Density view mode (UE "
              "IdealLightMapDensity). Must be less than render.lightmap_density.max.")
        .Range(0.0f, 1000.0f);

constinit CVar<float> LightmapDensityMaxVar =
    cvar::Var("render.lightmap_density.max", LightmapDensitySettings{}.max)
        .Help("Lightmap texels per centimeter shown red in the Lightmap Density view mode (UE "
              "MaxLightMapDensity).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> ShadowQualityVar =
    cvar::Var("render.shadow.quality", 5)
        .Help("Shadow filter quality: 0 no dynamic shadows, 1 nearest texel, 2 bilinear, 3 3x3 "
              "PCF, 4 and 5 5x5 PCF (UE r.ShadowQuality).")
        .Range(0, 5);

constinit CVar<int32> PerObjectVar =
    cvar::Var("render.shadow.per_object", 1)
        .Help("Render the separate shadows of single objects from the directional light: inset "
              "shadows, self shadows, and objects without baked shadows under a stationary light "
              "(UE r.Shadow.PerObject).")
        .Range(0, 1);

constinit CVar<float> ObjectDepthBiasVar =
    cvar::Var("render.shadow.object.depth_bias", 10.0f)
        .Help("Constant depth bias of per-object directional shadows (UE "
              "r.Shadow.PerObjectDirectionalDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> ObjectSlopeScaleDepthBiasVar =
    cvar::Var("render.shadow.object.slope_scale_depth_bias", 3.0f)
        .Help("Slope scaled depth bias of per-object directional shadows (UE "
              "r.Shadow.PerObjectDirectionalSlopeDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> ObjectTransitionScaleVar =
    cvar::Var("render.shadow.object.transition_scale", 60.0f)
        .Help("Sharpness of the depth transition of per-object shadows; larger values make a "
              "smaller region (UE r.Shadow.TransitionScale).")
        .Range(0.001f, 10000.0f);

constinit CVar<float> ObjectCastDistanceScaleVar =
    cvar::Var("render.shadow.object.cast_distance_scale", 8.0f)
        .Help("Distance a per-object shadow reaches, as a multiple of the bounds radius (UE "
              "r.Shadow.PerObjectCastDistanceRadiusScale).")
        .Range(0.0f, 10000.0f);

constinit CVar<float> ObjectCastDistanceMinVar =
    cvar::Var("render.shadow.object.cast_distance_min", 32768.0f)
        .Help("Smallest distance in centimeters a per-object shadow reaches (UE "
              "r.Shadow.PerObjectCastDistanceMin).")
        .Range(0.0f, 1048576.0f);

constinit CVar<int32> ObjectMaxCountVar =
    cvar::Var("render.shadow.object.max_count", 64)
        .Help("Largest number of per-object shadows in a frame; the largest on screen are kept.")
        .Range(0, 1024);

constinit CVar<float> ObjectMaxStationaryDistanceVar =
    cvar::Var("render.shadow.object.max_stationary_distance", 8000.0f)
        .Help("Largest cascaded shadow distance in centimeters at which a stationary directional "
              "light still gives each object without baked shadows its own shadow (UE "
              "r.MaxCSMRadiusToAllowPerObjectShadows).")
        .Range(0.0f, 10000000.0f);

constinit CVar<float> ObjectPreshadowResolutionFactorVar =
    cvar::Var("render.shadow.object.preshadow_resolution_factor", 1.0f)
        .Help("Resolution of the static shadows an object receives, as a multiple of the "
              "resolution of its own shadow (UE r.Shadow.PreShadowResolutionFactor).")
        .Range(0.0f, 8.0f);

constinit CVar<int32> ObjectPreshadowFadeResolutionVar =
    cvar::Var("render.shadow.object.preshadow_fade_resolution", 16)
        .Help("Side in texels below which the static shadows an object receives fade out (UE "
              "r.Shadow.PreShadowFadeResolution).")
        .Range(1, 16384);

constinit CVar<int32> ObjectPreshadowMinResolutionVar =
    cvar::Var("render.shadow.object.preshadow_min_resolution", 8)
        .Help("Side in texels below which an object receives no static shadow (UE "
              "r.Shadow.MinPreShadowResolution).")
        .Range(1, 16384);

constinit CVar<float> UnbuiltDistanceVar =
    cvar::Var("render.shadow.unbuilt_distance", 200000.0f)
        .Help("Shadow distance in centimeters of a static or stationary directional light whose "
              "lighting is not built (UE r.Shadow.UnbuiltWholeSceneDynamicShadowRadius).")
        .Range(0.0f, 10000000.0f);

constinit CVar<int32> UnbuiltCascadesVar =
    cvar::Var("render.shadow.unbuilt_cascades", 4)
        .Help("Number of shadow cascades of a static or stationary directional light whose "
              "lighting is not built (UE r.Shadow.UnbuiltNumWholeSceneDynamicShadowCascades).")
        .Range(0, static_cast<int32>(MaxShadowCascades));

constinit CVar<int32> UnbuiltPreviewInGameVar =
    cvar::Var("render.shadow.unbuilt_preview_in_game", 1)
        .Help("Show dynamic shadows of static and stationary lights whose lighting is not built "
              "in the game as well as in the editor (UE r.Shadow.UnbuiltPreviewInGame).")
        .Range(0, 1);

constinit CVar<int32> CsmMaxCascadesVar =
    cvar::Var("render.shadow.csm.max_cascades", static_cast<int32>(MaxShadowCascades))
        .Help("Largest number of cascades of a directional light shadow (UE "
              "r.Shadow.CSM.MaxCascades).")
        .Range(1, static_cast<int32>(MaxShadowCascades));

constinit CVar<int32> CsmMaxResolutionVar =
    cvar::Var("render.shadow.csm.max_resolution", 2048)
        .Help("Largest side in texels of a shadow cascade (UE r.Shadow.MaxCSMResolution).")
        .Range(4, 16384);

constinit CVar<int32> MaxResolutionVar =
    cvar::Var("render.shadow.max_resolution", 2048)
        .Help("Largest side in texels of a point or spot light shadow (UE "
              "r.Shadow.MaxResolution).")
        .Range(4, 16384);

constinit CVar<int32> MinResolutionVar =
    cvar::Var("render.shadow.min_resolution", 32)
        .Help("Smallest side in texels of a point or spot light shadow (UE "
              "r.Shadow.MinResolution).")
        .Range(1, 16384);

constinit CVar<int32> FadeResolutionVar =
    cvar::Var("render.shadow.fade_resolution", 64)
        .Help("Side in texels below which point and spot light shadows fade out (UE "
              "r.Shadow.FadeResolution).")
        .Range(1, 16384);

constinit CVar<float> FadeExponentVar =
    cvar::Var("render.shadow.fade_exponent", 0.25f)
        .Help("Rate at which small point and spot light shadows fade out (UE "
              "r.Shadow.FadeExponent).")
        .Range(0.0f, 16.0f);

constinit CVar<float> CasterRadiusThresholdVar =
    cvar::Var("render.shadow.caster_radius_threshold", 0.01f)
        .Help("Objects that look smaller than this cast no shadow: bounding sphere radius divided "
              "by the distance to the camera. 0 keeps every object (UE r.Shadow.RadiusThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<float> DistanceScaleVar =
    cvar::Var("render.shadow.distance_scale", 1.0f)
        .Help("Scale of the directional light shadow distance (UE r.Shadow.DistanceScale).")
        .Range(0.0f, 2.0f);

constinit CVar<float> CsmTransitionScaleVar =
    cvar::Var("render.shadow.csm.transition_scale", 1.0f)
        .Help("Scale of the blend region between shadow cascades (UE "
              "r.Shadow.CSM.TransitionScale).")
        .Range(0.0f, 2.0f);

constinit CVar<float> TexelsPerPixelVar =
    cvar::Var("render.shadow.texels_per_pixel", 1.27324f)
        .Help("Shadow texels per screen pixel of per-object shadows (UE "
              "r.Shadow.TexelsPerPixel).")
        .Range(0.001f, 16.0f);

constinit CVar<float> TexelsPerPixelPointVar =
    cvar::Var("render.shadow.texels_per_pixel.point", 1.27324f)
        .Help("Shadow texels per screen pixel of point light shadows (UE "
              "r.Shadow.TexelsPerPixelPointlight).")
        .Range(0.001f, 16.0f);

constinit CVar<float> TexelsPerPixelSpotVar =
    cvar::Var("render.shadow.texels_per_pixel.spot", 2.0f * 1.27324f)
        .Help("Shadow texels per screen pixel of spot light shadows (UE "
              "r.Shadow.TexelsPerPixelSpotlight).")
        .Range(0.001f, 16.0f);

constinit CVar<float> CsmDepthBiasVar =
    cvar::Var("render.shadow.csm.depth_bias", 10.0f)
        .Help("Constant depth bias of shadow cascades (UE r.Shadow.CSMDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> CsmSlopeScaleDepthBiasVar =
    cvar::Var("render.shadow.csm.slope_scale_depth_bias", 3.0f)
        .Help("Slope scaled depth bias of shadow cascades (UE "
              "r.Shadow.CSMSlopeScaleDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> CsmReceiverBiasVar =
    cvar::Var("render.shadow.csm.receiver_bias", 0.9f)
        .Help("Receiver bias of shadow cascades (UE r.Shadow.CSMReceiverBias).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ShadowPolyteLodBiasVar =
    cvar::Var("render.shadow.polyte_lod_bias", 1.0f)
        .Help("Detail of Polyte meshes in shadows: each step doubles the allowed error in shadow "
              "map texels, 0 matches the main view (UE r.Shadow.NaniteLODBias).")
        .Range(-4.0f, 8.0f);

constinit CVar<float> SpotDepthBiasVar =
    cvar::Var("render.shadow.spot.depth_bias", 3.0f)
        .Help("Constant depth bias of spot light shadows (UE r.Shadow.SpotLightDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> SpotSlopeScaleDepthBiasVar =
    cvar::Var("render.shadow.spot.slope_scale_depth_bias", 3.0f)
        .Help("Slope scaled depth bias of spot light shadows (UE "
              "r.Shadow.SpotLightSlopeDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> SpotReceiverBiasVar =
    cvar::Var("render.shadow.spot.receiver_bias", 0.5f)
        .Help("Receiver bias of spot light shadows (UE r.Shadow.SpotLightReceiverBias).")
        .Range(0.0f, 1.0f);

constinit CVar<float> SpotTransitionScaleVar =
    cvar::Var("render.shadow.spot.transition_scale", 60.0f)
        .Help("Sharpness of the depth transition of point and spot light shadows; larger "
              "values make a smaller region (UE r.Shadow.SpotLightTransitionScale).")
        .Range(0.001f, 10000.0f);

constinit CVar<float> PointDepthBiasVar =
    cvar::Var("render.shadow.point.depth_bias", 0.02f)
        .Help("Depth bias of point light shadows in device depth (UE "
              "r.Shadow.PointLightDepthBias).")
        .Range(0.0f, 1.0f);

constinit CVar<float> PointSlopeScaleDepthBiasVar =
    cvar::Var("render.shadow.point.slope_scale_depth_bias", 3.0f)
        .Help("Slope scaled depth bias of point light shadows (UE "
              "r.Shadow.PointLightSlopeScaleDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<float> MaxSlopeScaleDepthBiasVar =
    cvar::Var("render.shadow.max_slope_scale_depth_bias", 1.0f)
        .Help("Largest slope that scales the shadow depth bias (UE "
              "r.Shadow.ShadowMaxSlopeScaleDepthBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> MaxLocalLightsVar =
    cvar::Var("render.shadow.max_local_lights", 64)
        .Help("Largest number of point and spot lights with shadows in a frame.")
        .Range(0, 1024);

constinit CVar<int32> AtlasMaxSizeVar =
    cvar::Var("render.shadow.atlas_max_size", 8192)
        .Help("Largest side in texels of the shadow atlas; the device limit can lower it.")
        .Range(256, 16384);

constinit cvar::BootCVar<int32> ReflectionCaptureMaxCountVar =
    cvar::Boot("render.reflection_capture.max_count",
               static_cast<int32>(DefaultMaxReflectionCaptures))
        .Help("Largest number of reflection captures a scene can use.")
        .Range(1, 341);

constinit cvar::BootCVar<int32> ReflectionCaptureResolutionVar =
    cvar::Boot("render.reflection_capture.resolution",
               static_cast<int32>(DefaultReflectionCaptureResolution))
        .Help("Side in texels of a reflection capture cubemap, rounded up to a power of two "
              "(UE r.ReflectionCaptureResolution).")
        .Range(16, 1024);

constinit CVar<int32> ReflectionCapturesPerFrameVar =
    cvar::Var("render.reflection_capture.captures_per_frame",
              static_cast<int32>(DefaultReflectionCapturesPerFrame))
        .Help("Reflection captures rendered per frame after the scene has loaded; 0 renders "
              "all of them at once.")
        .Range(0, 341);

constinit CVar<int32> ReflectionCaptureRuntimeModeVar =
    cvar::Var("render.reflection_capture.runtime_mode", 1)
        .Help("How captures marked as runtime captures update after the first capture; 0 renders "
              "them again all the time, oldest first, 1 only when they change or are refreshed "
              "(UE r.ReflectionCapture.Runtime.Mode).")
        .Range(0, 1);

constinit CVar<float> ReflectionCaptureFadeInTimeVar =
    cvar::Var("render.reflection_capture.fade_in_time", DefaultReflectionCaptureFadeInTime)
        .Help("Seconds over which a reflection capture rendered after the scene has loaded fades "
              "in; 0 shows it at once (UE r.ReflectionCapture.Runtime.FadeInTime).")
        .Range(0.0f, 60.0f);

constinit CVar<float> ReflectionCaptureSmoothBlendTimeVar =
    cvar::Var("render.reflection_capture.smooth_blend_time",
              DefaultReflectionCaptureSmoothBlendTime)
        .Help("Seconds over which a smooth refresh blends from the old reflection to the new one; "
              "0 switches at once (UE r.ReflectionCapture.Runtime.SmoothBlendTime).")
        .Range(0.0f, 60.0f);

constinit CVar<int32> RefractionBlurVar =
    cvar::Var("render.refraction.blur", 0)
        .Help("Blur what is seen through rough refractive materials by their roughness and the "
              "distance behind them (UE r.Refraction.Blur).")
        .Range(0, 1);

constinit CVar<float> RefractionBlurMaxScreenPercentVar =
    cvar::Var("render.refraction.blur_max_screen_percent",
              RoughRefractionSettings{}.maxScreenPercent)
        .Help("Largest standard deviation of the refraction blur, in percent of the view width "
              "(UE r.Refraction.Blur.MaxStandardDeviationInScreenRatio).")
        .Range(0.0f, 100.0f);

constinit CVar<int32> RefractionBlurTemporalVar =
    cvar::Var("render.refraction.blur_temporal_aa", 1)
        .Help("Filter the background of blurred refraction over time before it is blurred (UE "
              "r.Refraction.Blur.TemporalAA).")
        .Range(0, 1);

constinit CVar<float> RefractionBlurMaxLuminanceVar =
    cvar::Var("render.refraction.blur_max_luminance", RoughRefractionSettings{}.maxLuminance)
        .Help("Largest exposed color that goes into the refraction blur; lower values stop small "
              "bright spots from flickering (UE r.Refraction.Blur.MaxExposedLuminance).")
        .Range(0.001f, 65504.0f);

constinit CVar<float> RefractionBlurDitheringVar =
    cvar::Var("render.refraction.blur_dithering", RoughRefractionSettings{}.dithering)
        .Help("Noise added to the refraction lookup, as a factor of the blur width, to hide the "
              "texels of the blurred background (UE r.Refraction.Blur.DitheringScaleFactor).")
        .Range(0.0f, 4.0f);

constinit CVar<bool> LayeredRoughRefractionVar =
    cvar::Var("render.layered_surface.rough_refraction", LayeredRoughRefractionSettings{}.enabled)
        .Help("Blur the light that comes up through a rough top layer of a layered surface by the "
              "thickness and roughness of that layer; only deferred views with layered storage "
              "(UE r.Substrate.OpaqueMaterialRoughRefraction).");

constinit CVar<float> LayeredRoughRefractionBlurScaleVar =
    cvar::Var("render.layered_surface.rough_refraction.blur_scale",
              LayeredRoughRefractionSettings{}.blurScale)
        .Help("Scale of the variance of the layered surface rough refraction blur, 0 turns it off "
              "(UE r.Substrate.OpaqueMaterialRoughRefraction.BlurScale).")
        .Range(0.0f, 100.0f);

constinit CVar<bool> RoughDiffuseVar =
    cvar::Var("render.material.rough_diffuse", false)
        .Help("Light rough surfaces with a diffuse term that follows their roughness instead of "
              "Lambert, which flattens them and brightens their edges (UE r.Material.RoughDiffuse "
              "and r.Substrate.RoughDiffuse).");

constinit CVar<int32> SsrQualityVar =
    cvar::Var("render.ssr.quality", static_cast<int32>(DefaultScreenSpaceReflectionQuality))
        .Help("Highest screen space reflection quality, 0 turns it off (UE r.SSR.Quality).")
        .Range(0, 4);

constinit CVar<int32> SsrTemporalVar =
    cvar::Var("render.ssr.temporal", 0)
        .Help("Filter screen space reflections over time even in views with temporal "
              "anti-aliasing (UE r.SSR.Temporal).")
        .Range(0, 1);

constinit CVar<float> SsrForwardIntensityVar =
    cvar::Var("render.ssr.forward_intensity", -1.0f)
        .Help("Scale of screen space reflections in Forward+ views; 0 turns them off and a "
              "negative value keeps the post process intensity (UE "
              "r.Mobile.ScreenSpaceReflections.Intensity).")
        .Range(-1.0f, 1.0f);

constinit CVar<int32> RectLightAtlasMaxResolutionVar =
    cvar::Var("render.rect_light_atlas.max_resolution",
              static_cast<int32>(RectLightAtlasMaxResolution))
        .Help("Largest side in texels of the rect light source texture atlas (UE "
              "r.RectLightAtlas.MaxResolution).")
        .Range(128, static_cast<int32>(RectLightAtlasMaxResolution));

constinit CVar<int32> IesAtlasResolutionVar =
    cvar::Var("render.ies_atlas.resolution", static_cast<int32>(LightProfileAtlasResolution))
        .Help("Side in texels of an IES light profile (UE r.IESAtlas.Resolution).")
        .Range(static_cast<int32>(LightFunctionAtlasSlotResolution), 1024);

constinit CVar<int32> IesAtlasMaxProfileCountVar =
    cvar::Var("render.ies_atlas.max_profile_count",
              static_cast<int32>(LightProfileAtlasMaxProfiles))
        .Help("Largest number of IES light profiles in use (UE r.IESAtlas.MaxProfileCount).")
        .Range(0, 255);

constinit CVar<int32> LightFunctionAtlasVar =
    cvar::Var("render.light_function_atlas", 1)
        .Help("Draw light functions; 0 draws those lights without them (UE "
              "r.LightFunctionAtlas).")
        .Range(0, 1);

constinit CVar<int32> LightFunctionMaxLightCountVar =
    cvar::Var("render.light_function_atlas.max_light_count", -1)
        .Help("Largest number of lights that use a light function; -1 has no limit (UE "
              "r.LightFunctionAtlas.MaxLightCount).")
        .Range(-1, 65536);

} // namespace renderer_system_cvars_detail

namespace {

ShadowSettings ShadowSettingsFromCVars() noexcept {
    namespace cvars = renderer_system_cvars_detail;
    ShadowSettings settings;
    settings.quality = static_cast<uint32>(cvars::ShadowQualityVar.Get());
    settings.perObject = cvars::PerObjectVar.Get() != 0;
    settings.objectDepthBias = cvars::ObjectDepthBiasVar.Get();
    settings.objectSlopeScaleDepthBias = cvars::ObjectSlopeScaleDepthBiasVar.Get();
    settings.objectTransitionScale = cvars::ObjectTransitionScaleVar.Get();
    settings.objectCastDistanceScale = cvars::ObjectCastDistanceScaleVar.Get();
    settings.objectCastDistanceMin = cvars::ObjectCastDistanceMinVar.Get();
    settings.maxObjects = static_cast<uint32>(cvars::ObjectMaxCountVar.Get());
    settings.objectMaxStationaryDistance = cvars::ObjectMaxStationaryDistanceVar.Get();
    settings.objectPreshadowResolutionFactor = cvars::ObjectPreshadowResolutionFactorVar.Get();
    settings.objectPreshadowFadeResolution =
        static_cast<uint32>(cvars::ObjectPreshadowFadeResolutionVar.Get());
    settings.objectPreshadowMinResolution =
        static_cast<uint32>(cvars::ObjectPreshadowMinResolutionVar.Get());
    settings.csmMaxCascades = static_cast<uint32>(cvars::CsmMaxCascadesVar.Get());
    settings.csmResolution = static_cast<uint32>(cvars::CsmMaxResolutionVar.Get());
    settings.maxResolution = static_cast<uint32>(cvars::MaxResolutionVar.Get());
    settings.minResolution = static_cast<uint32>(cvars::MinResolutionVar.Get());
    settings.fadeResolution = static_cast<uint32>(cvars::FadeResolutionVar.Get());
    settings.fadeExponent = cvars::FadeExponentVar.Get();
    settings.casterRadiusThreshold = cvars::CasterRadiusThresholdVar.Get();
    settings.distanceScale = cvars::DistanceScaleVar.Get();
    settings.csmTransitionScale = cvars::CsmTransitionScaleVar.Get();
    settings.texelsPerPixel = cvars::TexelsPerPixelVar.Get();
    settings.texelsPerPixelPoint = cvars::TexelsPerPixelPointVar.Get();
    settings.texelsPerPixelSpot = cvars::TexelsPerPixelSpotVar.Get();
    settings.csmDepthBias = cvars::CsmDepthBiasVar.Get();
    settings.csmSlopeScaleDepthBias = cvars::CsmSlopeScaleDepthBiasVar.Get();
    settings.csmReceiverBias = cvars::CsmReceiverBiasVar.Get();
    settings.spotDepthBias = cvars::SpotDepthBiasVar.Get();
    settings.spotSlopeScaleDepthBias = cvars::SpotSlopeScaleDepthBiasVar.Get();
    settings.spotReceiverBias = cvars::SpotReceiverBiasVar.Get();
    settings.transitionScale = cvars::SpotTransitionScaleVar.Get();
    settings.pointDepthBias = cvars::PointDepthBiasVar.Get();
    settings.pointSlopeScaleDepthBias = cvars::PointSlopeScaleDepthBiasVar.Get();
    settings.maxSlopeScaleDepthBias = cvars::MaxSlopeScaleDepthBiasVar.Get();
    settings.maxLocalLights = static_cast<uint32>(cvars::MaxLocalLightsVar.Get());
    settings.atlasMaxSize = static_cast<uint32>(cvars::AtlasMaxSizeVar.Get());
    settings.polyteLodBias = cvars::ShadowPolyteLodBiasVar.Get();
    settings.cache = ShadowCacheSettingsFromCVars();
    settings.idleMovables = IdleMovableShadowSettingsFromCVars();
    settings.unbuilt.distance = cvars::UnbuiltDistanceVar.Get();
    settings.unbuilt.cascades = static_cast<uint32>(cvars::UnbuiltCascadesVar.Get());
    settings.unbuilt.previewInGame = cvars::UnbuiltPreviewInGameVar.Get() != 0;
    settings.atmosphereSampleLightShadowmap = SkyAtmosphereSampleLightShadowmapSetting();
    return settings;
}

LocalLightAtlasSettings LocalLightAtlasSettingsFromCVars() noexcept {
    namespace cvars = renderer_system_cvars_detail;
    LocalLightAtlasSettings settings;
    settings.rectLightMaxResolution =
        static_cast<uint32>(cvars::RectLightAtlasMaxResolutionVar.Get());
    settings.profileResolution = static_cast<uint32>(cvars::IesAtlasResolutionVar.Get());
    settings.maxProfiles = static_cast<uint32>(cvars::IesAtlasMaxProfileCountVar.Get());
    settings.lightFunctions = cvars::LightFunctionAtlasVar.Get() != 0;
    settings.maxLightFunctionLights = cvars::LightFunctionMaxLightCountVar.Get();
    return settings;
}

} // namespace

Result<void> RegisterRendererSystemCVars(config::ConfigContext& context) noexcept {
    namespace cvars = renderer_system_cvars_detail;
    if (auto registered = RegisterGlobalDistanceFieldCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterRadiaCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterRaySceneCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterIdleMovableShadowCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterRayShadowCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterVirtualShadowCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterRayTracedGiCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterPathTracingCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterVirtualTextureCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterIndirectQualityCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterShadowQualityCVars(context); !registered) {
        return registered;
    }

    return context.Register(
        cvars::OcclusionVar, cvars::ShadowQualityVar, cvars::PerObjectVar,
        cvars::ObjectDepthBiasVar, cvars::ObjectSlopeScaleDepthBiasVar,
        cvars::ObjectTransitionScaleVar, cvars::ObjectCastDistanceScaleVar,
        cvars::ObjectCastDistanceMinVar, cvars::ObjectMaxCountVar,
        cvars::ObjectMaxStationaryDistanceVar, cvars::ObjectPreshadowResolutionFactorVar,
        cvars::ObjectPreshadowFadeResolutionVar, cvars::ObjectPreshadowMinResolutionVar,
        cvars::UnbuiltDistanceVar, cvars::UnbuiltCascadesVar, cvars::UnbuiltPreviewInGameVar,
        cvars::CsmMaxCascadesVar, cvars::CsmMaxResolutionVar, cvars::MaxResolutionVar,
        cvars::MinResolutionVar, cvars::FadeResolutionVar, cvars::FadeExponentVar,
        cvars::DistanceScaleVar, cvars::CsmTransitionScaleVar, cvars::TexelsPerPixelVar,
        cvars::TexelsPerPixelPointVar, cvars::TexelsPerPixelSpotVar, cvars::CsmDepthBiasVar,
        cvars::CsmSlopeScaleDepthBiasVar, cvars::CsmReceiverBiasVar, cvars::ShadowPolyteLodBiasVar,
        cvars::CasterRadiusThresholdVar, cvars::SpotDepthBiasVar, cvars::SpotSlopeScaleDepthBiasVar,
        cvars::SpotReceiverBiasVar, cvars::SpotTransitionScaleVar, cvars::PointDepthBiasVar,
        cvars::PointSlopeScaleDepthBiasVar, cvars::MaxSlopeScaleDepthBiasVar,
        cvars::MaxLocalLightsVar, cvars::AtlasMaxSizeVar, cvars::ReflectionCaptureMaxCountVar,
        cvars::ReflectionCaptureResolutionVar, cvars::ReflectionCapturesPerFrameVar,
        cvars::ReflectionCaptureRuntimeModeVar, cvars::ReflectionCaptureFadeInTimeVar,
        cvars::ReflectionCaptureSmoothBlendTimeVar, cvars::RefractionBlurVar,
        cvars::RefractionBlurMaxScreenPercentVar, cvars::RefractionBlurTemporalVar,
        cvars::RefractionBlurMaxLuminanceVar, cvars::RefractionBlurDitheringVar,
        cvars::LayeredRoughRefractionVar, cvars::LayeredRoughRefractionBlurScaleVar,
        cvars::RoughDiffuseVar, cvars::SsrQualityVar, cvars::SsrTemporalVar,
        cvars::SsrForwardIntensityVar, cvars::RectLightAtlasMaxResolutionVar,
        cvars::IesAtlasResolutionVar, cvars::IesAtlasMaxProfileCountVar,
        cvars::LightFunctionAtlasVar, cvars::LightFunctionMaxLightCountVar,
        cvars::LightMinScreenRadiusVar, cvars::LightMaxDrawDistanceScaleVar,
        cvars::ViewDistanceScaleVar, cvars::ParticlesMaxValuesVar,
        cvars::ParticlesRadixSortThresholdVar, cvars::ParticlesRibbonTessellationVar,
        cvars::ParticlesRibbonMaxTessellationVar, cvars::ParticlesRibbonMinAngleVar,
        cvars::ParticlesRibbonMaxScreenErrorVar, cvars::ParticlesRibbonMinErrorVar,
        cvars::DistanceFieldsEnabledVar, cvars::DistanceFieldsKeepSceneVar,
        cvars::DistanceFieldsAtlasMaxDepthVar, cvars::DistanceFieldsUploadLimitVar,
        cvars::DistanceFieldsForceMipsVar, cvars::DistanceFieldsSurfaceExpandVar,
        cvars::DistanceFieldsVisualizeMonochromeVar, cvars::PolyteEnabledVar,
        cvars::PolyteAllowMaskedVar, cvars::PolyteStreamingPoolVar, cvars::PolyteLoadAllPagesVar,
        cvars::PolyteMaxPixelsPerEdgeVar, cvars::PolyteMinPixelsPerEdgeHardwareVar,
        cvars::PolyteComputeRasterVar, cvars::PolyteMaxNodesVar,
        cvars::PolyteMaxCandidateClustersVar, cvars::PolyteMaxVisibleClustersVar,
        cvars::PolyteMaxMaterialClustersVar, cvars::PolyteSkinnedVar,
        cvars::PolyteMaterialOverridesVar, cvars::PolyteTessellationVar, cvars::PolyteDicingRateVar,
        cvars::PolyteMaxPatchesVar, cvars::PolyteMaxMicroTrianglesVar,
        cvars::PolyteDicingStatisticsVar, cvars::PipelineHitchThresholdVar,
        cvars::PipelineReportVar, cvars::PipelinePrewarmVar, cvars::PipelinePrewarmThreadsVar,
        cvars::PipelinePrewarmRetryFailedVar, cvars::PipelinePrewarmEngineComputeVar,
        cvars::TransientAliasingVar, cvars::VolumeLightmapMaxUploadVar,
        cvars::VolumeLightmapSampleRadiusVar, cvars::VolumeLightmapSampleMinScreenVar,
        cvars::LightmapDensityIdealVar, cvars::LightmapDensityMaxVar);
}

RendererSystemSettings RendererSystemSettingsFromCVars() noexcept {
    namespace cvars = renderer_system_cvars_detail;
    RendererSystemSettings settings;
    settings.shadows = ShadowSettingsFromCVars();
    settings.occlusion = cvars::OcclusionVar.Get() != 0;
    settings.contactShadows = LightGridSettingsFromCVars().contactShadows;
    settings.volumetricFog = VolumetricFogSettingsFromCVars();
    settings.localFogVolume = LocalFogVolumeSettingsFromCVars();
    settings.lightShaft = LightShaftSettingsFromCVars();
    settings.roughRefraction.blur = cvars::RefractionBlurVar.Get() != 0;
    settings.roughRefraction.maxScreenPercent = cvars::RefractionBlurMaxScreenPercentVar.Get();
    settings.roughRefraction.temporalAntiAliasing = cvars::RefractionBlurTemporalVar.Get() != 0;
    settings.roughRefraction.maxLuminance = cvars::RefractionBlurMaxLuminanceVar.Get();
    settings.roughRefraction.dithering = cvars::RefractionBlurDitheringVar.Get();
    settings.layeredRoughRefraction.enabled = cvars::LayeredRoughRefractionVar.Get();
    settings.layeredRoughRefraction.blurScale = cvars::LayeredRoughRefractionBlurScaleVar.Get();
    settings.roughDiffuse = cvars::RoughDiffuseVar.Get();
    settings.heterogeneousVolume = HeterogeneousVolumeSettingsFromCVars();
    settings.translucencyLightingVolume = TranslucencyLightingVolumeSettingsFromCVars();
    settings.debugPrint = DebugPrintSettingsFromCVars();
    settings.skyLightTimeSlice = SkyLightTimeSliceSettingsFromCVars();
    settings.voxelConeTracing = VoxelConeTracingSettingsFromCVars();
    settings.reflectionCapturesPerFrame =
        static_cast<uint32>(cvars::ReflectionCapturesPerFrameVar.Get());
    settings.reflectionCaptureUpdate.continuous = cvars::ReflectionCaptureRuntimeModeVar.Get() == 0;
    settings.reflectionCaptureUpdate.fadeInTime = cvars::ReflectionCaptureFadeInTimeVar.Get();
    settings.reflectionCaptureUpdate.smoothBlendTime =
        cvars::ReflectionCaptureSmoothBlendTimeVar.Get();
    settings.screenSpaceReflectionQuality = static_cast<uint32>(cvars::SsrQualityVar.Get());
    settings.screenSpaceReflectionTemporal = cvars::SsrTemporalVar.Get() != 0;
    settings.forwardScreenSpaceReflectionIntensity = cvars::SsrForwardIntensityVar.Get();
    settings.lightAtlases = LocalLightAtlasSettingsFromCVars();
    settings.lightDistance.minScreenRadius = cvars::LightMinScreenRadiusVar.Get();
    settings.lightDistance.maxDrawDistanceScale = cvars::LightMaxDrawDistanceScaleVar.Get();
    settings.viewDistanceScale = cvars::ViewDistanceScaleVar.Get();
    settings.particles.maxValues = static_cast<uint32>(cvars::ParticlesMaxValuesVar.Get());
    settings.particles.radixSortThreshold = cvars::ParticlesRadixSortThresholdVar.Get();
    settings.particles.ribbonTessellation = cvars::ParticlesRibbonTessellationVar.Get();
    settings.particles.ribbonMaxTessellation =
        static_cast<uint32>(cvars::ParticlesRibbonMaxTessellationVar.Get());
    settings.particles.ribbonMinAngle =
        cvars::ParticlesRibbonMinAngleVar.Get() * (math::Pi<float> / 180.0f);
    settings.particles.ribbonMaxScreenError = cvars::ParticlesRibbonMaxScreenErrorVar.Get();
    settings.particles.ribbonMinError = cvars::ParticlesRibbonMinErrorVar.Get();
    settings.polyte.enabled = cvars::PolyteEnabledVar.Get() != 0;
    settings.polyte.allowMasked = cvars::PolyteAllowMaskedVar.Get() != 0;
    settings.polyte.allowSkinned = cvars::PolyteSkinnedVar.Get() != 0;
    settings.polyte.materialOverrides = cvars::PolyteMaterialOverridesVar.Get() != 0;
    settings.polyte.streamingPoolMb = static_cast<uint32>(cvars::PolyteStreamingPoolVar.Get());
    settings.polyte.loadAllPages = cvars::PolyteLoadAllPagesVar.Get() != 0;
    settings.polyte.maxPixelsPerEdge = cvars::PolyteMaxPixelsPerEdgeVar.Get();
    settings.polyte.minPixelsPerEdgeHardware = cvars::PolyteMinPixelsPerEdgeHardwareVar.Get();
    settings.polyte.computeRaster = cvars::PolyteComputeRasterVar.Get() != 0;
    settings.polyte.maxNodes = static_cast<uint32>(cvars::PolyteMaxNodesVar.Get());
    settings.polyte.maxCandidateClusters =
        static_cast<uint32>(cvars::PolyteMaxCandidateClustersVar.Get());
    settings.polyte.maxVisibleClusters =
        static_cast<uint32>(cvars::PolyteMaxVisibleClustersVar.Get());
    settings.polyte.maxMaterialClusters =
        static_cast<uint32>(cvars::PolyteMaxMaterialClustersVar.Get());
    settings.polyte.tessellation = cvars::PolyteTessellationVar.Get() != 0;
    settings.polyte.dicingRate = cvars::PolyteDicingRateVar.Get();
    settings.polyte.maxPatches = static_cast<uint32>(cvars::PolyteMaxPatchesVar.Get());
    settings.polyte.maxMicroTriangles =
        static_cast<uint32>(cvars::PolyteMaxMicroTrianglesVar.Get());
    settings.polyte.dicingStatistics = cvars::PolyteDicingStatisticsVar.Get() != 0;
    settings.distanceFields.enabled = cvars::DistanceFieldsEnabledVar.Get() != 0;
    settings.distanceFields.keepScene = cvars::DistanceFieldsKeepSceneVar.Get() != 0;
    settings.distanceFields.atlasMaxDepth =
        static_cast<uint32>(cvars::DistanceFieldsAtlasMaxDepthVar.Get());
    settings.distanceFields.uploadLimitBytes =
        static_cast<uint64>(cvars::DistanceFieldsUploadLimitVar.Get()) * 1024;
    settings.distanceFields.forceMips =
        static_cast<uint32>(cvars::DistanceFieldsForceMipsVar.Get());
    settings.distanceFields.surfaceExpand = cvars::DistanceFieldsSurfaceExpandVar.Get();
    settings.distanceFields.visualizeMonochrome =
        cvars::DistanceFieldsVisualizeMonochromeVar.Get() != 0;
    settings.distanceFields.global = GlobalDistanceFieldSettingsFromCVars();
    settings.radia = RadiaSettingsFromCVars();
    settings.rayScene = RaySceneSettingsFromCVars();
    settings.rayShadows = RayShadowSettingsFromCVars();
    settings.virtualShadows = VirtualShadowSettingsFromCVars();
    settings.rayTracedGi = RayTracedGiSettingsFromCVars();
    settings.pathTracing = PathTracingSystemSettingsFromCVars();
    settings.virtualTexture = VirtualTextureSettingsFromCVars();
    settings.transientAliasing = cvars::TransientAliasingVar.Get() != 0;
    settings.pipelineCreation.hitchThresholdMs =
        static_cast<uint32>(cvars::PipelineHitchThresholdVar.Get());
    settings.pipelineCreation.report = cvars::PipelineReportVar.Get();
    settings.pipelinePrewarm.enabled = cvars::PipelinePrewarmVar.Get();
    settings.pipelinePrewarm.threads = static_cast<uint32>(cvars::PipelinePrewarmThreadsVar.Get());
    settings.pipelinePrewarm.retryFailed = cvars::PipelinePrewarmRetryFailedVar.Get();
    settings.pipelinePrewarm.engineCompute = cvars::PipelinePrewarmEngineComputeVar.Get();
    settings.lightmapDensity.ideal = cvars::LightmapDensityIdealVar.Get();
    settings.lightmapDensity.max = cvars::LightmapDensityMaxVar.Get();
    settings.volumeLightmapMaxUploadKib =
        static_cast<uint32>(cvars::VolumeLightmapMaxUploadVar.Get());
    settings.volumeLightmapSamples.radiusScale = cvars::VolumeLightmapSampleRadiusVar.Get();
    settings.volumeLightmapSamples.minScreenFraction =
        cvars::VolumeLightmapSampleMinScreenVar.Get();
    return settings;
}

RendererStartupSettings RendererStartupSettingsFromCVars() noexcept {
    namespace cvars = renderer_system_cvars_detail;
    RendererStartupSettings settings;
    settings.gpuSceneCapacity = GpuSceneMaxInstancesSetting();
    settings.lightGrid = LightGridSettingsFromCVars();
    settings.supportPrimitiveAlphaHoldout = SupportPrimitiveAlphaHoldoutSetting();
    settings.maxReflectionCaptures = static_cast<uint32>(cvars::ReflectionCaptureMaxCountVar.Get());
    settings.reflectionCaptureResolution =
        static_cast<uint32>(cvars::ReflectionCaptureResolutionVar.Get());
    settings.depthPrepass = DepthPrepassSetting();
    settings.dbufferDecals = DBufferDecalsSetting();
    settings.layeredSurfaceStorage = LayeredSurfaceStorageSetting();
    settings.toonProfileResolution = ToonProfileResolutionSetting();
    settings.specularProfileResolution = SpecularProfileResolutionSetting();
    settings.toonUnifiedDiffuse = ToonUnifiedDiffuseSetting();
    settings.toonReflectionQuantization = ToonReflectionQuantizationSetting();
    settings.msaaSampleCount = MsaaCountSetting();
    return settings;
}

void ApplyRendererStartupSettings(const RendererStartupSettings& settings, RendererDesc& desc,
                                  RendererGpuDesc& gpuDesc) noexcept {
    desc.gpuSceneCapacity = settings.gpuSceneCapacity;
    desc.lightGrid = settings.lightGrid;
    desc.supportPrimitiveAlphaHoldout = settings.supportPrimitiveAlphaHoldout;
    desc.maxReflectionCaptures = settings.maxReflectionCaptures;
    desc.reflectionCaptureResolution = settings.reflectionCaptureResolution;
    gpuDesc.depthPrepass = settings.depthPrepass;
    gpuDesc.dbufferDecals = settings.dbufferDecals;
    gpuDesc.layeredSurfaceStorage = settings.layeredSurfaceStorage;
    gpuDesc.toonProfileResolution = settings.toonProfileResolution;
    gpuDesc.specularProfileResolution = settings.specularProfileResolution;
    gpuDesc.toonUnifiedDiffuse = settings.toonUnifiedDiffuse;
    gpuDesc.toonReflectionQuantization = settings.toonReflectionQuantization;
    gpuDesc.msaaSampleCount = settings.msaaSampleCount;
    gpuDesc.clearCoatBottomNormal = settings.project.clearCoatBottomNormal;
    gpuDesc.irisNormal = settings.project.irisNormal;
    gpuDesc.forwardScreenSpaceReflections = settings.project.forwardScreenSpaceReflections;
    gpuDesc.meshDistanceFieldsCooked = settings.meshDistanceFieldsCooked;
}

} // namespace rocks::render
