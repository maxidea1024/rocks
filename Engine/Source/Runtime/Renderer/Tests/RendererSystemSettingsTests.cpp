#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/IdleMovableShadows.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 렌더 설정의 호스트 연결 시험이다(Docs/Design/Renderer 53.1절 FU1): 시작 설정·프레임 설정 묶음의
// 기본값이 desc 기본값과 같다, CVar를 바꾸면 묶음 값이 바뀐다, 시작 설정이 두 desc에 옮겨진다,
// 프레임 설정이 렌더러에 닿는다(장치 atlas 상한 유지, 범위 밖 값 자름).
using namespace rocks;

namespace renderer_system_settings_tests_file {

bool Assign(config::ConfigContext& context, StringView name, StringView value) noexcept {
    return context.AddAssignment(config::ConfigLayer::Session, "test", name, value).IsOk();
}

bool SameShadows(const render::ShadowSettings& left, const render::ShadowSettings& right) noexcept {
    return left.quality == right.quality && left.perObject == right.perObject &&
           left.objectDepthBias == right.objectDepthBias &&
           left.objectSlopeScaleDepthBias == right.objectSlopeScaleDepthBias &&
           left.objectTransitionScale == right.objectTransitionScale &&
           left.objectCastDistanceScale == right.objectCastDistanceScale &&
           left.objectCastDistanceMin == right.objectCastDistanceMin &&
           left.objectMaxStationaryDistance == right.objectMaxStationaryDistance &&
           left.objectPreshadowResolutionFactor == right.objectPreshadowResolutionFactor &&
           left.objectPreshadowFadeResolution == right.objectPreshadowFadeResolution &&
           left.objectPreshadowMinResolution == right.objectPreshadowMinResolution &&
           left.unbuilt.distance == right.unbuilt.distance &&
           left.unbuilt.cascades == right.unbuilt.cascades &&
           left.unbuilt.previewInGame == right.unbuilt.previewInGame &&
           left.maxObjects == right.maxObjects && left.csmMaxCascades == right.csmMaxCascades &&
           left.csmResolution == right.csmResolution && left.maxResolution == right.maxResolution &&
           left.minResolution == right.minResolution &&
           left.fadeResolution == right.fadeResolution && left.fadeExponent == right.fadeExponent &&
           left.casterRadiusThreshold == right.casterRadiusThreshold &&
           left.distanceScale == right.distanceScale &&
           left.csmTransitionScale == right.csmTransitionScale &&
           left.texelsPerPixelPoint == right.texelsPerPixelPoint &&
           left.texelsPerPixelSpot == right.texelsPerPixelSpot &&
           left.texelsPerPixel == right.texelsPerPixel && left.csmDepthBias == right.csmDepthBias &&
           left.csmSlopeScaleDepthBias == right.csmSlopeScaleDepthBias &&
           left.spotDepthBias == right.spotDepthBias &&
           left.spotSlopeScaleDepthBias == right.spotSlopeScaleDepthBias &&
           left.maxSlopeScaleDepthBias == right.maxSlopeScaleDepthBias &&
           left.pointDepthBias == right.pointDepthBias &&
           left.pointSlopeScaleDepthBias == right.pointSlopeScaleDepthBias &&
           left.csmReceiverBias == right.csmReceiverBias &&
           left.spotReceiverBias == right.spotReceiverBias &&
           left.transitionScale == right.transitionScale &&
           left.maxLocalLights == right.maxLocalLights && left.atlasMaxSize == right.atlasMaxSize &&
           left.translucentAtlasSize == right.translucentAtlasSize &&
           left.polyteLodBias == right.polyteLodBias &&
           left.cache.cacheWholeScene == right.cache.cacheWholeScene &&
           left.cache.wholeSceneCacheMb == right.cache.wholeSceneCacheMb &&
           left.cache.csmCaching == right.cache.csmCaching &&
           left.atmosphereSampleLightShadowmap == right.atmosphereSampleLightShadowmap;
}

// 등록만 한 설정(기본값)은 desc 기본값과 같다. 다르면 호스트를 이은 순간 화면이 바뀐다.
TEST(RendererSystemSettings_DefaultsMatchTheDescs) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());

    const render::RendererDesc desc;
    const render::RendererGpuDesc gpuDesc;
    const render::RendererSystemSettings system = render::RendererSystemSettingsFromCVars();
    CHECK(SameShadows(system.shadows, desc.shadows));
    CHECK(system.occlusion == desc.occlusion);
    CHECK(system.contactShadows == desc.lightGrid.contactShadows);
    CHECK(system.volumetricFog.gridPixelSize == desc.volumetricFog.gridPixelSize);
    CHECK(system.localFogVolume.enabled == desc.localFogVolume.enabled);
    CHECK(system.lightShaft.downsampleFactor == desc.lightShaft.downsampleFactor);
    CHECK(system.roughRefraction.blur == desc.roughRefraction.blur);
    CHECK(system.roughRefraction.maxScreenPercent == desc.roughRefraction.maxScreenPercent);
    CHECK(system.roughRefraction.temporalAntiAliasing == desc.roughRefraction.temporalAntiAliasing);
    CHECK(system.roughRefraction.maxLuminance == desc.roughRefraction.maxLuminance);
    CHECK(system.roughRefraction.dithering == desc.roughRefraction.dithering);
    CHECK(system.layeredRoughRefraction.enabled == desc.layeredRoughRefraction.enabled);
    CHECK(system.layeredRoughRefraction.blurScale == desc.layeredRoughRefraction.blurScale);
    CHECK(system.roughDiffuse == desc.roughDiffuse);
    CHECK(system.heterogeneousVolume.enabled == desc.heterogeneousVolume.enabled);
    CHECK(system.translucencyLightingVolume.dim == desc.translucencyLightingVolume.dim);
    CHECK(system.debugPrint.maxCharacters == desc.debugPrint.maxCharacters);
    CHECK(system.reflectionCapturesPerFrame == desc.reflectionCapturesPerFrame);
    CHECK(system.reflectionCaptureUpdate.continuous == desc.reflectionCaptureUpdate.continuous);
    CHECK(system.reflectionCaptureUpdate.fadeInTime == desc.reflectionCaptureUpdate.fadeInTime);
    CHECK(system.reflectionCaptureUpdate.smoothBlendTime ==
          desc.reflectionCaptureUpdate.smoothBlendTime);
    CHECK(system.skyLightTimeSlice.enabled == gpuDesc.skyLightTimeSlice.enabled);
    CHECK(system.skyLightTimeSlice.facesPerFrame == gpuDesc.skyLightTimeSlice.facesPerFrame);
    CHECK(system.voxelConeTracing.levels == gpuDesc.voxelConeTracing.levels);
    CHECK(system.screenSpaceReflectionQuality == gpuDesc.screenSpaceReflectionQuality);
    CHECK(system.screenSpaceReflectionTemporal == gpuDesc.screenSpaceReflectionTemporal);
    CHECK(system.forwardScreenSpaceReflectionIntensity ==
          gpuDesc.forwardScreenSpaceReflectionIntensity);
    CHECK(system.lightAtlases.rectLightMaxResolution == desc.lightAtlases.rectLightMaxResolution);
    CHECK(system.lightAtlases.profileResolution == desc.lightAtlases.profileResolution);
    CHECK(system.lightAtlases.maxProfiles == desc.lightAtlases.maxProfiles);
    CHECK(system.lightAtlases.lightFunctions && desc.lightAtlases.lightFunctions);
    CHECK(system.lightAtlases.maxLightFunctionLights == -1);
    CHECK(system.lightDistance.minScreenRadius == render::LightDistanceSettings{}.minScreenRadius);
    CHECK(system.lightDistance.maxDrawDistanceScale == 1.0f);
    CHECK(system.viewDistanceScale == 1.0);
    CHECK(system.volumeLightmapMaxUploadKib == gpuDesc.volumeLightmapMaxUploadKib);
    CHECK(system.volumeLightmapSamples.radiusScale == gpuDesc.volumeLightmapSamples.radiusScale);
    CHECK(system.volumeLightmapSamples.minScreenFraction ==
          gpuDesc.volumeLightmapSamples.minScreenFraction);
    CHECK(system.polyte.enabled && system.polyte.allowMasked && system.polyte.allowSkinned &&
          system.polyte.materialOverrides);
    CHECK(system.polyte.streamingPoolMb == render::PolyteSettings{}.streamingPoolMb &&
          !system.polyte.loadAllPages && system.polyte.streamingQuality == 1.0f);
    CHECK(system.polyte.maxPixelsPerEdge == render::PolyteSettings{}.maxPixelsPerEdge &&
          system.polyte.minPixelsPerEdgeHardware ==
              render::PolyteSettings{}.minPixelsPerEdgeHardware);
    CHECK(system.polyte.computeRaster);
    CHECK(system.polyte.maxNodes == render::PolyteSettings{}.maxNodes &&
          system.polyte.maxCandidateClusters == render::PolyteSettings{}.maxCandidateClusters &&
          system.polyte.maxVisibleClusters == render::PolyteSettings{}.maxVisibleClusters &&
          system.polyte.maxMaterialClusters == render::PolyteSettings{}.maxMaterialClusters);
    CHECK(system.polyte.tessellation &&
          system.polyte.dicingRate == render::PolyteSettings{}.dicingRate &&
          system.polyte.maxPatches == render::PolyteSettings{}.maxPatches &&
          system.polyte.maxMicroTriangles == render::PolyteSettings{}.maxMicroTriangles);
    const render::DistanceFieldSettings distanceFields;
    CHECK(system.distanceFields.enabled && !system.distanceFields.keepScene);
    CHECK(system.distanceFields.atlasMaxDepth == distanceFields.atlasMaxDepth);
    CHECK(system.distanceFields.uploadLimitBytes == distanceFields.uploadLimitBytes);
    CHECK(system.distanceFields.forceMips == 0);
    CHECK(system.distanceFields.surfaceExpand == distanceFields.surfaceExpand);
    CHECK(system.distanceFields.global == distanceFields.global);
    CHECK(system.radia == render::RadiaSettings{});

    render::RendererDesc applied;
    render::RendererGpuDesc appliedGpu;
    render::ApplyRendererStartupSettings(render::RendererStartupSettingsFromCVars(), applied,
                                         appliedGpu);
    CHECK(applied.gpuSceneCapacity == desc.gpuSceneCapacity);
    CHECK(applied.lightGrid.pixelSize == desc.lightGrid.pixelSize);
    CHECK(applied.lightGrid.sizeZ == desc.lightGrid.sizeZ);
    CHECK(applied.lightGrid.maxLightsPerCell == desc.lightGrid.maxLightsPerCell);
    CHECK(applied.lightGrid.maxCullingDistance == desc.lightGrid.maxCullingDistance);
    CHECK(applied.supportPrimitiveAlphaHoldout == desc.supportPrimitiveAlphaHoldout);
    CHECK(applied.maxReflectionCaptures == desc.maxReflectionCaptures);
    CHECK(applied.reflectionCaptureResolution == desc.reflectionCaptureResolution);
    CHECK(appliedGpu.depthPrepass == gpuDesc.depthPrepass);
    CHECK(appliedGpu.dbufferDecals == gpuDesc.dbufferDecals);
    CHECK(appliedGpu.layeredSurfaceStorage == gpuDesc.layeredSurfaceStorage);
    CHECK(appliedGpu.toonProfileResolution == gpuDesc.toonProfileResolution);
    CHECK(appliedGpu.specularProfileResolution == gpuDesc.specularProfileResolution);
    CHECK(appliedGpu.toonUnifiedDiffuse == gpuDesc.toonUnifiedDiffuse);
    CHECK(appliedGpu.toonReflectionQuantization == gpuDesc.toonReflectionQuantization);
    CHECK(appliedGpu.msaaSampleCount == gpuDesc.msaaSampleCount);
    CHECK(!appliedGpu.clearCoatBottomNormal && !appliedGpu.irisNormal &&
          !appliedGpu.forwardScreenSpaceReflections);
}

