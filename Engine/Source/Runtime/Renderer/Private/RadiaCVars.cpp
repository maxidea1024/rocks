#include "RadiaCVars.h"

#include <Config/CVar.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RendererSettings.h>

#include "RadiaOcclusionCVars.h"
#include "RadiaProbeCVars.h"
#include "RadiaRayTracingCVars.h"
#include "RadiaReflectionCVars.h"
#include "RadiaTranslucencyCVars.h"
#include "RadiaWorldProbeCVars.h"

// Radia 장면 설정이다(Docs/Design/Renderer 37.5f절 3.5 — UE r.LumenScene.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace radia_cvars_detail {

constexpr RadiaSettings Defaults;

constinit CVar<bool> EnabledVar =
    cvar::Var("render.radia.enabled", Defaults.enabled)
        .Help("Let views use Radia. Off leaves views that ask for it without dynamic global "
              "illumination (UE r.Lumen.DiffuseIndirect.Allow).");

constinit CVar<bool> KeepSceneVar =
    cvar::Var("render.radia.keep_scene", Defaults.keepScene)
        .Help("Keep the Radia scene and its surface cache even when no view uses Radia.");

constinit CVar<bool> FastCameraVar =
    cvar::Var("render.radia.fast_camera", Defaults.fastCamera)
        .Help("Tune the surface cache for a fast camera: lower resolution and more captures "
              "in one frame (UE r.LumenScene.FastCameraMode).");

constinit CVar<float> MinSizeVar =
    cvar::Var("render.radia.mesh_cards.min_size", Defaults.minCardSize)
        .Help("Meshes and cards whose face is smaller than this size, in centimeters, are "
              "left out of the Radia scene (UE r.LumenScene.SurfaceCache.MeshCardsMinSize).")
        .Range(0.0f, 100000.0f);

constinit CVar<int32> AtlasSizeVar =
    cvar::Var("render.radia.surface_cache.atlas_size", static_cast<int32>(Defaults.atlasSize))
        .Help("Size of the surface cache atlas in texels along each axis (UE "
              "r.LumenScene.SurfaceCache.AtlasSize).")
        .Range(128, 8192);

constinit CVar<int32> CapturesPerFrameVar =
    cvar::Var("render.radia.surface_cache.captures_per_frame",
              static_cast<int32>(Defaults.capturesPerFrame))
        .Help("Surface cache pages captured in one frame (UE "
              "r.LumenScene.SurfaceCache.CardCapturesPerFrame).")
        .Range(1, 65536);

constinit CVar<float> CaptureFactorVar =
    cvar::Var("render.radia.surface_cache.capture_factor", Defaults.captureFactor)
        .Help("How many times smaller than the surface cache atlas the area captured in one "
              "frame can be (UE r.LumenScene.SurfaceCache.CardCaptureFactor).")
        .Range(1.0f, 1024.0f);

constinit CVar<float> CaptureMarginVar =
    cvar::Var("render.radia.surface_cache.capture_margin", Defaults.captureMargin)
        .Help("Distance in centimeters beyond the global distance field where cards are "
              "still placed (UE r.LumenScene.SurfaceCache.CardCaptureMargin).")
        .Range(0.0f, 1000000.0f);

constinit CVar<float> TerrainMarginVar =
    cvar::Var("render.radia.surface_cache.terrain_margin", Defaults.terrainMargin)
        .Help("Centimeters added around the box of a terrain component to make its card. A change "
              "captures every card again (UE "
              "r.Lumen.SurfaceCache.HeightfieldCaptureMargin).")
        .Range(0.0f, 10000.0f);

constinit CVar<int32> RemovesPerFrameVar =
    cvar::Var("render.radia.surface_cache.removes_per_frame",
              static_cast<int32>(Defaults.removesPerFrame))
        .Help("Instances whose cards are removed in one frame (UE "
              "r.LumenScene.SurfaceCache.RemovesPerFrame).")
        .Range(1, 1048576);

