#pragma once

#include <Base/Types.h>
#include <RenderBase/PipelineCreationSettings.h>
#include <RenderBase/PipelinePrewarmSettings.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <Renderer/DebugPrint.h>
#include <Renderer/DistanceFieldSettings.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/GpuScene.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/LayeredRoughRefraction.h>
#include <Renderer/LightShaft.h>
#include <Renderer/LightmapDensitySettings.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/ParticleDrawSettings.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RayShadowSettings.h>
#include <Renderer/PathTracingSystemSettings.h>
#include <Renderer/RayTracedGiSettings.h>
#include <Renderer/RectLightAtlas.h>
#include <Renderer/ReflectionCapture.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RoughRefraction.h>
#include <Renderer/ScreenSpaceReflections.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/SkyLightTimeSlice.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SpecularProfileAtlas.h>
#include <Renderer/ToonProfileAtlas.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/VirtualShadowSettings.h>
#include <Renderer/VirtualTextureSettings.h>
#include <Renderer/VolumeLightmapSamples.h>
#include <Renderer/VolumeLightmapUploadPlan.h>
#include <Renderer/VolumetricFogGrid.h>
#include <Renderer/VoxelConeTracing.h>

namespace rocks::render {

struct RendererDesc;
struct RendererGpuDesc;

// 광원이 읽는 텍스처를 모은 atlas의 설정이다(Docs/Design/Renderer 53.1절 FU1). rect 광원 텍스처와
// IES profile의 한 변(px)·개수, 광원 함수 atlas를 쓰는가다. 광원 함수 slot의 크기와 수는 셰이더
// 상수라 여기 없다.
struct LocalLightAtlasSettings {
    // UE r.RectLightAtlas.MaxResolution.
    uint32 rectLightMaxResolution = RectLightAtlasMaxResolution;
    // UE r.IESAtlas.Resolution·r.IESAtlas.MaxProfileCount. 한 변은 광원 함수 slot(128)보다 작을 수
    // 없다(같은 배열의 slice를 나눠 쓴다).
    uint32 profileResolution = LightProfileAtlasResolution;
    uint32 maxProfiles = LightProfileAtlasMaxProfiles;
    // UE r.LightFunctionAtlas. 끄면 광원 함수가 걸린 광원을 광원 함수 없이 그린다.
    bool lightFunctions = true;
    // UE r.LightFunctionAtlas.MaxLightCount. 광원 함수를 쓰는 광원 수 상한이고 음수면 상한이 없다.
    int32 maxLightFunctionLights = -1;
};

// 품질 묶음 quality.global_illumination과 quality.reflections(Docs/Design/Renderer 37.5q절),
// quality.shadow(Docs/Design/VirtualShadows 13.5절)의 등급 수(Low·Medium·High·Epic·Cinematic)와
// 기본 등급이다.
inline constexpr int32 QualityGroupLevels = 5;
inline constexpr int32 DefaultQualityGroupLevel = 3;

// 실행 중에 바뀔 수 있는 렌더러 설정이다(53.1절 FU1 — 후처리 사슬·지형·볼륨 구름처럼 따로 싣는
// 설정은 뺀 나머지). 렌더 lane은 설정을 읽지 않으므로 게임 lane이
// RendererSystemSettingsFromCVars()로 만들어 프레임 packet에 싣고, 렌더 lane이
// RendererLaneScenes::SetSystemSettings로 넘긴다. 주지 않으면 RendererDesc·RendererGpuDesc 값이다.
// 기본값은 CVar 기본값과 같다. 품질 묶음에 든 값은 묶음의 기본 등급과 같다.
//
// 사용 예:
//   // 게임 lane
//   packet.settings.system = render::RendererSystemSettingsFromCVars();
//   // 렌더 lane, Record 전
//   scenes.SetSystemSettings(packet.settings.system);
struct RendererSystemSettings {
    // render.shadow.*와 render.sky_atmosphere.sample_light_shadowmap이다.
    ShadowSettings shadows;
    // render.occlusion(UE r.HZBOcclusion)이다.
    bool occlusion = true;
    // render.contact_shadows다. light grid 배치는 시작 설정이지만 이 값은 실행 중에 바뀐다.
    bool contactShadows = true;
    VolumetricFogSettings volumetricFog;
    LocalFogVolumeSettings localFogVolume;
    LightShaftSettings lightShaft;
    // render.refraction.*다(53.10절).
    RoughRefractionSettings roughRefraction;
    // render.layered_surface.rough_refraction*다(LayeredSurface 11.2절).
    LayeredRoughRefractionSettings layeredRoughRefraction;
    // render.material.rough_diffuse다(LayeredSurface 12.1절).
    bool roughDiffuse = false;
    HeterogeneousVolumeSettings heterogeneousVolume;
    TranslucencyLightingVolumeSettings translucencyLightingVolume;
    DebugPrintSettings debugPrint;
    SkyLightTimeSliceSettings skyLightTimeSlice;
    VoxelConeTracingSettings voxelConeTracing;
    // 장면 적재 뒤에 더한 반사 capture를 프레임마다 찍는 수다(0이면 전부).
    uint32 reflectionCapturesPerFrame = DefaultReflectionCapturesPerFrame;
    // render.reflection_capture.runtime_mode·fade_in_time·smooth_blend_time이다(53.9절).
    ReflectionCaptureUpdateSettings reflectionCaptureUpdate;
    // UE r.SSR.Quality·r.SSR.Temporal·r.Mobile.ScreenSpaceReflections.Intensity다.
    uint32 screenSpaceReflectionQuality = DefaultScreenSpaceReflectionQuality;
    bool screenSpaceReflectionTemporal = false;
    float forwardScreenSpaceReflectionIntensity = -1.0f;
    LocalLightAtlasSettings lightAtlases;
    // render.light.min_screen_radius·max_draw_distance_scale이다(53.4절).
    LightDistanceSettings lightDistance;
    // render.view_distance_scale이다(53.5절 — 메시 그리기 거리와 WPO 끄기 거리의 배율).
    double viewDistanceScale = 1.0;
    // render.lightmap_density.*다(보기 모드 Lightmap Density — Ignis 14.19.3절).
    LightmapDensitySettings lightmapDensity;
    // render.volume_lightmap.max_upload_kib_per_frame이다(30.6.10절 RS7e4).
    uint32 volumeLightmapMaxUploadKib = DefaultVolumeLightmapMaxUploadKib;
    // render.volume_lightmap.sample_*다(볼륨 라이트맵 표본 구 — Ignis 14.19.5절).
    VolumeLightmapSampleSettings volumeLightmapSamples;
    // render.particles.*다(53.13절).
    ParticleDrawSettings particles;
    // render.distance_fields.*다(37.5b절).
    DistanceFieldSettings distanceFields;
    // render.polyte.*다(Docs/Design/Polyte).
    PolyteSettings polyte;
    // render.virtual_shadows.*다(Docs/Design/VirtualShadows 7.3절).
    VirtualShadowSettings virtualShadows;
    // render.radia.*다(37.5f절).
    RadiaSettings radia;
    // render.ray_scene.*다(Docs/Design/RayScene 4.5절).
    RaySceneSettings rayScene;
    // render.ray_shadows.*다(Docs/Design/RayScene 7장).
    RayShadowSettings rayShadows;
    // render.ray_traced_gi.*다(Docs/Design/RayScene 9.3.6절).
    RayTracedGiSettings rayTracedGi;
    // render.path_tracing.*다(Docs/Design/RayScene 10.9절).
    PathTracingSystemSettings pathTracing;
    // render.virtual_texture.*다(Docs/Design/VirtualTexture 3.7절).
    RuntimeVirtualTextureSettings virtualTexture;
    // render.graph.transient_aliasing(UE r.RDG.TransientAllocator)이다. 그래프를 만드는 쪽이
    // GraphResourcePool::SetTransientAliasing으로 넘긴다.
    bool transientAliasing = true;
    // render.pipeline.*다(Docs/Design/PipelinePrewarm 4장). 프레임을 그리는 쪽이 엔진 렌더 자원의
    // PipelineCreationLog::ApplySettings로 넘긴다.
    PipelineCreationSettings pipelineCreation;
    // render.pipeline_prewarm*다(같은 문서 10장). 프레임을 그리는 쪽이 엔진 렌더 자원의
    // PipelineCompiler::ApplySettings로 넘긴다.
    PipelinePrewarmSettings pipelinePrewarm;
};

// 지금 스레드에 묶인 CVar snapshot에서 읽는다. 설정이 묶이지 않은 스레드에서 부르면 Fatal이다.
ROCKS_RENDERER_API RendererSystemSettings RendererSystemSettingsFromCVars() noexcept;

// 렌더러를 만들 때 한 번 정하는 설정이다(53.1절 FU1). 쿠킹 매니페스트에서 오는 마지막 둘을 뺀
// 칸은 시작 CVar(BootCVar)다.
//
// 사용 예(호스트 — 설정이 묶인 스레드):
//   render::RendererStartupSettings startup = render::RendererStartupSettingsFromCVars();
//   startup.project = render::ProjectShaderSettingsFrom(assets.Manifest().shaderSettings);
//   startup.meshDistanceFieldsCooked =
//       render::MeshDistanceFieldsCooked(assets.Manifest().shaderSettings);
//   // 처리기 생성자
//   render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
//   render::RendererGpuDesc gpuDesc;
//   render::ApplyRendererStartupSettings(startup, desc, gpuDesc);
struct RendererStartupSettings {
    uint32 gpuSceneCapacity = DefaultGpuSceneMaxInstances;
    // contactShadows 칸은 RendererSystemSettings가 정한다.
    LightGridSettings lightGrid;
    bool supportPrimitiveAlphaHoldout = false;
    uint32 maxReflectionCaptures = DefaultMaxReflectionCaptures;
    uint32 reflectionCaptureResolution = DefaultReflectionCaptureResolution;
    bool depthPrepass = true;
    bool dbufferDecals = true;
    bool layeredSurfaceStorage = true;
    uint32 toonProfileResolution = DefaultToonProfileResolution;
    uint32 specularProfileResolution = DefaultSpecularProfileResolution;
    bool toonUnifiedDiffuse = false;
    bool toonReflectionQuantization = false;
    uint32 msaaSampleCount = 1;
    ProjectShaderSettings project;
    bool meshDistanceFieldsCooked = false;
};

// 시작 CVar에서 읽는다. project와 meshDistanceFieldsCooked는 기본값이다(호스트가 쿠킹
// 매니페스트에서 채운다). 설정이 묶이지 않은 스레드에서 부르면 Fatal이다.
ROCKS_RENDERER_API RendererStartupSettings RendererStartupSettingsFromCVars() noexcept;

// settings를 두 desc의 같은 칸에 옮긴다. 다른 칸은 그대로 둔다.
ROCKS_RENDERER_API void ApplyRendererStartupSettings(const RendererStartupSettings& settings,
                                                     RendererDesc& desc,
                                                     RendererGpuDesc& gpuDesc) noexcept;

} // namespace rocks::render