// CVar를 바꾸면 묶음의 그 칸이 바뀌고, 시작 설정은 두 desc에 닿는다.
TEST(RendererSystemSettings_CVarsReachTheSettings) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(Assign(context, "render.occlusion", "0"));
    REQUIRE(Assign(context, "render.shadow.csm.max_cascades", "2"));
    REQUIRE(Assign(context, "render.shadow.csm.max_resolution", "256"));
    REQUIRE(Assign(context, "render.shadow.caster_radius_threshold", "0.25"));
    REQUIRE(Assign(context, "render.shadow.spot.depth_bias", "7"));
    REQUIRE(Assign(context, "render.shadow.max_local_lights", "3"));
    if constexpr (render::IdleMovableShadowsEnabled) {
        REQUIRE(Assign(context, "render.shadow.idle_movable_seconds", "30"));
        REQUIRE(Assign(context, "render.shadow.idle_movable_draws", "5"));
    }

    REQUIRE(Assign(context, "render.shadow.quality", "2"));
    REQUIRE(Assign(context, "render.shadow.per_object", "0"));
    REQUIRE(Assign(context, "render.shadow.object.depth_bias", "5"));
    REQUIRE(Assign(context, "render.shadow.object.max_count", "9"));
    REQUIRE(Assign(context, "render.shadow.object.max_stationary_distance", "1234"));
    REQUIRE(Assign(context, "render.shadow.object.preshadow_resolution_factor", "0.25"));
    REQUIRE(Assign(context, "render.shadow.object.preshadow_fade_resolution", "24"));
    REQUIRE(Assign(context, "render.shadow.object.preshadow_min_resolution", "12"));
    REQUIRE(Assign(context, "render.shadow.unbuilt_distance", "5000"));
    REQUIRE(Assign(context, "render.shadow.unbuilt_cascades", "2"));
    REQUIRE(Assign(context, "render.shadow.unbuilt_preview_in_game", "0"));
    REQUIRE(Assign(context, "render.refraction.blur", "1"));
    REQUIRE(Assign(context, "render.refraction.blur_max_screen_percent", "10"));
    REQUIRE(Assign(context, "render.refraction.blur_temporal_aa", "0"));
    REQUIRE(Assign(context, "render.refraction.blur_max_luminance", "4"));
    REQUIRE(Assign(context, "render.refraction.blur_dithering", "0"));
    REQUIRE(Assign(context, "render.layered_surface.rough_refraction", "true"));
    REQUIRE(Assign(context, "render.layered_surface.rough_refraction.blur_scale", "2"));
    REQUIRE(Assign(context, "render.material.rough_diffuse", "true"));
    REQUIRE(Assign(context, "render.ssr.quality", "1"));
    REQUIRE(Assign(context, "render.ssr.temporal", "1"));
    REQUIRE(Assign(context, "render.ssr.forward_intensity", "0"));
    REQUIRE(Assign(context, "render.reflection_capture.captures_per_frame", "0"));
    REQUIRE(Assign(context, "render.reflection_capture.resolution", "256"));
    REQUIRE(Assign(context, "render.reflection_capture.runtime_mode", "0"));
    REQUIRE(Assign(context, "render.reflection_capture.fade_in_time", "2"));
    REQUIRE(Assign(context, "render.reflection_capture.smooth_blend_time", "0"));
    REQUIRE(Assign(context, "render.ies_atlas.resolution", "512"));
    REQUIRE(Assign(context, "render.ies_atlas.max_profile_count", "4"));
    REQUIRE(Assign(context, "render.rect_light_atlas.max_resolution", "1024"));
    REQUIRE(Assign(context, "render.light.min_screen_radius", "0.5"));
    REQUIRE(Assign(context, "render.light.max_draw_distance_scale", "0.25"));
    REQUIRE(Assign(context, "render.view_distance_scale", "0.5"));
    REQUIRE(Assign(context, "render.particles.max_values", "1024"));
    REQUIRE(Assign(context, "render.particles.radix_sort_threshold", "-1"));
    REQUIRE(Assign(context, "render.particles.ribbon.tessellation", "false"));
    REQUIRE(Assign(context, "render.particles.ribbon.max_tessellation", "8"));
    REQUIRE(Assign(context, "render.particles.ribbon.min_angle", "90"));
    REQUIRE(Assign(context, "render.particles.ribbon.max_screen_error", "0.25"));
    REQUIRE(Assign(context, "render.particles.ribbon.min_error", "2"));
    REQUIRE(Assign(context, "render.graph.transient_aliasing", "0"));
    REQUIRE(Assign(context, "render.pipeline.hitch_threshold_ms", "7"));
    REQUIRE(Assign(context, "render.pipeline.report", "true"));
    REQUIRE(Assign(context, "render.pipeline_prewarm", "false"));
    REQUIRE(Assign(context, "render.pipeline_prewarm.threads", "3"));
    REQUIRE(Assign(context, "render.pipeline_prewarm.retry_failed", "true"));
    REQUIRE(Assign(context, "render.pipeline_prewarm.engine_compute", "false"));
    REQUIRE(Assign(context, "render.volume_lightmap.max_upload_kib_per_frame", "64"));
    REQUIRE(Assign(context, "render.volume_lightmap.sample_radius_scale", "0.02"));
    REQUIRE(Assign(context, "render.volume_lightmap.sample_min_screen_fraction", "0.004"));
    REQUIRE(Assign(context, "render.lightmap_density.ideal", "0.5"));
    REQUIRE(Assign(context, "render.lightmap_density.max", "2"));
    REQUIRE(Assign(context, "render.light_function_atlas", "0"));
    REQUIRE(Assign(context, "render.light_function_atlas.max_light_count", "2"));
    REQUIRE(Assign(context, "render.contact_shadows", "0"));
    REQUIRE(Assign(context, "render.depth_prepass", "0"));
    REQUIRE(Assign(context, "render.polyte.enabled", "0"));
    REQUIRE(Assign(context, "render.polyte.allow_masked", "0"));
    REQUIRE(Assign(context, "render.polyte.skinned", "0"));
    REQUIRE(Assign(context, "render.polyte.material_overrides", "0"));
    REQUIRE(Assign(context, "render.polyte.streaming.pool_mb", "64"));
    REQUIRE(Assign(context, "render.polyte.streaming.load_all_pages", "1"));
    REQUIRE(Assign(context, "render.polyte.compute_raster", "0"));
    REQUIRE(Assign(context, "render.polyte.max_pixels_per_edge", "2"));
    REQUIRE(Assign(context, "render.polyte.min_pixels_per_edge_hw", "16"));
    REQUIRE(Assign(context, "render.polyte.max_nodes", "4096"));
    REQUIRE(Assign(context, "render.polyte.max_candidate_clusters", "8192"));
    REQUIRE(Assign(context, "render.polyte.max_visible_clusters", "2048"));
    REQUIRE(Assign(context, "render.polyte.max_material_clusters", "1024"));
    REQUIRE(Assign(context, "render.polyte.tessellation", "0"));
    REQUIRE(Assign(context, "render.polyte.dicing_rate", "4"));
    REQUIRE(Assign(context, "render.polyte.dicing_statistics", "1"));
    REQUIRE(Assign(context, "render.polyte.max_patches", "2048"));
    REQUIRE(Assign(context, "render.polyte.max_micro_triangles", "8192"));
    REQUIRE(Assign(context, "render.distance_fields.enabled", "0"));
    REQUIRE(Assign(context, "render.distance_fields.keep_scene", "1"));
    REQUIRE(Assign(context, "render.distance_fields.atlas_max_depth", "16"));
    REQUIRE(Assign(context, "render.distance_fields.upload_limit_kb", "64"));
    REQUIRE(Assign(context, "render.distance_fields.force_mips", "2"));
    REQUIRE(Assign(context, "render.distance_fields.surface_expand", "1"));
    REQUIRE(Assign(context, "render.distance_fields.visualize_monochrome", "1"));
    REQUIRE(Assign(context, "render.distance_fields.global.keep", "true"));
    REQUIRE(Assign(context, "render.distance_fields.global.keep_object_grid", "true"));
    REQUIRE(Assign(context, "render.distance_fields.global.resolution", "84"));
    REQUIRE(Assign(context, "render.distance_fields.global.clipmap_extent", "1000"));
    REQUIRE(Assign(context, "render.distance_fields.global.clipmaps", "3"));
    REQUIRE(Assign(context, "render.distance_fields.global.updates_per_frame", "1"));
    REQUIRE(Assign(context, "render.distance_fields.global.staggered_updates", "false"));
    REQUIRE(Assign(context, "render.distance_fields.global.partial_updates", "false"));
    REQUIRE(Assign(context, "render.distance_fields.global.freeze", "true"));
    REQUIRE(Assign(context, "render.distance_fields.global.separate_static", "false"));
    REQUIRE(Assign(context, "render.distance_fields.global.occupancy", "0.5"));
    REQUIRE(Assign(context, "render.distance_fields.global.min_mesh_radius", "5"));
    REQUIRE(Assign(context, "render.distance_fields.global.min_mesh_radius_voxels", "2"));
    REQUIRE(Assign(context, "render.distance_fields.global.objects_per_cell", "64"));
    REQUIRE(Assign(context, "render.distance_fields.global.mip_factor", "2"));
    REQUIRE(Assign(context, "render.distance_fields.global.recomposite_streamed", "false"));
    REQUIRE(Assign(context, "render.distance_fields.global.terrain", "false"));
    REQUIRE(Assign(context, "render.distance_fields.global.terrain_thickness", "6"));
    REQUIRE(Assign(context, "render.distance_fields.global.fast_camera", "true"));
    REQUIRE(Assign(context, "render.distance_fields.global.camera_offset_decay", "0.25"));
    REQUIRE(Assign(context, "render.distance_fields.global.covered_expand_scale", "2"));
    REQUIRE(Assign(context, "render.distance_fields.global.not_covered_expand_scale", "0.5"));
    REQUIRE(Assign(context, "render.distance_fields.global.not_covered_min_step_scale", "3"));
    REQUIRE(Assign(context, "render.distance_fields.global.dithered_step_threshold", "0.25"));
    REQUIRE(Assign(context, "render.distance_fields.global.dithered_trace_threshold", "0.75"));
    REQUIRE(Assign(context, "render.radia.enabled", "false"));
    REQUIRE(Assign(context, "render.radia.keep_scene", "true"));
    REQUIRE(Assign(context, "render.radia.fast_camera", "true"));
    REQUIRE(Assign(context, "render.radia.mesh_cards.min_size", "20"));
    REQUIRE(Assign(context, "render.radia.surface_cache.atlas_size", "2048"));
    REQUIRE(Assign(context, "render.radia.surface_cache.captures_per_frame", "100"));
    REQUIRE(Assign(context, "render.radia.surface_cache.capture_factor", "16"));
    REQUIRE(Assign(context, "render.radia.surface_cache.capture_margin", "500"));
    REQUIRE(Assign(context, "render.radia.surface_cache.removes_per_frame", "32"));
    REQUIRE(Assign(context, "render.radia.surface_cache.refresh_fraction", "0.25"));
    REQUIRE(Assign(context, "render.radia.surface_cache.invalidation", "false"));
    REQUIRE(Assign(context, "render.radia.surface_cache.texel_density_scale", "50"));
    REQUIRE(Assign(context, "render.radia.surface_cache.max_texel_density", "0.5"));
    REQUIRE(Assign(context, "render.radia.surface_cache.min_resolution", "8"));
    REQUIRE(Assign(context, "render.radia.surface_cache.orthographic_min_resolution", "0"));
    REQUIRE(Assign(context, "render.radia.surface_cache.max_resolution", "256"));
    REQUIRE(Assign(context, "render.radia.surface_cache.fixed_resolution", "64"));
    REQUIRE(Assign(context, "render.radia.surface_cache.keep_unused_frames", "32"));
    REQUIRE(Assign(context, "render.radia.surface_cache.recapture_every_frame", "true"));
    REQUIRE(Assign(context, "render.radia.surface_cache.freeze", "true"));
    REQUIRE(Assign(context, "render.radia.surface_cache.dilation", "1"));
    REQUIRE(Assign(context, "render.radia.surface_cache.terrain_margin", "25"));
    REQUIRE(Assign(context, "render.radia.cached_exposure", "3"));
    REQUIRE(Assign(context, "render.radia.direct_lighting", "false"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.update_factor", "8"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.shadow_bias", "2"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.mesh_distance_fields", "false"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.mesh_shadow_bias", "3"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.terrain_shadow_bias", "1.5"));
    REQUIRE(Assign(context, "render.radia.trace.terrain_steps", "48"));
    REQUIRE(Assign(context, "render.radia.trace.terrain_bias", "0.5"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.shadow_tile_size", "400"));
    REQUIRE(Assign(context, "render.radia.direct_lighting.objects_per_shadow_tile", "64"));
    REQUIRE(Assign(context, "render.radia.lighting.frustum_distance", "-1"));
    REQUIRE(Assign(context, "render.radia.lighting.update_all", "true"));
    REQUIRE(Assign(context, "render.radia.trace_distance_scale", "0.5"));
    REQUIRE(Assign(context, "render.radia.layered_closures", "2"));
    REQUIRE(Assign(context, "render.radia.radiosity", "false"));
    REQUIRE(Assign(context, "render.radia.radiosity.update_factor", "16"));
    REQUIRE(Assign(context, "render.radia.radiosity.probe_spacing", "2"));
    REQUIRE(Assign(context, "render.radia.radiosity.probe_resolution", "8"));
    REQUIRE(Assign(context, "render.radia.radiosity.filter_kernel", "2"));
    REQUIRE(Assign(context, "render.radia.radiosity.plane_weighting", "false"));
    REQUIRE(Assign(context, "render.radia.radiosity.plane_weighting_scale", "50"));
    REQUIRE(Assign(context, "render.radia.radiosity.max_ray_intensity", "10"));
    REQUIRE(Assign(context, "render.radia.radiosity.surface_bias", "3"));
    REQUIRE(Assign(context, "render.radia.radiosity.min_trace_distance", "6"));
    REQUIRE(Assign(context, "render.radia.radiosity.temporal", "false"));
    REQUIRE(Assign(context, "render.radia.radiosity.max_frames", "8"));
    REQUIRE(Assign(context, "render.radia.radiosity.fixed_jitter", "1"));
    REQUIRE(Assign(context, "render.radia.feedback", "false"));
    REQUIRE(Assign(context, "render.radia.feedback.tile_size", "8"));
    REQUIRE(Assign(context, "render.radia.feedback.level_bias", "0.5"));
    REQUIRE(Assign(context, "render.radia.feedback.min_page_hits", "4"));
    REQUIRE(Assign(context, "render.radia.probe.downsample", "8"));
    REQUIRE(Assign(context, "render.radia.probe.trace_resolution", "4"));
    REQUIRE(Assign(context, "render.radia.probe.adaptive", "false"));
    REQUIRE(Assign(context, "render.radia.probe.adaptive_fraction", "0.25"));
    REQUIRE(Assign(context, "render.radia.probe.importance_sampling", "false"));
    REQUIRE(Assign(context, "render.radia.probe.min_trace_pdf", "0.2"));
    REQUIRE(Assign(context, "render.radia.probe.screen_traces", "false"));
    REQUIRE(Assign(context, "render.radia.probe.screen_iterations", "20"));
    REQUIRE(Assign(context, "render.radia.probe.screen_thickness", "0.05"));
    REQUIRE(Assign(context, "render.radia.probe.history_depth_thickness", "0.01"));
    REQUIRE(Assign(context, "render.radia.probe.mesh_trace_distance", "90"));
    REQUIRE(Assign(context, "render.radia.probe.max_ray_intensity", "5"));
    REQUIRE(Assign(context, "render.radia.probe.spatial_filter", "false"));
    REQUIRE(Assign(context, "render.radia.probe.spatial_filter.passes", "2"));
    REQUIRE(Assign(context, "render.radia.probe.spatial_filter.max_hit_angle", "20"));
    REQUIRE(Assign(context, "render.radia.probe.spatial_filter.position_scale", "500"));
    REQUIRE(Assign(context, "render.radia.probe.temporal", "false"));
    REQUIRE(Assign(context, "render.radia.probe.temporal.max_frames", "5"));
    REQUIRE(Assign(context, "render.radia.probe.temporal.distance_threshold", "0.02"));
    REQUIRE(Assign(context, "render.radia.probe.temporal.fast_update", "0.5"));
    REQUIRE(Assign(context, "render.radia.probe.temporal.moving_fraction", "0.2"));
    REQUIRE(Assign(context, "render.radia.probe.fixed_jitter", "3"));
    REQUIRE(Assign(context, "render.radia.world_probe.enabled", "false"));
    REQUIRE(Assign(context, "render.radia.world_probe.clipmaps", "3"));
    REQUIRE(Assign(context, "render.radia.world_probe.clipmap_extent", "1000"));
    REQUIRE(Assign(context, "render.radia.world_probe.clipmap_scale", "1.5"));
    REQUIRE(Assign(context, "render.radia.world_probe.grid_resolution", "32"));
    REQUIRE(Assign(context, "render.radia.world_probe.atlas_resolution", "64"));
    REQUIRE(Assign(context, "render.radia.world_probe.probe_resolution", "16"));
    REQUIRE(Assign(context, "render.radia.world_probe.trace_budget", "50"));
    REQUIRE(Assign(context, "render.radia.world_probe.keep_frames", "4"));
    REQUIRE(Assign(context, "render.radia.world_probe.reprojection_radius", "2"));
    REQUIRE(Assign(context, "render.radia.world_probe.downsample_distance", "3000"));
    REQUIRE(Assign(context, "render.radia.world_probe.spatial_filter", "false"));
    REQUIRE(Assign(context, "render.radia.world_probe.spatial_filter.max_hit_angle", "15"));
    REQUIRE(Assign(context, "render.radia.world_probe.update_all", "true"));
    REQUIRE(Assign(context, "render.radia.short_range_ao", "false"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.downsample", "1"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.slices", "4"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.steps", "5"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.foreground_fraction", "0.5"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.foreground_power", "2"));
    REQUIRE(Assign(context, "render.radia.short_range_ao.neighborhood_clamp", "3"));
    REQUIRE(Assign(context, "render.radia.reflection.enabled", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.downsample", "2"));
    REQUIRE(Assign(context, "render.radia.reflection.max_roughness", "0.3"));
    REQUIRE(Assign(context, "render.radia.reflection.max_bounces", "3"));
    REQUIRE(Assign(context, "render.radia.reflection.foliage_max_roughness", "0.2"));
    REQUIRE(Assign(context, "render.radia.reflection.roughness_fade", "0.2"));
    REQUIRE(Assign(context, "render.radia.reflection.sampling_bias", "0.3"));
    REQUIRE(Assign(context, "render.radia.reflection.max_ray_intensity", "20"));
    REQUIRE(Assign(context, "render.radia.reflection.screen_traces", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.screen_traces.iterations", "30"));
    REQUIRE(Assign(context, "render.radia.reflection.screen_traces.thickness", "0.01"));
    REQUIRE(Assign(context, "render.radia.reflection.screen_traces.history_thickness", "0.02"));
    REQUIRE(Assign(context, "render.radia.reflection.scene_color_at_hit", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.distant_screen_traces", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.distant_screen_traces.max_distance", "1000"));
    REQUIRE(Assign(context, "render.radia.reflection.reconstruction", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.reconstruction.samples", "6"));
    REQUIRE(Assign(context, "render.radia.reflection.reconstruction.radius", "4"));
    REQUIRE(Assign(context, "render.radia.reflection.temporal", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.temporal.max_frames", "8"));
    REQUIRE(Assign(context, "render.radia.reflection.temporal.clamp_scale", "2"));
    REQUIRE(Assign(context, "render.radia.reflection.temporal.distance_threshold", "0.05"));
    REQUIRE(Assign(context, "render.radia.reflection.spatial_filter", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.spatial_filter.radius", "6"));
    REQUIRE(Assign(context, "render.radia.reflection.spatial_filter.samples", "7"));
    REQUIRE(Assign(context, "render.radia.reflection.feedback", "false"));
    REQUIRE(Assign(context, "render.radia.reflection.front_layer", "true"));
    REQUIRE(Assign(context, "render.radia.reflection.front_layer.allowed", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.enabled", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.reflections", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.grid_pixel_size", "16"));
    REQUIRE(Assign(context, "render.radia.translucency.end_distance", "4000"));
    REQUIRE(Assign(context, "render.radia.translucency.trace", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.rays", "2"));
    REQUIRE(Assign(context, "render.radia.translucency.ray_directions", "4"));
    REQUIRE(Assign(context, "render.radia.translucency.max_ray_intensity", "10"));
    REQUIRE(Assign(context, "render.radia.translucency.depth_offset", "-1"));
    REQUIRE(Assign(context, "render.radia.translucency.depth_offset_threshold", "2"));
    REQUIRE(Assign(context, "render.radia.translucency.spatial_filter", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.spatial_filter.samples", "2"));
    REQUIRE(Assign(context, "render.radia.translucency.spatial_filter.deviation", "3"));
    REQUIRE(Assign(context, "render.radia.translucency.temporal", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.temporal.jitter", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.temporal.history_weight", "0.5"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe", "false"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.clipmap_extent", "1500"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.clipmap_scale", "1.5"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.grid_resolution", "32"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.probe_resolution", "16"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.atlas_resolution", "64"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.trace_budget", "50"));
    REQUIRE(Assign(context, "render.radia.translucency.world_probe.reprojection_radius", "5"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.probes", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.reflections", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.direct_shadows", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.radiosity", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.world_probes", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.translucency_volume", "false"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.short_range_occlusion", "true"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.bias", "0.5"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.normal_bias", "0.25"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.pullback", "4"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.shadow_bias", "2"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.shadow_end_bias", "3"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.lighting_mode", "2"));
    REQUIRE(Assign(context, "render.radia.hardware_ray_tracing.hit_lighting.shadow_mode", "1"));
    REQUIRE(Assign(context, "render.radia.visualize.card_distance", "750"));
    REQUIRE(Assign(context, "render.radia.visualize.card_index", "4"));
    REQUIRE(Assign(context, "render.radia.visualize.card_direction", "2"));
    REQUIRE(Assign(context, "render.radia.visualize.mesh_trace_distance", "0"));
    REQUIRE(Assign(context, "render.radia.visualize.finest_pages", "false"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());

    const render::RendererSystemSettings system = render::RendererSystemSettingsFromCVars();
    CHECK(!system.occlusion && !system.contactShadows);
    CHECK(system.shadows.csmMaxCascades == 2 && system.shadows.csmResolution == 256);
    CHECK(system.shadows.casterRadiusThreshold == 0.25f);
    CHECK(system.shadows.spotDepthBias == 7.0f && system.shadows.maxLocalLights == 3);
    // Release는 늘 끈다(43.5h절).
    CHECK(system.shadows.idleMovables.seconds ==
          (render::IdleMovableShadowsEnabled ? 30.0f : 0.0f));
    CHECK(!render::IdleMovableShadowsEnabled || system.shadows.idleMovables.draws == 5);
    CHECK(system.shadows.quality == 2 && !system.shadows.perObject);
    CHECK(system.particles.maxValues == 1024 && system.particles.radixSortThreshold == -1);
    CHECK(!system.particles.ribbonTessellation && system.particles.ribbonMaxTessellation == 8);
    CHECK(system.particles.ribbonMaxScreenError == 0.25f &&
          system.particles.ribbonMinError == 2.0f);
    CHECK(system.particles.ribbonMinAngle > 1.57f && system.particles.ribbonMinAngle < 1.58f);
    CHECK(system.shadows.objectDepthBias == 5.0f && system.shadows.maxObjects == 9);
    CHECK(system.shadows.objectMaxStationaryDistance == 1234.0f);
    CHECK(system.shadows.objectPreshadowResolutionFactor == 0.25f);
    CHECK(system.shadows.objectPreshadowFadeResolution == 24);
    CHECK(system.shadows.objectPreshadowMinResolution == 12);
    CHECK(system.shadows.unbuilt.distance == 5000.0f && system.shadows.unbuilt.cascades == 2 &&
          !system.shadows.unbuilt.previewInGame);
    CHECK(system.roughRefraction.blur && !system.roughRefraction.temporalAntiAliasing);
    CHECK(system.roughRefraction.maxScreenPercent == 10.0f);
    CHECK(system.roughRefraction.maxLuminance == 4.0f);
    CHECK(system.roughRefraction.dithering == 0.0f);
    CHECK(system.layeredRoughRefraction.enabled);
    CHECK(system.layeredRoughRefraction.blurScale == 2.0f);
    CHECK(system.roughDiffuse);
    CHECK(system.screenSpaceReflectionQuality == 1 && system.screenSpaceReflectionTemporal);
    CHECK(system.forwardScreenSpaceReflectionIntensity == 0.0f);
    CHECK(system.reflectionCapturesPerFrame == 0);
    CHECK(system.reflectionCaptureUpdate.continuous);
    CHECK(system.reflectionCaptureUpdate.fadeInTime == 2.0f);
    CHECK(system.reflectionCaptureUpdate.smoothBlendTime == 0.0f);
    CHECK(system.lightAtlases.profileResolution == 512 && system.lightAtlases.maxProfiles == 4);
    CHECK(system.lightAtlases.rectLightMaxResolution == 1024);
    CHECK(system.lightDistance.minScreenRadius == 0.5f);
    CHECK(system.lightDistance.maxDrawDistanceScale == 0.25f);
    CHECK(system.viewDistanceScale == 0.5);
    CHECK(!system.polyte.enabled && !system.polyte.allowMasked && !system.polyte.allowSkinned &&
          !system.polyte.materialOverrides && system.polyte.streamingPoolMb == 64 &&
          system.polyte.loadAllPages);
    CHECK(system.polyte.maxPixelsPerEdge == 2.0f &&
          system.polyte.minPixelsPerEdgeHardware == 16.0f && !system.polyte.computeRaster);
    CHECK(system.polyte.maxNodes == 4096 && system.polyte.maxCandidateClusters == 8192 &&
          system.polyte.maxVisibleClusters == 2048 && system.polyte.maxMaterialClusters == 1024);
    CHECK(!system.polyte.tessellation && system.polyte.dicingRate == 4.0f &&
          system.polyte.dicingStatistics && system.polyte.maxPatches == 2048 &&
          system.polyte.maxMicroTriangles == 8192);
    CHECK(!system.distanceFields.enabled && system.distanceFields.keepScene);
    CHECK(system.distanceFields.atlasMaxDepth == 16 && system.distanceFields.forceMips == 2);
    CHECK(system.distanceFields.uploadLimitBytes == 65536);
    CHECK(system.distanceFields.surfaceExpand == 1.0f);
    CHECK(system.distanceFields.visualizeMonochrome);
    render::GlobalDistanceFieldSettings globalField;
    globalField.keep = true;
    globalField.keepObjectGrid = true;
    globalField.resolution = 84;
    globalField.clipmapExtent = 1000.0f;
    globalField.clipmaps = 3;
    globalField.updatesPerFrame = 1;
    globalField.staggeredUpdates = false;
    globalField.partialUpdates = false;
    globalField.freeze = true;
    globalField.separateStatic = false;
    globalField.occupancy = 0.5f;
    globalField.minMeshRadius = 5.0f;
    globalField.minMeshRadiusVoxels = 2.0f;
    globalField.objectsPerCell = 64;
    globalField.mipFactor = 2;
    globalField.recompositeStreamed = false;
    globalField.terrain = false;
    globalField.terrainThickness = 6.0f;
    globalField.fastCamera = true;
    globalField.cameraOffsetDecay = 0.25f;
    globalField.coveredExpandScale = 2.0f;
    globalField.notCoveredExpandScale = 0.5f;
    globalField.notCoveredMinStepScale = 3.0f;
    globalField.ditheredStepThreshold = 0.25f;
    globalField.ditheredTraceThreshold = 0.75f;
    CHECK(system.distanceFields.global == globalField);
    render::RadiaSettings radia;
    radia.enabled = false;
    radia.keepScene = true;
    radia.fastCamera = true;
    radia.minCardSize = 20.0f;
    radia.atlasSize = 2048;
    radia.capturesPerFrame = 100;
    radia.captureFactor = 16.0f;
    radia.captureMargin = 500.0f;
    radia.removesPerFrame = 32;
    radia.refreshFraction = 0.25f;
    radia.invalidation = false;
    radia.texelDensityScale = 50.0f;
    radia.maxTexelDensity = 0.5f;
    radia.minResolution = 8;
    radia.orthographicMinResolution = 0;
    radia.maxResolution = 256;
    radia.fixedResolution = 64;
    radia.keepUnusedFrames = 32;
    radia.terrainMargin = 25.0f;
    radia.terrainTraceSteps = 48;
    radia.terrainTraceBias = 0.5f;
    radia.recaptureEveryFrame = true;
    radia.placement = render::RadiaPlacementSettings{750.0f, 4, 2};
    radia.visualize = render::RadiaVisualizeSettings{0.0f, false};
    radia.freeze = true;
    radia.dilation = render::RadiaDilation::MostlyTwoSided;
    radia.cachedExposure = 3.0f;
    radia.traceDistanceScale = 0.5f;
    radia.layeredClosures = 2;
    radia.lighting = render::RadiaLightingSettings{false, 8.0f,   2.0f, false, 3.0f,
                                                   1.5f,  400.0f, 64,   -1.0f, true};
    radia.radiosity = render::RadiaRadiositySettings{false, 16.0f, 2,    8,     2, false, 50.0f,
                                                     10.0f, 3.0f,  6.0f, false, 8, 1};
    radia.feedback = render::RadiaFeedbackSettings{false, 8, 0.5f, 4};
    radia.probe = render::RadiaProbeSettings{8,     4,     false, 0.25f, false, 0.2f, false, 20,
                                             0.05f, 0.01f, 90.0f, 5.0f,  false, 2,    20.0f, 500.0f,
                                             false, 5,     0.02f, 0.5f,  0.2f,  3};
    radia.worldProbe = render::RadiaWorldProbeSettings{
        false, 3, 1000.0f, 1.5f, 32, 64, 16, 50, 4, 2.0f, 3000.0f, false, 15.0f, true};
    radia.occlusion = render::RadiaOcclusionSettings{false, 1, 4, 5, 0.5f, 2.0f, 3.0f};
    radia.reflection = render::RadiaReflectionSettings{
        false, 2,     0.3f,  3,     0.2f,    0.2f,  0.3f, 20.0f, false, 30,
        0.01f, 0.02f, false, false, 1000.0f, false, 6,    4.0f,  false, 8,
        2.0f,  0.05f, false, 6.0f,  7,       false, true, false};
    radia.rayTracing =
        render::RadiaRayTracingSettings{false,
                                        false,
                                        false,
                                        false,
                                        false,
                                        false,
                                        false,
                                        true,
                                        0.5f,
                                        0.25f,
                                        4.0f,
                                        2.0f,
                                        3.0f,
                                        render::RadiaRayLighting::HitLightingForReflections,
                                        render::RadiaHitShadows::Center};
    radia.translucency = render::RadiaTranslucencySettings{
        false, false, 16,    4000.0f, false, 2,       4,    10.0f, -1.0f, 2.0f, false, 2,
        3.0f,  false, false, 0.5f,    false, 1500.0f, 1.5f, 32,    16,    64,   50,    5.0f};
    CHECK(system.radia == radia);
    CHECK(!system.transientAliasing);
    CHECK(system.pipelineCreation.hitchThresholdMs == 7 && system.pipelineCreation.report);
    CHECK((system.pipelinePrewarm == render::PipelinePrewarmSettings{false, 3, true, false}));
    CHECK(system.volumeLightmapMaxUploadKib == 64);
    CHECK(system.volumeLightmapSamples.radiusScale == 0.02f);
    CHECK(system.volumeLightmapSamples.minScreenFraction == 0.004f);
    CHECK((system.lightmapDensity.ideal == 0.5f && system.lightmapDensity.max == 2.0f));
    CHECK(!system.lightAtlases.lightFunctions && system.lightAtlases.maxLightFunctionLights == 2);

    render::RendererStartupSettings startup = render::RendererStartupSettingsFromCVars();
    CHECK(startup.project == render::ProjectShaderSettings{});
    CHECK(!startup.meshDistanceFieldsCooked);
    startup.project.clearCoatBottomNormal = true;
    startup.meshDistanceFieldsCooked = true;
    render::RendererDesc desc;
    render::RendererGpuDesc gpuDesc;
    render::ApplyRendererStartupSettings(startup, desc, gpuDesc);
    CHECK(desc.reflectionCaptureResolution == 256);
    CHECK(!gpuDesc.depthPrepass && gpuDesc.clearCoatBottomNormal && !gpuDesc.irisNormal);
    CHECK(gpuDesc.meshDistanceFieldsCooked);
}

namespace {

// 품질 등급이 정하는 값이다(37.5q절 — UE BaseScalability.ini의 r.Lumen·r.LumenScene 값). 등급이
// 정하지 않는 값은 기본값이다.
void ApplyGlobalIlluminationLevel(int32 level, render::RadiaSettings& out) noexcept {
    switch (level) {
    case 0:
        out.enabled = false;
        break;
    case 1:
        out.enabled = true;
        out.atlasSize = 2048;
        out.texelDensityScale = 50.0f;
        out.minResolution = 2;
        out.maxResolution = 256;
        out.lighting.directUpdateFactor = 128.0f;
        out.lighting.meshDistanceFields = false;
        out.radiosity.updateFactor = 128.0f;
        out.radiosity.probeSpacing = 4;
        out.radiosity.probeResolution = 3;
        out.probe.downsample = 32;
        out.probe.traceResolution = 8;
        out.probe.meshTraceDistance = 0.0f;
        out.worldProbe.probeResolution = 16;
        out.worldProbe.traceBudget = 100;
        out.occlusion.downsample = 1;
        out.occlusion.slices = 1;
        out.occlusion.foregroundPower = 1.5f;
        out.translucency.gridPixelSize = 128;
        out.translucency.trace = false;
        out.translucency.rays = 3;
        out.translucency.spatialFilter = false;
        out.translucency.probeGridResolution = 12;
        out.translucency.probeResolution = 8;
        out.translucency.probeTraceBudget = 30;
        break;
    case 2:
        out.enabled = true;
        out.atlasSize = 3584;
        out.texelDensityScale = 100.0f;
        out.minResolution = 4;
        out.maxResolution = 512;
        out.lighting.directUpdateFactor = 64.0f;
        out.lighting.meshDistanceFields = false;
        out.radiosity.updateFactor = 128.0f;
        out.radiosity.probeSpacing = 8;
        out.radiosity.probeResolution = 3;
        out.probe.downsample = 32;
        out.probe.traceResolution = 8;
        out.probe.meshTraceDistance = 0.0f;
        out.worldProbe.probeResolution = 16;
        out.worldProbe.traceBudget = 100;
        out.occlusion.downsample = 2;
        out.occlusion.slices = 2;
        out.occlusion.foregroundPower = 1.5f;
        out.translucency.gridPixelSize = 64;
        out.translucency.trace = false;
        out.translucency.rays = 3;
        out.translucency.spatialFilter = true;
        out.translucency.probeGridResolution = 24;
        out.translucency.probeResolution = 8;
        out.translucency.probeTraceBudget = 70;
        break;
    case 3:
        out.enabled = true;
        out.atlasSize = 4096;
        out.texelDensityScale = 100.0f;
        out.minResolution = 2;
        out.maxResolution = 512;
        out.lighting.directUpdateFactor = 32.0f;
        out.lighting.meshDistanceFields = true;
        out.radiosity.updateFactor = 64.0f;
        out.radiosity.probeSpacing = 4;
        out.radiosity.probeResolution = 4;
        out.probe.downsample = 16;
        out.probe.traceResolution = 8;
        out.probe.meshTraceDistance = 180.0f;
        out.worldProbe.probeResolution = 32;
        out.worldProbe.traceBudget = 150;
        out.occlusion.downsample = 1;
        out.occlusion.slices = 2;
        out.occlusion.foregroundPower = 1.0f;
        out.translucency.gridPixelSize = 32;
        out.translucency.trace = true;
        out.translucency.rays = 3;
        out.translucency.spatialFilter = true;
        out.translucency.probeGridResolution = 24;
        out.translucency.probeResolution = 8;
        out.translucency.probeTraceBudget = 100;
        break;
    case 4:
        out.enabled = true;
        out.atlasSize = 4096;
        out.texelDensityScale = 100.0f;
        out.minResolution = 2;
        out.maxResolution = 512;
        out.lighting.directUpdateFactor = 32.0f;
        out.lighting.meshDistanceFields = true;
        out.radiosity.updateFactor = 64.0f;
        out.radiosity.probeSpacing = 4;
        out.radiosity.probeResolution = 4;
        out.probe.downsample = 8;
        out.probe.traceResolution = 16;
        out.probe.meshTraceDistance = 180.0f;
        out.worldProbe.probeResolution = 32;
        out.worldProbe.traceBudget = 350;
        out.occlusion.downsample = 1;
        out.occlusion.slices = 2;
        out.occlusion.foregroundPower = 1.0f;
        out.translucency.gridPixelSize = 32;
        out.translucency.trace = true;
        out.translucency.rays = 4;
        out.translucency.spatialFilter = true;
        out.translucency.probeGridResolution = 24;
        out.translucency.probeResolution = 16;
        out.translucency.probeTraceBudget = 350;
        break;
    default:
        break;
    }
}

void ApplyReflectionLevel(int32 level, render::RadiaSettings& out) noexcept {
    switch (level) {
    case 0:
        out.reflection.enabled = false;
        break;
    case 1:
        out.reflection.enabled = false;
        break;
    case 2:
        out.reflection.enabled = true;
        out.reflection.downsample = 2;
        out.reflection.foliageMaxRoughness = 0.2f;
        out.reflection.reconstructionSamples = 3;
        out.reflection.frontLayerAllowed = false;
        break;
    case 3:
        out.reflection.enabled = true;
        out.reflection.downsample = 1;
        out.reflection.foliageMaxRoughness = 0.4f;
        out.reflection.reconstructionSamples = 5;
        break;
    case 4:
        out.reflection.enabled = true;
        out.reflection.downsample = 1;
        out.reflection.foliageMaxRoughness = 0.4f;
        out.reflection.reconstructionSamples = 5;
        out.reflection.frontLayer = true;
        break;
    default:
        break;
    }
}

} // namespace

// 가상 텍스처의 설정이 묶음에 닿고, 에디터의 예산은 따로 읽는다(Docs/Design/VirtualTexture 3.7절).
TEST(RendererSystemSettings_VirtualTextureCVars) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const auto virtualTexture = []() noexcept {
        return render::RendererSystemSettingsFromCVars().virtualTexture;
    };
    const render::RuntimeVirtualTextureSettings defaults;
    render::RuntimeVirtualTextureSettings read = virtualTexture();
    CHECK(read.enabled && read.tileCountBias[0] == 0 && read.tileCountBias[2] == 0);
    CHECK(!read.showStatistics);
    CHECK(read.textures.poolSizeMegabytes == defaults.textures.poolSizeMegabytes);
    CHECK(read.textures.budget.pages == 2 && read.textures.budget.continuousUpdates == 1);
    CHECK(read.textures.budget.cellChanges == 4);
    render::UseEditorVirtualTextureBudget(read);
    CHECK(read.textures.budget.pages == 32 && read.textures.budget.continuousUpdates == 8);
    CHECK(read.textures.budget.cellChanges == 32);
    CHECK(read.textures.budget.lockedPages == defaults.textures.budget.lockedPages);

    REQUIRE(Assign(context, "render.virtual_texture.enabled", "false"));
    REQUIRE(Assign(context, "render.virtual_texture.stats", "true"));
    REQUIRE(Assign(context, "render.virtual_texture.feedback_tile_size", "8"));
    REQUIRE(Assign(context, "render.virtual_texture.max_pages_per_frame", "3"));
    REQUIRE(Assign(context, "render.virtual_texture.max_pages_per_frame_in_editor", "5"));
    REQUIRE(Assign(context, "render.virtual_texture.max_locked_pages_per_frame", "7"));
    REQUIRE(Assign(context, "render.virtual_texture.max_continuous_updates_per_frame", "9"));
    REQUIRE(
        Assign(context, "render.virtual_texture.max_continuous_updates_per_frame_in_editor", "11"));
    REQUIRE(Assign(context, "render.virtual_texture.max_cell_changes_per_frame", "6"));
    REQUIRE(Assign(context, "render.virtual_texture.max_cell_changes_per_frame_in_editor", "10"));
    REQUIRE(Assign(context, "render.virtual_texture.page_free_threshold", "13"));
    REQUIRE(Assign(context, "render.virtual_texture.dirty_keep_mapped_frames", "17"));
    REQUIRE(Assign(context, "render.virtual_texture.pool_size_mb", "128"));
    REQUIRE(Assign(context, "render.virtual_texture.mip_bias", "1.5"));
    REQUIRE(Assign(context, "render.virtual_texture.max_anisotropy", "4"));
    REQUIRE(Assign(context, "render.virtual_texture.tile_count_bias_0", "-1"));
    REQUIRE(Assign(context, "render.virtual_texture.tile_count_bias_1", "-2"));
    REQUIRE(Assign(context, "render.virtual_texture.tile_count_bias_2", "-3"));
    REQUIRE(context.Sync());
    read = virtualTexture();
    CHECK(!read.enabled && read.showStatistics);
    CHECK(read.textures.feedbackTileSize == 8 && read.textures.poolSizeMegabytes == 128);
    CHECK(read.textures.mipBias == 1.5f && read.textures.maxAnisotropy == 4);
    CHECK(read.textures.budget.pages == 3 && read.textures.budget.lockedPages == 7);
    CHECK(read.textures.budget.continuousUpdates == 9 && read.textures.budget.cellChanges == 6);
    CHECK(read.textures.budget.pageFreeThreshold == 13);
    CHECK(read.textures.budget.dirtyKeepFrames == 17);
    CHECK(read.TileCountBias(0) == -1 && read.TileCountBias(1) == -2);
    CHECK(read.TileCountBias(2) == -3);
    CHECK(read.TileCountBias(render::NoVirtualTextureScalabilityGroup) == 0);
    render::UseEditorVirtualTextureBudget(read);
    CHECK(read.textures.budget.pages == 5 && read.textures.budget.continuousUpdates == 11);
    CHECK(read.textures.budget.cellChanges == 10);
}

// 두 품질 묶음은 서로 다른 값을 정한다. 기본 등급은 설정의 기본값과 같다.
TEST(RendererSystemSettings_IndirectQualityGroups) {
    const uint32 screenSpaceQuality[render::QualityGroupLevels] = {0, 2, 2, 3, 4};
    for (int32 level = 0; level < render::QualityGroupLevels; ++level) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        // 두 묶음에 다른 등급을 준다.
        const int32 reflections = render::QualityGroupLevels - 1 - level;
        const char gi[2] = {static_cast<char>('0' + level), '\0'};
        const char reflection[2] = {static_cast<char>('0' + reflections), '\0'};
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "quality.global_illumination", gi));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "quality.reflections",
                                      reflection));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::RadiaSettings expected;
        ApplyGlobalIlluminationLevel(level, expected);
        ApplyReflectionLevel(reflections, expected);
        const render::RendererSystemSettings system = render::RendererSystemSettingsFromCVars();
        CHECK(system.radia == expected);
        CHECK(system.screenSpaceReflectionQuality == screenSpaceQuality[reflections]);
        CHECK(system.rayTracedGi.enabled == (level > 0));
    }

    render::RadiaSettings epic;
    ApplyGlobalIlluminationLevel(render::DefaultQualityGroupLevel, epic);
    ApplyReflectionLevel(render::DefaultQualityGroupLevel, epic);
    CHECK(epic == render::RadiaSettings{});
}

// 직접 준 값이 묶음보다 강하고, 없는 등급은 거부한다.
TEST(RendererSystemSettings_IndirectQualityYieldsToValues) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "quality.global_illumination", "5"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "quality.global_illumination", "1"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.radia.surface_cache.atlas_size", "1024"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::RendererSystemSettings system = render::RendererSystemSettingsFromCVars();
    CHECK(system.radia.atlasSize == 1024);
    CHECK(system.radia.maxResolution == 256);
}

// 프레임 설정이 렌더러에 닿는다. 장치 atlas 상한은 설정을 바꿔도 남고, 코드가 만든 범위 밖 값은
// 잘린다.
TEST(RendererSystemSettings_RendererTakesTheSettings) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator,
                              render::RendererDesc{&scheduler, render::DefaultFrameSlots});
    renderer.SetShadowAtlasDeviceLimit(4096);
    CHECK(renderer.ShadowConfig().atlasMaxSize == 4096);

    render::RendererSystemSettings system;
    system.occlusion = false;
    system.shadows.csmResolution = 512;
    system.shadows.atlasMaxSize = 16384;
    system.volumetricFog.gridPixelSize = 32;
    system.voxelConeTracing.levels = 2;
    system.lightAtlases.maxProfiles = 5;
    system.translucencyLightingVolume.dim = 1000000;
    renderer.SetSystemSettings(system);
    CHECK(!renderer.OcclusionEnabled());
    CHECK(renderer.ShadowConfig().csmResolution == 512);
    CHECK(renderer.ShadowConfig().atlasMaxSize == 4096);
    CHECK(renderer.GetVoxelConeTracingSettings().levels == 2);
    CHECK(renderer.LightAtlasConfig().maxProfiles == 5);
    CHECK(renderer.GetTranslucencyLightingVolumeSettings().dim < 1000000);

    system.shadows.atlasMaxSize = 1024;
    renderer.SetSystemSettings(system);
    CHECK(renderer.ShadowConfig().atlasMaxSize == 1024);
    renderer.SetShadowAtlasDeviceLimit(4096);
    CHECK(renderer.ShadowConfig().atlasMaxSize == 1024);
}

} // namespace renderer_system_settings_tests_file