constinit CVar<float> RefreshFractionVar =
    cvar::Var("render.radia.surface_cache.refresh_fraction", Defaults.refreshFraction)
        .Help("Fraction of the capture budget that captures the oldest pages again to pick "
              "up material animation (UE "
              "r.LumenScene.SurfaceCache.CardCaptureRefreshFraction).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> InvalidationVar =
    cvar::Var("render.radia.surface_cache.invalidation", Defaults.invalidation)
        .Help("Capture instances again right after their materials change (UE "
              "r.LumenScene.SurfaceCache.CardCaptureEnableInvalidation).");

constinit CVar<float> TexelDensityScaleVar =
    cvar::Var("render.radia.surface_cache.texel_density_scale", Defaults.texelDensityScale)
        .Help("Card resolution is this value times the card size divided by the distance to "
              "the camera (UE r.LumenScene.SurfaceCache.CardTexelDensityScale).")
        .Range(0.0f, 100000.0f);

constinit CVar<float> MaxTexelDensityVar =
    cvar::Var("render.radia.surface_cache.max_texel_density", Defaults.maxTexelDensity)
        .Help("Largest number of surface cache texels for one centimeter of a card (UE "
              "r.LumenScene.SurfaceCache.CardMaxTexelDensity).")
        .Range(0.0001f, 100.0f);

constinit CVar<int32> MinResolutionVar = cvar::Var("render.radia.surface_cache.min_resolution",
                                                   static_cast<int32>(Defaults.minResolution))
                                             .Help("Cards with a lower resolution are hidden (UE "
                                                   "r.LumenScene.SurfaceCache.CardMinResolution).")
                                             .Range(1, 1024);

constinit CVar<int32> OrthographicMinResolutionVar =
    cvar::Var("render.radia.surface_cache.orthographic_min_resolution",
              static_cast<int32>(Defaults.orthographicMinResolution))
        .Help("Replaces the minimum card resolution when a view is orthographic. 0 keeps it "
              "(UE r.Lumen.Ortho.LumenSceneMinCardResolution).")
        .Range(0, 1024);

constinit CVar<int32> MaxResolutionVar =
    cvar::Var("render.radia.surface_cache.max_resolution",
              static_cast<int32>(Defaults.maxResolution))
        .Help("Highest card resolution (UE r.LumenScene.SurfaceCache.CardMaxResolution).")
        .Range(8, 2048);

constinit CVar<int32> FixedResolutionVar =
    cvar::Var("render.radia.surface_cache.fixed_resolution",
              static_cast<int32>(Defaults.fixedResolution))
        .Help("Gives every card this resolution. 0 uses the distance (UE "
              "r.LumenScene.SurfaceCache.CardFixedDebugResolution).")
        .Range(0, 2048);

constinit CVar<int32> KeepUnusedFramesVar =
    cvar::Var("render.radia.surface_cache.keep_unused_frames",
              static_cast<int32>(Defaults.keepUnusedFrames))
        .Help("Frames an unused high resolution page stays in the surface cache (UE "
              "r.LumenScene.SurfaceCache.NumFramesToKeepUnusedPages).")
        .Range(1, 65536);

constinit CVar<bool> RecaptureEveryFrameVar =
    cvar::Var("render.radia.surface_cache.recapture_every_frame", Defaults.recaptureEveryFrame)
        .Help("Drop the surface cache and capture it again every frame, for debugging (UE "
              "r.LumenScene.SurfaceCache.RecaptureEveryFrame).");

constinit CVar<bool> FreezeVar = cvar::Var("render.radia.surface_cache.freeze", Defaults.freeze)
                                     .Help("Stop placing, removing and capturing cards (UE "
                                           "r.LumenScene.SurfaceCache.Freeze).");

constinit CVar<int32> DilationVar =
    cvar::Var("render.radia.surface_cache.dilation", static_cast<int32>(Defaults.dilation))
        .Help(
            "Fills surface cache texels without a surface from their neighbors: 0 = off, 1 = only "
            "meshes that are mostly two sided, 2 = every mesh. A change captures every card again "
            "(UE r.LumenScene.SurfaceCache.DilationMode).")
        .Range(0, 2);

constinit CVar<float> CachedExposureVar =
    cvar::Var("render.radia.cached_exposure", Defaults.cachedExposure)
        .Help("Fixed exposure, in EV, applied to the light stored in the surface cache. A change "
              "captures every card again (UE r.EyeAdaptation.CachedLightingPreExposure).")
        .Range(-16.0f, 16.0f);

constinit CVar<bool> DirectLightingVar =
    cvar::Var("render.radia.direct_lighting", Defaults.lighting.direct)
        .Help(
            "Light the surface cache with the lights of the scene. Off leaves only emissive light "
            "(UE r.LumenScene.DirectLighting).");

constinit CVar<float> DirectUpdateFactorVar =
    cvar::Var("render.radia.direct_lighting.update_factor", Defaults.lighting.directUpdateFactor)
        .Help("How many times smaller than the surface cache atlas the area lit again in one frame "
              "is (UE r.LumenScene.DirectLighting.UpdateFactor).")
        .Range(1.0f, 1024.0f);

constinit CVar<float> ShadowBiasVar =
    cvar::Var("render.radia.direct_lighting.shadow_bias", Defaults.lighting.shadowBias)
        .Help("Distance between a surface and the start of its shadow rays, in half voxels of the "
              "global distance field (UE "
              "r.LumenScene.DirectLighting.GlobalSDF.ShadowRayBias).")
        .Range(0.0f, 100.0f);

constinit CVar<bool> MeshDistanceFieldsVar =
    cvar::Var("render.radia.direct_lighting.mesh_distance_fields",
              Defaults.lighting.meshDistanceFields)
        .Help("Trace the shadows of directional lights against the distance field of each mesh. "
              "Off traces only the coarser global distance field (UE "
              "r.LumenScene.DirectLighting.OffscreenShadowing.TraceMeshSDFs).");

constinit CVar<float> MeshShadowBiasVar =
    cvar::Var("render.radia.direct_lighting.mesh_shadow_bias", Defaults.lighting.meshShadowBias)
        .Help("Distance, in centimeters, between a surface and the start of its shadow rays "
              "against mesh distance fields (UE "
              "r.LumenScene.DirectLighting.MeshSDF.ShadowRayBias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> TerrainShadowBiasVar =
    cvar::Var("render.radia.direct_lighting.terrain_shadow_bias",
              Defaults.lighting.terrainShadowBias)
        .Help("Length of the start of a shadow ray that ignores the terrain it leaves, in texels "
              "of the terrain card (UE r.LumenScene.DirectLighting.Heightfield.ShadowRayBias, "
              "which counts half texels).")
        .Range(0.0f, 16.0f);

constinit CVar<int32> TerrainTraceStepsVar =
    cvar::Var("render.radia.trace.terrain_steps", static_cast<int32>(Defaults.terrainTraceSteps))
        .Help("Steps of a ray across the card of a terrain component (UE "
              "r.LumenScene.Heightfield.MaxTracingSteps).")
        .Range(1, 256);

constinit CVar<float> TerrainTraceBiasVar =
    cvar::Var("render.radia.trace.terrain_bias", Defaults.terrainTraceBias)
        .Help("Length of the start of an indirect ray that ignores the terrain it leaves, in "
              "texels of the terrain card.")
        .Range(0.0f, 16.0f);

constinit CVar<float> ShadowTileSizeVar =
    cvar::Var("render.radia.direct_lighting.shadow_tile_size", Defaults.lighting.shadowTileSize)
        .Help("Target size, in centimeters, of the tiles that collect the shadow casters of a "
              "directional light (UE r.DFShadowCullTileWorldSize).")
        .Range(10.0f, 10000.0f);

constinit CVar<int32> ObjectsPerShadowTileVar =
    cvar::Var("render.radia.direct_lighting.objects_per_shadow_tile",
              static_cast<int32>(Defaults.lighting.objectsPerShadowTile))
        .Help("Average number of shadow casters one tile can hold. Tiles that do not fit trace the "
              "global distance field (UE r.DFShadowAverageObjectsPerCullTile).")
        .Range(1, 1024);

constinit CVar<float> LightingFrustumDistanceVar =
    cvar::Var("render.radia.lighting.frustum_distance", Defaults.lighting.frustumDistance)
        .Help("Surface cache pages closer than this distance, in centimeters, to the frustum of a "
              "view are lit twice as often. A negative value turns this off.")
        .Range(-1.0f, 1000000.0f);

constinit CVar<bool> LightingUpdateAllVar =
    cvar::Var("render.radia.lighting.update_all", Defaults.lighting.updateAll)
        .Help("Light every surface cache page every frame, for debugging (UE "
              "r.LumenScene.Lighting.ForceLightingUpdate).");

constinit CVar<float> TraceDistanceScaleVar =
    cvar::Var("render.radia.trace_distance_scale", Defaults.traceDistanceScale)
        .Help("Scales the longest distance a Radia ray travels, which the post process settings "
              "of the view set (UE r.Lumen.TraceDistanceScale).")
        .Range(0.0001f, 100.0f);

constinit CVar<int32> LayeredClosuresVar =
    cvar::Var("render.radia.layered_closures", static_cast<int32>(Defaults.layeredClosures))
        .Help("The most closures of a layered pixel that get their own indirect light and traced "
              "reflections; the rest reuse those of the first. 1 traces every pixel once.")
        .Range(1, 8);

constinit CVar<bool> RadiosityVar =
    cvar::Var("render.radia.radiosity", Defaults.radiosity.enabled)
        .Help("Add the light surfaces bounce onto each other to the surface cache (UE "
              "r.LumenScene.Radiosity).");

constinit CVar<bool> FeedbackVar =
    cvar::Var("render.radia.feedback", Defaults.feedback.enabled)
        .Help("Ask for high resolution surface cache pages where the screen reads them (UE "
              "r.LumenScene.SurfaceCache.Feedback).");

constinit CVar<int32> FeedbackTileSizeVar =
    cvar::Var("render.radia.feedback.tile_size", static_cast<int32>(Defaults.feedback.tileSize))
        .Help("Pixels along one side of the screen tile that reports one surface cache read per "
              "frame, rounded up to a power of two (UE "
              "r.LumenScene.SurfaceCache.Feedback.TileSize).")
        .Range(1, 256);

constinit CVar<float> FeedbackLevelBiasVar =
    cvar::Var("render.radia.feedback.level_bias", Defaults.feedback.levelBias)
        .Help("Added to the resolution level the screen asks for; each step doubles the resolution "
              "(UE r.LumenScene.SurfaceCache.Feedback.ResLevelBias).")
        .Range(-8.0f, 8.0f);

constinit CVar<int32> FeedbackMinPageHitsVar =
    cvar::Var("render.radia.feedback.min_page_hits",
              static_cast<int32>(Defaults.feedback.minPageHits))
        .Help("A page is requested when more screen tiles than this ask for it in one frame (UE "
              "r.LumenScene.SurfaceCache.Feedback.MinPageHits).")
        .Range(0, 65535);

constinit CVar<float> RadiosityUpdateFactorVar =
    cvar::Var("render.radia.radiosity.update_factor", Defaults.radiosity.updateFactor)
        .Help("How many times smaller than the surface cache atlas the area whose bounced light is "
              "updated in one frame is (UE r.LumenScene.Radiosity.UpdateFactor).")
        .Range(1.0f, 1024.0f);

constinit CVar<int32> RadiosityProbeSpacingVar =
    cvar::Var("render.radia.radiosity.probe_spacing",
              static_cast<int32>(Defaults.radiosity.probeSpacing))
        .Help("Surface cache texels between two radiosity probes, rounded up to a power of two (UE "
              "r.LumenScene.Radiosity.ProbeSpacing).")
        .Range(1, 8);

constinit CVar<int32> RadiosityProbeResolutionVar =
    cvar::Var("render.radia.radiosity.probe_resolution",
              static_cast<int32>(Defaults.radiosity.probeResolution))
        .Help("Rays of one radiosity probe along each axis of its hemisphere (UE "
              "r.LumenScene.Radiosity.HemisphereProbeResolution).")
        .Range(1, 16);

constinit CVar<int32> RadiosityFilterKernelVar =
    cvar::Var("render.radia.radiosity.filter_kernel",
              static_cast<int32>(Defaults.radiosity.filterKernel))
        .Help(
            "Blends the rays of nearby radiosity probes: 0 = off, 1 = four neighbors, 2 = thirteen "
            "probes (UE r.LumenScene.Radiosity.SpatialFilterProbes.KernelSize).")
        .Range(0, 2);

constinit CVar<bool> RadiosityPlaneWeightingVar =
    cvar::Var("render.radia.radiosity.plane_weighting", Defaults.radiosity.planeWeighting)
        .Help("Do not blend radiosity probes that lie on another surface (UE "
              "r.LumenScene.Radiosity.ProbePlaneWeighting).");

constinit CVar<float> RadiosityPlaneWeightingScaleVar =
    cvar::Var("render.radia.radiosity.plane_weighting_scale",
              Defaults.radiosity.planeWeightingScale)
        .Help("How strictly radiosity probes off the plane of a surface are left out (UE "
              "r.LumenScene.Radiosity.ProbePlaneWeightingDepthScale with the opposite sign).")
        .Range(0.0f, 10000.0f);

constinit CVar<float> RadiosityMaxRayIntensityVar =
    cvar::Var("render.radia.radiosity.max_ray_intensity", Defaults.radiosity.maxRayIntensity)
        .Help("Brightest value, after the exposure of the view, one radiosity ray can bring. Lower "
              "values "
              "remove fireflies (UE r.LumenScene.Radiosity.MaxRayIntensity).")
        .Range(0.0f, 1000000.0f);

constinit CVar<float> RadiositySurfaceBiasVar =
    cvar::Var("render.radia.radiosity.surface_bias", Defaults.radiosity.surfaceBias)
        .Help("Distance, in centimeters, between a surface and the start of its radiosity rays (UE "
              "r.LumenScene.Radiosity.DistanceFieldSurfaceSlopeBias).")
        .Range(0.0f, 100.0f);

constinit CVar<float> RadiosityMinTraceDistanceVar =
    cvar::Var("render.radia.radiosity.min_trace_distance", Defaults.radiosity.minTraceDistance)
        .Help("Distance, in centimeters, a radiosity ray travels before it can hit a surface (UE "
              "r.LumenScene.Radiosity.DistanceFieldSurfaceBias).")
        .Range(0.0f, 1000.0f);

constinit CVar<bool> RadiosityTemporalVar =
    cvar::Var("render.radia.radiosity.temporal", Defaults.radiosity.temporal)
        .Help("Blend radiosity with its earlier updates (UE r.LumenScene.Radiosity.Temporal).");

constinit CVar<int32> RadiosityMaxFramesVar =
    cvar::Var("render.radia.radiosity.max_frames", static_cast<int32>(Defaults.radiosity.maxFrames))
        .Help("Updates radiosity accumulates, and the length of its jitter pattern (UE "
              "r.LumenScene.Radiosity.Temporal.MaxFramesAccumulated).")
        .Range(1, 64);

constinit CVar<int32> RadiosityFixedJitterVar =
    cvar::Var("render.radia.radiosity.fixed_jitter", Defaults.radiosity.fixedJitter)
        .Help("Use only this index of the radiosity jitter pattern, for debugging. -1 uses every "
              "index (UE "
              "r.LumenScene.Radiosity.Temporal.FixedJitterIndex).")
        .Range(-1, 63);

constinit CVar<float> VisualizeCardDistanceVar =
    cvar::Var("render.radia.visualize.card_distance", Defaults.placement.maxDistance)
        .Help("The card placement view draws the cards of instances closer than this distance, in "
              "centimeters (UE r.Lumen.Visualize.CardPlacementDistance).")
        .Range(0.0f, 1.0e7f);

constinit CVar<int32> VisualizeCardIndexVar =
    cvar::Var("render.radia.visualize.card_index", Defaults.placement.card)
        .Help("The card placement view draws only the card with this number in its mesh. -1 draws "
              "every card (UE r.Lumen.Visualize.CardPlacementIndex).")
        .Range(-1, 31);

constinit CVar<int32> VisualizeCardDirectionVar =
    cvar::Var("render.radia.visualize.card_direction", Defaults.placement.direction)
        .Help("The card placement view draws only the cards that face this mesh axis: 0 = -X, 1 = "
              "+X, 2 = -Y, 3 = +Y, 4 = -Z, 5 = +Z. -1 draws every card (UE "
              "r.Lumen.Visualize.CardPlacementOrientation).")
        .Range(-1, 5);

constinit CVar<float> VisualizeMeshTraceDistanceVar =
    cvar::Var("render.radia.visualize.mesh_trace_distance", Defaults.visualize.meshTraceDistance)
        .Help("The surface cache views trace the distance field of each mesh up to this distance, "
              "in centimeters, and the global distance field beyond it (UE "
              "r.Lumen.Visualize.MaxMeshSDFTraceDistance).")
        .Range(0.0f, 100000.0f);

constinit CVar<bool> VisualizeFinestPagesVar =
    cvar::Var("render.radia.visualize.finest_pages", Defaults.visualize.finestPages)
        .Help("The surface cache views read the finest pages in the atlas. Off reads only the "
              "coarse pages that are always resident (UE r.Lumen.Visualize.HiResSurface).");

} // namespace radia_cvars_detail

Result<void> RegisterRadiaCVars(config::ConfigContext& context) noexcept {
    namespace cvars = radia_cvars_detail;
    if (auto probe = RegisterRadiaProbeCVars(context); !probe) {
        return probe;
    }

    if (auto worldProbe = RegisterRadiaWorldProbeCVars(context); !worldProbe) {
        return worldProbe;
    }

    if (auto occlusion = RegisterRadiaOcclusionCVars(context); !occlusion) {
        return occlusion;
    }

    if (auto reflection = RegisterRadiaReflectionCVars(context); !reflection) {
        return reflection;
    }

    if (auto translucency = RegisterRadiaTranslucencyCVars(context); !translucency) {
        return translucency;
    }

    if (auto rayTracing = RegisterRadiaRayTracingCVars(context); !rayTracing) {
        return rayTracing;
    }

    return context.Register(
        cvars::EnabledVar, cvars::KeepSceneVar, cvars::FastCameraVar, cvars::MinSizeVar,
        cvars::AtlasSizeVar, cvars::CapturesPerFrameVar, cvars::CaptureFactorVar,
        cvars::CaptureMarginVar, cvars::TerrainMarginVar, cvars::RemovesPerFrameVar,
        cvars::RefreshFractionVar, cvars::InvalidationVar, cvars::TexelDensityScaleVar,
        cvars::MaxTexelDensityVar, cvars::MinResolutionVar, cvars::OrthographicMinResolutionVar,
        cvars::MaxResolutionVar, cvars::FixedResolutionVar, cvars::KeepUnusedFramesVar,
        cvars::RecaptureEveryFrameVar, cvars::FreezeVar, cvars::DilationVar,
        cvars::CachedExposureVar, cvars::DirectLightingVar, cvars::DirectUpdateFactorVar,
        cvars::ShadowBiasVar, cvars::MeshDistanceFieldsVar, cvars::MeshShadowBiasVar,
        cvars::TerrainShadowBiasVar, cvars::TerrainTraceStepsVar, cvars::TerrainTraceBiasVar,
        cvars::ShadowTileSizeVar, cvars::ObjectsPerShadowTileVar, cvars::LightingFrustumDistanceVar,
        cvars::LightingUpdateAllVar, cvars::TraceDistanceScaleVar, cvars::LayeredClosuresVar,
        cvars::RadiosityVar, cvars::RadiosityUpdateFactorVar, cvars::RadiosityProbeSpacingVar,
        cvars::RadiosityProbeResolutionVar, cvars::RadiosityFilterKernelVar,
        cvars::RadiosityPlaneWeightingVar, cvars::RadiosityPlaneWeightingScaleVar,
        cvars::RadiosityMaxRayIntensityVar, cvars::RadiositySurfaceBiasVar,
        cvars::RadiosityMinTraceDistanceVar, cvars::RadiosityTemporalVar,
        cvars::RadiosityMaxFramesVar, cvars::RadiosityFixedJitterVar, cvars::FeedbackVar,
        cvars::FeedbackTileSizeVar, cvars::FeedbackLevelBiasVar, cvars::FeedbackMinPageHitsVar,
        cvars::VisualizeCardDistanceVar, cvars::VisualizeCardIndexVar,
        cvars::VisualizeCardDirectionVar, cvars::VisualizeMeshTraceDistanceVar,
        cvars::VisualizeFinestPagesVar);
}

RadiaSettings RadiaSettingsFromCVars() noexcept {
    namespace cvars = radia_cvars_detail;
    RadiaSettings settings;
    settings.enabled = cvars::EnabledVar.Get();
    settings.keepScene = cvars::KeepSceneVar.Get();
    settings.fastCamera = cvars::FastCameraVar.Get();
    settings.minCardSize = cvars::MinSizeVar.Get();
    settings.atlasSize = static_cast<uint32>(cvars::AtlasSizeVar.Get());
    settings.capturesPerFrame = static_cast<uint32>(cvars::CapturesPerFrameVar.Get());
    settings.captureFactor = cvars::CaptureFactorVar.Get();
    settings.captureMargin = cvars::CaptureMarginVar.Get();
    settings.terrainMargin = cvars::TerrainMarginVar.Get();
    settings.removesPerFrame = static_cast<uint32>(cvars::RemovesPerFrameVar.Get());
    settings.refreshFraction = cvars::RefreshFractionVar.Get();
    settings.invalidation = cvars::InvalidationVar.Get();
    settings.texelDensityScale = cvars::TexelDensityScaleVar.Get();
    settings.maxTexelDensity = cvars::MaxTexelDensityVar.Get();
    settings.minResolution = static_cast<uint32>(cvars::MinResolutionVar.Get());
    settings.orthographicMinResolution =
        static_cast<uint32>(cvars::OrthographicMinResolutionVar.Get());
    settings.maxResolution = static_cast<uint32>(cvars::MaxResolutionVar.Get());
    settings.fixedResolution = static_cast<uint32>(cvars::FixedResolutionVar.Get());
    settings.keepUnusedFrames = static_cast<uint32>(cvars::KeepUnusedFramesVar.Get());
    settings.recaptureEveryFrame = cvars::RecaptureEveryFrameVar.Get();
    settings.freeze = cvars::FreezeVar.Get();
    settings.dilation = static_cast<RadiaDilation>(cvars::DilationVar.Get());
    settings.cachedExposure = cvars::CachedExposureVar.Get();
    settings.lighting.direct = cvars::DirectLightingVar.Get();
    settings.lighting.directUpdateFactor = cvars::DirectUpdateFactorVar.Get();
    settings.lighting.shadowBias = cvars::ShadowBiasVar.Get();
    settings.lighting.meshDistanceFields = cvars::MeshDistanceFieldsVar.Get();
    settings.lighting.meshShadowBias = cvars::MeshShadowBiasVar.Get();
    settings.lighting.terrainShadowBias = cvars::TerrainShadowBiasVar.Get();
    settings.lighting.shadowTileSize = cvars::ShadowTileSizeVar.Get();
    settings.lighting.objectsPerShadowTile =
        static_cast<uint32>(cvars::ObjectsPerShadowTileVar.Get());
    settings.lighting.frustumDistance = cvars::LightingFrustumDistanceVar.Get();
    settings.lighting.updateAll = cvars::LightingUpdateAllVar.Get();
    settings.traceDistanceScale = cvars::TraceDistanceScaleVar.Get();
    settings.terrainTraceSteps = static_cast<uint32>(cvars::TerrainTraceStepsVar.Get());
    settings.terrainTraceBias = cvars::TerrainTraceBiasVar.Get();
    settings.layeredClosures = static_cast<uint32>(cvars::LayeredClosuresVar.Get());
    settings.radiosity.enabled = cvars::RadiosityVar.Get();
    settings.feedback.enabled = cvars::FeedbackVar.Get();
    settings.feedback.tileSize = static_cast<uint32>(cvars::FeedbackTileSizeVar.Get());
    settings.feedback.levelBias = cvars::FeedbackLevelBiasVar.Get();
    settings.feedback.minPageHits = static_cast<uint32>(cvars::FeedbackMinPageHitsVar.Get());
    settings.radiosity.updateFactor = cvars::RadiosityUpdateFactorVar.Get();
    settings.radiosity.probeSpacing = static_cast<uint32>(cvars::RadiosityProbeSpacingVar.Get());
    settings.radiosity.probeResolution =
        static_cast<uint32>(cvars::RadiosityProbeResolutionVar.Get());
    settings.radiosity.filterKernel = static_cast<uint32>(cvars::RadiosityFilterKernelVar.Get());
    settings.radiosity.planeWeighting = cvars::RadiosityPlaneWeightingVar.Get();
    settings.radiosity.planeWeightingScale = cvars::RadiosityPlaneWeightingScaleVar.Get();
    settings.radiosity.maxRayIntensity = cvars::RadiosityMaxRayIntensityVar.Get();
    settings.radiosity.surfaceBias = cvars::RadiositySurfaceBiasVar.Get();
    settings.radiosity.minTraceDistance = cvars::RadiosityMinTraceDistanceVar.Get();
    settings.radiosity.temporal = cvars::RadiosityTemporalVar.Get();
    settings.radiosity.maxFrames = static_cast<uint32>(cvars::RadiosityMaxFramesVar.Get());
    settings.radiosity.fixedJitter = cvars::RadiosityFixedJitterVar.Get();
    settings.placement.maxDistance = cvars::VisualizeCardDistanceVar.Get();
    settings.placement.card = cvars::VisualizeCardIndexVar.Get();
    settings.placement.direction = cvars::VisualizeCardDirectionVar.Get();
    settings.visualize.meshTraceDistance = cvars::VisualizeMeshTraceDistanceVar.Get();
    settings.visualize.finestPages = cvars::VisualizeFinestPagesVar.Get();
    settings.probe = RadiaProbeSettingsFromCVars();
    settings.worldProbe = RadiaWorldProbeSettingsFromCVars();
    settings.occlusion = RadiaOcclusionSettingsFromCVars();
    settings.reflection = RadiaReflectionSettingsFromCVars();
    settings.translucency = RadiaTranslucencySettingsFromCVars();
    settings.rayTracing = RadiaRayTracingSettingsFromCVars();
    return settings;
}

} // namespace rocks::render
