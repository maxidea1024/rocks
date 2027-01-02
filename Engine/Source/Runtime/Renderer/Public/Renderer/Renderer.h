#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/ReflectionCapture.h>
#include <Renderer/ReflectionCaptureTable.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/DebugPrint.h>
#include <Renderer/DrawDistance.h>
#include <Renderer/EditorPickPlan.h>
#include <Renderer/GpuScene.h>
#include <Renderer/HeightFog.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/ForwardLightRecords.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceLodSelection.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightShaft.h>
#include <Renderer/LayeredRoughRefraction.h>
#include <Renderer/RoughRefraction.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/ParticleDrawTable.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <Renderer/VolumetricFog.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/PolyteListRows.h>
#include <Renderer/PolyteViewRows.h>
#include <Renderer/PostChainSettings.h>
#include <Renderer/PostExposureReadback.h>
#include <Renderer/PostMaterials.h>
#include <Renderer/RectLightAtlas.h>
#include <Renderer/RendererDistanceFields.h>
#include <Renderer/RendererPolyte.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RadiaLightingUpdate.h>
#include <Renderer/RendererRadia.h>
#include <Renderer/RayShadowLights.h>
#include <Renderer/RayShadowSettings.h>
#include <Renderer/PathTracingSystemSettings.h>
#include <Renderer/PathTracingVolumes.h>
#include <Renderer/RayTracedGiSettings.h>
#include <Renderer/RendererRayScenes.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/RenderToonProfileTable.h>
#include <Renderer/SparseVolumeTextureStreaming.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/SimpleElementVertices.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/StaticShadowCaps.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/TerrainDrawItem.h>
#include <Renderer/TerrainFrame.h>
#include <Renderer/TerrainPolyteChoice.h>
#include <Renderer/TerrainRenderSettings.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucentShadows.h>
#include <RendererShaders/RendererShaderParameters.h>

// 렌더러다(Docs/Design/Renderer 22장, 4.2절). 렌더 lane이 프레임 packet을 받아 장면 변경을 적용하고
// view마다 행렬·View 상수 CPU 값·가시 행을 만든다. GPU Scene·pass는 RS0a2c–d가 더한다.
//
// 적용 순서(22.2절): 메시 추가 → 인스턴스 제거 → 인스턴스 추가 → 변환 갱신 → 플래그 갱신 → 메시
// 제거. 메시 명령의 계약 위반(잘못된 desc, 살아 있는 index, stale id, 사용 중 메시 제거)은 그
// 명령만 무시하고 Log Error다. 장면은 packet의 장면 id로 처음 볼 때 만든다(결정 RA2 — 장면 id마다
// 하나). view 계약 위반(ValidateViewDesc, 같은 packet 중복 id)은 그 view만 빼고 Log Error다.
//
// ViewHistory(22.4절)는 (장면 id, ViewId)마다 직전 view를 담는다. 이전 = 현재인 경우: 처음, cut, 그
// 장면의 직전 적용에 그 view가 없었음. 마지막으로 온 뒤 장면 적용이 ViewHistoryIdleFrames번을
// 넘으면 history를 버린다. 같은 packet에 같은 ViewId가 다시 오면 앞 view의 검사 결과와 상관없이 뒤
// view를 뺀다.
//
// 사용 예(렌더 lane):
//   render::Renderer renderer(allocator, {&scheduler, lane.FrameSlots()});
//   if (auto applied = renderer.ApplyFrame(packet, context.FrameNumber()); !applied) { ... }
//   for (const render::RenderViewResult& view : renderer.Views()) { ... }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

struct TerrainBatchSource;
struct UnmaskedReceivers;

// 실시간 sky light capture 구름 face 하나다(Docs/Design/Renderer 44.5f절 VC6d1 — UE
// ReflectionEnvironmentRealTimeCapture.cpp:627–681). capture 위치·90°·near 5 cm·저해상도 view와 그
// View 상수, 추적 상수(반사 표본 수, 직접 배치 좌표, 추적 안 height fog, 발광 상한 64512, 공중 원근
// 끔 — VC6d2 전)다. RendererGpu가 이 값으로 구름을 추적해 capture cube face에 합성한다.
struct SkyCloudCaptureFace {
    RenderView view;
    ViewConstants constants{};
    VolumetricCloudConstants cloudConstants{};
};

// 장면 sky light 프레임 값이다(Docs/Design/Renderer 30.2절 RS7a2 — 마지막 ApplyFrame 장면).
// RendererGpu가 capture(다시 찍을지는 RendererGpu의 장면 상태가 정한다)와 셰이딩 상수에 쓴다.
struct SkyLightFrame {
    // sky light가 있는가다(SpecifiedCubemap은 쓸 수 있는 cube가 있을 때만 — 30.3절 RS7b5b, desc의
    // realTimeCapture는 지정 cube면 거짓으로 둔다).
    bool present = false;
    RenderSkyLightDesc desc;
    // capture 위치의 대기·안개 상수(있을 때만 — 30.2절 capture 위치 상수)다.
    bool atmosphere = false;
    bool fog = false;
    SkyAtmosphereConstants atmosphereConstants{};
    // capture 위치의 대기 view 값(atmosphereConstants를 만든 값 — 360 AP 볼륨의 CPU 참조가 쓴다,
    // 44.5f절 VC6d2)이다.
    SkyAtmosphereViewData atmosphereView;
    HeightFogConstants fogConstants = NoHeightFogConstants();
    // cube 크기(ResolveSkyLightCubemapResolution), capture 노출(real-time 2⁻⁴, 아니면 1)과 셰이딩
    // 색 보정(1 ÷ 노출)이다.
    uint32 resolution = 0;
    float exposure = 1.0f;
    float colorScale = 1.0f;
    // CapturedScene을 capture view가 찍는가(실시간이 아닌 sky — 30.3절 RS7b5c2, 하늘 메시가 있는
    // 실시간 sky — 53.2절 FU2. capture CS를 돌리지 않는다)와, 그 view가 하늘 메시만 그리는
    // 실시간 capture인가와, 이번 프레임에 그 face view 6개가 Views()의 firstCaptureView부터
    // 있는가다.
    bool sceneCapture = false;
    bool skyMeshes = false;
    bool captureViews = false;
    uint32 firstCaptureView = 0;
    // 그 view의 near(cm — 문턱 거리, capture 근평면보다 작으면 근평면)다.
    double captureNearPlane = 0.0;
    // 실시간 capture 구름(44.5f절 VC6d1)이다: 그리는가(실시간 capture — 지정 cube 아님, 구름
    // present·설정 켬·머티리얼 있음·visibleInRealTimeSkyCaptures — renderInMainPass는 보지 않는다),
    // 머티리얼, 설정, 추적 안 height fog 상수(capture 위치 관측 높이 — 안개 표시 마커는 보지
    // 않는다, 장면 height fog가 없으면 NoHeightFogConstants), face
    // 여섯(ReflectionCaptureFaceRotation 순 — face 픽셀 = cube texel)이다.
    bool cloud = false;
    RenderMaterialId cloudMaterial;
    VolumetricCloudSettings cloudSettings{};
    HeightFogConstants cloudFogConstants = NoHeightFogConstants();
    SkyCloudCaptureFace cloudFaces[ReflectionCaptureFaceCount];
    // capture 구름의 불투명 그림자(44.5f절 VC6d3 — UE ShadowFromOpaque)다: 읽는가와 주
    // view(capture가 아닌 첫 view)의 대기 광원 0 cascade(구름 불투명 그림자와 같은 단)를 capture
    // 위치 기준으로 묶은 그림자 view 데이터다(face 구름 상수 cloudOpaqueShadow.x = 0이 이 데이터를
    // 가리킨다).
    // cloudVirtualShadow면 지난 프레임의 가상 그림자 표를 읽는다(Docs/Design/VirtualShadows 8.4절).
    // 이때 데이터는 비어 있고 face 구름 상수가 맵 번호와 차이를 담는다.
    bool cloudOpaqueShadow = false;
    bool cloudVirtualShadow = false;
    shader::ShaderFloat4 cloudOpaqueShadowData[ShadowViewFloat4Count] = {};
};

// 두 sky light 값이 같은 capture를 내는가다(30.2절 — 실시간이 아닌 sky는 desc가 바뀔 때만 다시
// 찍는다). 색·세기는 셰이딩 상수라 비교하지 않고, 지정 cube는 위치를 비교하지 않는다(UE도 sky
// light transform 변경은 capture를 dirty로 만들지 않는다 — 30.3절 RS7b5b). skyDistanceThreshold는
// 장면 capture view의 near다(30.3절 RS7b5c2).
ROCKS_RENDERER_API bool SameSkyLightCapture(const RenderSkyLightDesc& left,
                                            const RenderSkyLightDesc& right) noexcept;

// 장면 capture sky light를 다시 찍는 이유다(SkippedMeshes만 Info를 남긴다 — CubeMissing은 GPU가
// 찍은 cube를 갖고 있지 않을 때다, 30.3절 RS7b5c2).
enum class SkyLightCaptureRetry : uint8 {
    SkippedMeshes,
    CubeMissing,
};

// 이번 프레임에 찍을 반사 capture 하나다(30.3절 RS7b2 — face view 6개가 Views()의 firstView부터).
struct ReflectionCaptureFrameJob {
    uint32 row = 0;
    uint32 slot = 0;
    // capture 시점(world cm — position + captureOffset)이다.
    Vec3d capturePosition;
    // face view의 sky light 색 배율과 먼 거리(ViewDesc::maxViewDistance·finiteFarPlane)다. 실행 중
    // capture만 1·0이 아니다(53.9절).
    Vec3 skyLightScale{1.0f, 1.0f, 1.0f};
    double maxViewDistance = 0.0;
    bool finiteFarPlane = false;
    // 첫 face view 번호다(지정 cube capture는 face view가 없다).
    uint32 firstView = 0;
    // 지정 cube capture면 원본 cube·그 GPU mip 수·Z축 회전(도)이다(30.3절 RS7b5c — RendererGpu가
    // face view 대신 원본을 slot에 복사·필터한다).
    bool specified = false;
    RenderTextureRef cubemap;
    uint32 cubemapMips = 0;
    double sourceCubemapAngle = 0.0;
};

// 반사 capture를 다시 찍는 이유다(SkippedMeshes만 Info를 남긴다 — 지정 cube가 Ready가 아님은
// RendererGpu가 handle마다 Warning 한 번으로 알린다, 30.3절 RS7b5c).
enum class ReflectionCaptureRetry : uint8 {
    SkippedMeshes,
    CubemapNotReady,
};

// 마지막 ApplyFrame 장면의 반사 capture 프레임 값이다(30.3절 RS7b2·RS7b3).
struct ReflectionCaptureFrame {
    explicit ReflectionCaptureFrame(Allocator& allocator) noexcept
        : shadingDescs(allocator), shadingSlots(allocator), jobs(allocator) {
    }

    // 셰이딩 순서(정렬 — 먼저가 위) capture 값과 cube array slot·fade다(찍힌 것만).
    Array<RenderReflectionCaptureDesc> shadingDescs;
    Array<ReflectionCaptureSlotUse> shadingSlots;
    Array<ReflectionCaptureFrameJob> jobs;
    // 필요한 cube 수(섞는 옛 slot까지 가장 큰 slot + 1)와 cube 크기(RendererDesc 값을 맞춘 것)다.
    uint32 slotCount = 0;
    uint32 resolution = 0;
    // capture α(30.3절 — sky light가 있으면 문턱 거리에서 0으로)다.
    bool skyLightPresent = false;
    double skyDistanceThreshold = 0.0;
    // 이 프레임에 찍은 면(장면을 찍는 sky light의 면 포함)이 보통 메시로 그리는 삼각형
    // 수다(CountBatchTriangles).
    uint64 meshTriangles = 0;
};

// InstanceIndices 상한 기본값이다(장치 texel buffer 원소 최소 보장).
inline constexpr uint32 DefaultMaxInstanceIndices = 65536;

struct RendererDesc {
    // 가시성 ParallelFor scheduler다(렌더러보다 오래 산다, null이면 Fatal).
    WorkerScheduler* scheduler = nullptr;
    // 렌더 lane 프레임 slot 수(MinFrameSlots–MaxFrameSlots)다. 범위 밖이면 Fatal이다.
    uint32 frameSlots = 0;
    // 장면마다 GPU Scene 행 수의 상한이다(22.7절 — 버퍼는 필요한 만큼 커지고, 장치가 붙으면 장치
    // 상한과의 작은 값이다).
    uint32 gpuSceneCapacity = DefaultGpuSceneMaxInstances;
    // GPU Scene 버퍼의 처음 행 수이자 늘리는 단위다(55.4절). 0이면 Fatal이다.
    uint32 gpuSceneGrowthRows = GpuSceneGrowthRows;
    // InstanceIndices 목록 전체 상한(texelBufferElements — 최소 보장 65536)이다.
    uint32 maxInstanceIndices = DefaultMaxInstanceIndices;
    // light grid 설정(24.4절 — LightGridSettingsFromCVars)과 목록 용량
    // 상한(texelBufferElements)이다.
    LightGridSettings lightGrid{};
    uint32 maxLightGridEntries = DefaultMaxInstanceIndices;
    // 그림자 설정(26.3절 — render.shadow.*)이다.
    ShadowSettings shadows{};
    // HZB occlusion culling(27.5절 — render.occlusion, UE r.HZBOcclusion)을 쓰는가다.
    bool occlusion = true;
    // primitive alpha holdout 지원(46.5절 HO2 — render.deferred.support_primitive_alpha_holdout,
    // UE r.Deferred.SupportPrimitiveAlphaHoldout, 기본 끔)이다.
    bool supportPrimitiveAlphaHoldout = false;
    // 반사 capture(30.3절 RS7b2): 장면 상한(UE 341), cube 크기(2의 거듭제곱으로 올림, [16, 1024] —
    // 벗어나면 Warning 한 번), 프레임마다 찍는 수(0 = 대기 전부 — 첫 적재분은 이 값과 상관없이
    // 한 프레임에 모두 찍는다, 개정 628)다.
    uint32 maxReflectionCaptures = DefaultMaxReflectionCaptures;
    uint32 reflectionCaptureResolution = DefaultReflectionCaptureResolution;
    uint32 reflectionCapturesPerFrame = DefaultReflectionCapturesPerFrame;
    ReflectionCaptureUpdateSettings reflectionCaptureUpdate{};
    // view당 단순 요소 정점 상한(39.5a절 RS13a — 넘으면 뒤 요소를 빼고 Warning 한 번)이다.
    uint32 maxSimpleElementVertices = DefaultMaxSimpleElementVertices;
    // 볼륨 안개 설정(40.5a절 VF1 — VolumetricFogSettingsFromCVars)이다.
    VolumetricFogSettings volumetricFog{};
    // 지역 안개 볼륨 설정(40.5e절 LFV1 — LocalFogVolumeSettingsFromCVars)이다.
    LocalFogVolumeSettings localFogVolume{};
    // 광선 축 설정(40.5g절 LS1 — render.light_shaft.*)이다.
    LightShaftSettings lightShaft{};
    // 거친 굴절 설정(53.10절 FU10 — render.refraction.*)이다.
    RoughRefractionSettings roughRefraction{};
    // 겉층의 거친 굴절 설정(LayeredSurface 11.2절 — render.layered_surface.rough_refraction*)이다.
    LayeredRoughRefractionSettings layeredRoughRefraction{};
    // 직접광이 거친 확산을 쓰는가(LayeredSurface 12.1절 — render.material.rough_diffuse)다.
    bool roughDiffuse = false;
    // 볼륨 구름 설정(44.5a절 VC1 — VolumetricCloudSettingsFromCVars)이다.
    VolumetricCloudSettings volumetricCloud{};
    // 이종 볼륨 설정(47.5a절 HV1 — HeterogeneousVolumeSettingsFromCVars)이다.
    HeterogeneousVolumeSettings heterogeneousVolume{};
    // 반투명 조명 볼륨 설정(52.5절 TLV1·52.6절 TLV2 — TranslucencyLightingVolumeSettingsFromCVars를
    // 게임 lane에서 부른다, 렌더 lane은 CVar를 읽지 않는다)이다.
    TranslucencyLightingVolumeSettings translucencyLightingVolume{};
    // 셰이더 print 설정(52.12절 TLV7b1 — DebugPrintSettingsFromCVars를 게임 lane에서 부른다)이다.
    DebugPrintSettings debugPrint{};
    // 광원 텍스처 atlas 설정(53.1절 FU1 — render.rect_light_atlas.*·render.ies_atlas.*·
    // render.light_function_atlas*)이다.
    LocalLightAtlasSettings lightAtlases{};
};

// 그림자 view 하나의 묶음 범위(ShadowFrame::batches 안)다. local view(spot·point 면)는 정적 시전
// 물체 묶음이 앞에 오고 자주 움직이는 물체 묶음이 뒤에 온다(43.5c절 BW3a — depthStaticCount·
// materialStaticCount가 앞 몫, CSM 단은 0). 캐시를 쓰지 않으면 범위 전체를 그린다.
struct ShadowViewBatches {
    uint32 depthOffset = 0;
    uint32 depthCount = 0;
    uint32 depthStaticCount = 0;
    uint32 materialOffset = 0;
    uint32 materialCount = 0;
    uint32 materialStaticCount = 0;
    // InstanceIndices 상한 때문에 정적 몫에서 빠진 인스턴스 수다. 0이 아니면 캐시를 다시 쓰지
    // 않는다.
    uint32 staticUndrawn = 0;
    // 이 view의 정적 시전 서명(ShadowFrame::staticCasters 안의 범위)이다.
    uint32 staticCasterOffset = 0;
    uint32 staticCasterCount = 0;
    // 지형 caster(ShadowFrame::terrainDraws 안의 범위 — 45.2.9절 TNR1b3)와 그 LOD 블록
    // 번호(ShadowViewSetup::contextView의 블록)다. 지형은 정적 caster다: 나누는 view는 캐시
    // Refresh에만, 나누지 않는 view는 매 프레임 그린다.
    uint32 terrainOffset = 0;
    uint32 terrainCount = 0;
    uint32 terrainLodBlock = 0;
    // Polyte로 그리는 물체(ShadowFrame::polyteCasters 안의 범위)와 그것들이 쓰는 셰이딩 bin
    // (ShadowFrame::polyteBins 안의 범위)이다(Docs/Design/Polyte 5.8.2절). polyteStaticCount는
    // depthStaticCount와 같은 앞 몫이다.
    uint32 polyteOffset = 0;
    uint32 polyteCount = 0;
    uint32 polyteStaticCount = 0;
    uint32 polyteBinOffset = 0;
    uint32 polyteBinCount = 0;
    // 움직이지 않는 Movable 물체(ShadowFrame::idleMovables 안의 범위 — 43.5h절)다.
    uint32 idleMovableOffset = 0;
    uint32 idleMovableCount = 0;
};

// 그림자 묶음 하나에서 Polyte를 쓰는 그림자 view 수의 상한이다. 그 뒤의 view는 대체 메시로 그린다.
// 캐시를 다시 그리는 view가 culling의 view 둘을 쓰고, culling 한 번은 PolyteMaxCullViews개까지
// 받는다.
inline constexpr uint32 MaxPolyteShadowViews = 2048;

// 변환과 카메라가 그대로여도 프레임마다 그림자가 달라질 수 있는 물체인가다: skinned 인스턴스와
// 입자, 켜진 WPO 머티리얼 section이 있는 행(RenderScene::WorldOffsetActive), 화소의 모양이 달라지는
// 행(RenderScene::AnimatesPixelShape). row는 살아 있는 행이다. 가상 그림자의 층이 읽는다.
ROCKS_RENDERER_API bool ShadowCasterAnimates(const RenderScene& scene, uint32 row) noexcept;

// ShadowCasterAnimates이거나, 거리에 따라 달라지는 인스턴스 묶음(DependsOnViewDistance —
// 55.5절)인가다. atlas의 그림자 캐시가 읽는다. row는 살아 있는 행이다.
ROCKS_RENDERER_API bool ShadowCasterDeforms(const RenderScene& scene, uint32 row) noexcept;

// 그림자 캐시에서 자주 움직이는 물체인가다(43.5c절 BW3a — UE often moving: Mobility Movable ∨ 캐시
// 후보 아님). RenderInstanceMovable이거나 ShadowCasterDeforms이면 참이다. row는 살아 있는 행이다.
ROCKS_RENDERER_API bool ShadowCasterOftenMoving(const RenderScene& scene, uint32 row) noexcept;

// 그림자 하나에서 row에 쓸 크기 문턱이다. cachesStatic(정적 물체의 그림자를 저장해 두는 그림자)이면
// 자주 움직이는 물체에만 threshold를 쓰고 나머지는 0(크기로 빼지 않음)이다. 정적 물체가 잠깐 움직임
// 몫에 있는 동안(LOD가 바뀌는 중이거나 GPU 행을 기다리는 중)에도 0이다. 그래야 정적 몫으로 옮길 때
// 그림자가 생겼다 사라지지 않는다. row는 살아 있는 행이다.
ROCKS_RENDERER_API double ShadowCasterSizeThreshold(const RenderScene& scene, uint32 row,
                                                    bool cachesStatic, double threshold) noexcept;

// 자주 움직이는 물체로 보는 까닭이 RenderInstanceMovable 하나뿐인가다. Mobility를 바꾸면 그림자
// 캐시에 들 수 있다(43.5h절). row는 살아 있는 행이다.
ROCKS_RENDERER_API bool ShadowCasterMovableOnly(const RenderScene& scene, uint32 row) noexcept;

// atlas 하나를 나눠 쓰는 그림자 묶음이다(53.3절 — RS-T19). 묶음 0은 화면 view들이고 capture view는
// 하나씩 자기 묶음을 갖는다.
struct ShadowViewGroup {
    // 이 묶음을 쓰는 view 결과 범위(Renderer::Views() 안)와 그림자 view 범위(ShadowFrame::views
    // 안)다.
    uint32 firstView = 0;
    uint32 viewCount = 0;
    uint32 firstShadow = 0;
    uint32 shadowCount = 0;
    ShadowAtlasStats atlas;
};

// 장면 하나의 그림자 프레임이다(26.2–26.5절 — 마지막 ApplyFrame, CSM은 view마다·local은 묶음의
// view들이 공유).
struct ShadowFrame {
    explicit ShadowFrame(Allocator& allocator) noexcept
        : views(allocator), groups(allocator), batches(allocator), ranges(allocator),
          staticCasters(allocator), terrainDraws(allocator), polyteCasters(allocator),
          polyteBins(allocator), instanceLods(allocator), idleMovables(allocator) {
    }

    // group 묶음의 그림자 view들이다. 묶음이 없으면(아직 만들지 않은 프레임) 비었다.
    Span<const ShadowViewSetup> GroupViews(uint32 group) const noexcept {
        return group < groups.Size()
                   ? views.View().Slice(groups[group].firstShadow, groups[group].shadowCount)
                   : Span<const ShadowViewSetup>();
    }

    // 묶음마다 우선순위 순(view별 CSM → 물체별 → local → VoxelSun)이다. placed가 거짓이면 atlas에
    // 못 들어가 그림자 없이 그린다.
    Array<ShadowViewSetup> views;
    Array<ShadowViewGroup> groups;
    // 그림자 view마다의 묶음(offset은 Renderer::InstanceIndices() 안)과 범위(views와 같은 번호)다.
    Array<InstanceBatch> batches;
    Array<ShadowViewBatches> ranges;
    // local view들의 정적 시전 서명(행 순 — 범위는 ShadowViewBatches::staticCaster*)이다. 지형
    // caster는 메시 뒤에 TerrainShadowCasterRowBit | 행으로 붙는다(45.2.9절).
    Array<ShadowStaticCaster> staticCasters;
    // 그림자 view들의 지형 caster(범위는 ShadowViewBatches::terrain*)다.
    Array<TerrainDrawItem> terrainDraws;
    // 그림자 view들의 Polyte 물체(GPU Scene 행 | PolyteCullLayout.h의 후보 플래그)와 셰이딩 bin
    // (view마다 번호 오름차순)이다(범위는 ShadowViewBatches::polyte*).
    Array<uint32> polyteCasters;
    Array<PolyteShadingBin> polyteBins;
    // 묶음 0의 화면 view가 둘 이상일 때 그 view들이 같이 쓰는 그림자의 LOD 판정표다(55.6절). view가
    // 하나인 묶음은 그 view의 RenderViewResult::instanceLods를 쓴다.
    InstanceLodSelection instanceLods;
    // local 그림자 view마다 움직이지 않는 Movable 물체의 행(범위는 ShadowViewBatches::idleMovable*)
    // 이다. 세는 프레임(IdleMovableShadows::IsCounting)에만 채운다.
    Array<uint32> idleMovables;
    // 묶음 0의 atlas다.
    ShadowAtlasStats atlas;
    // 그림자를 켠 directional 가운데 고르지 않은 수, 묶음 0에서 local·물체 상한으로 뺀 수다.
    uint32 droppedDirectional = 0;
    uint32 droppedLocal = 0;
    uint32 droppedObjects = 0;
};

// 장면 하나의 물체별 반투명 그림자 프레임이다(52.12절 TLV6c1 — 마지막 ApplyFrame).
// 반투명 그림자 하나의 깊이 pass 묶음 범위(TranslucentShadowFrame::batches 안)다(52.12절 TLV6c2).
struct TranslucentShadowBatches {
    uint32 offset = 0;
    uint32 count = 0;
};

struct TranslucentShadowFrame {
    explicit TranslucentShadowFrame(Allocator& allocator) noexcept
        : shadows(allocator), batches(allocator), ranges(allocator) {
    }

    // 광원 순(그림자 directional → 그림자 local 행 순)·인스턴스 행 순이다. placed가 거짓이면
    // atlas에 못 들어가 그 그림자를 뺀다.
    Array<TranslucentShadowSetup> shadows;
    // 깊이 pass 묶음(그 인스턴스의 Translucent 항목 — offset은 Renderer::InstanceIndices() 안)과
    // 그림자마다의 범위(shadows와 같은 번호 — 배치되지 않은 그림자는 비었다)다(52.12절 TLV6c2).
    Array<InstanceBatch> batches;
    Array<TranslucentShadowBatches> ranges;
    // 쓴 atlas 수와 한 변이다.
    uint32 atlasCount = 0;
    uint32 atlasSize = 0;
    // atlas에 못 들어가 뺀 그림자 수다.
    uint32 dropped = 0;
};

// view 하나의 프레임 결과다(packet view 순서).
struct RenderViewResult {
    explicit RenderViewResult(Allocator& allocator) noexcept
        : pathTracingGrid(allocator), localFogVolumes(allocator), heterogeneousVolumes(allocator),
          heterogeneousVolumeShadows(allocator), lightShaftBlooms(allocator),
          visibleRows(allocator), visibleInstances(allocator), instanceLods(allocator),
          polyte(allocator), polyteLists(allocator), batches(allocator), velocityBatches(allocator),
          materialVelocityBatches(allocator), motionVectorOffsetBatches(allocator),
          materialDepthBatches(allocator), baseBatches(allocator), skyBatches(allocator),
          translucentBatches(allocator), distortionBatches(allocator),
          translucentVelocityBatches(allocator), radiaFrontLayerBatches(allocator),
          waterBatches(allocator), wireframeBatches(allocator), lightmapDensityBatches(allocator),
          customDepthBatches(allocator), volumetricFogVoxelizeBatches(allocator),
          hitProxyBatches(allocator), selectionBatches(allocator), lights(allocator),
          lightGrid(allocator), rayShadows(allocator), rayHitLights(allocator),
          translucencyLights(allocator), simpleElements(allocator), hitProxyElements(allocator),
          visibleTerrain(allocator), editorTerrain(allocator), terrainCullRows(allocator),
          terrainLods(allocator), terrainDraws(allocator), terrainBatchDraws(allocator),
          postMaterials(allocator), postMaterialConstants(allocator) {
    }

    RenderView view;
    // 이전 값이 이번 값과 같은가(처음·cut·빠진 프레임·render path 바뀜·큰 카메라 이동 — velocity를
    // 그리지 않는다).
    bool historyReset = true;
    // TAA 재투영 행렬(현재 → 이전 jitter 없는 clip — 29.9절, historyReset이면 항등)이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    // 카메라 이동을 뺀 clipToPrevClip이다(54.1절 — 엔진 super resolution이 시차를 가른다,
    // historyReset이면 항등).
    Mat4d rotationalClipToPrevClip = Mat4d::Identity();
    // motion blur 흐림 길이를 목표 프레임 시간에 맞추는 상태다(51.6.3절 PP3 — view 이력에서
    // 잇는다).
    MotionBlurTimeState motionBlurTime;
    // motion blur 가시화 글자에 보일 이전 프레임 view 행렬의 VisualizedViewHash다(51.6.8절 PP3d —
    // historyReset이면 지금 값, MotionBlurVisualized가 아닌 view는 0).
    uint32 previousViewHash = 0;
    // CPU가 아는 occlusion 허용 조건(27.5절 — 설정 켬 ∧ historyReset 아님 ∧ 직전 renderSize가
    // 같음)이다. GPU 쪽이 depth prepass·직전 HZB 있음을 더 본다.
    bool occlusionFromHistory = false;
    ViewConstants constants;
    // 경로 추적이 경로 안에서 적분하는 안개, 대기, 이질 볼륨이다(Docs/Design/RayScene 13장). 든
    // 것은 아래의 안개와 하늘, 이질 볼륨 값에서 빠진다. 경로 추적하지 않는 view면 비었다.
    PathTracingVolumes pathTracingVolumes;
    HeterogeneousVolumeVoxelGrid pathTracingGrid;
    // 장면에 height fog가 있는가와 그 view 상수(28.2절 RS5a — 없으면 NoHeightFogConstants)다.
    bool fog = false;
    // 장면 height fog를 그리는가다(fog는 지역 안개 볼륨만 있어도 참 — 44.5f절 VC6b 구름 추적 안
    // height fog는 UE HasAnyExponentialHeightFog처럼 이것만 본다).
    bool heightFog = false;
    // fog pass를 도는가다(fog ∧ 반사 capture view면 안개의 반사 capture 표시 — 44.5f절 개정 451,
    // UE ShouldRenderFogForView). 광선 축 가림도 이 pass의 입력이라 이것을 따른다.
    bool fogPass = false;
    HeightFogConstants fogConstants = NoHeightFogConstants();
    // 볼륨 안개(40.5b절 VF2 — 켜졌으면 격자, 상수는 fogConstants의 volumetricFog* 칸)다.
    VolumetricFogView volumetricFog;
    // 지역 안개 볼륨(40.5e절 LFV1 — 보이는 볼륨이 있으면 fog도 참이다), 그 조명(주 directional —
    // sky 칸은 0)과 sky 색 × volumetric 배율(셰이더가 SH를 곱한다)이다.
    LocalFogVolumeView localFogVolumes;
    LocalFogVolumeLighting localFogVolumeLighting;
    Vec3d localFogVolumeSkyColor;
    // 이종 볼륨(47.5b절 HV2 — 가까운 것부터, 볼륨마다 광원 데이터 번호 목록)이다. 켜는 조건이
    // 거짓이면 비었다.
    HeterogeneousVolumeView heterogeneousVolumes;
    // HV가 드리우는 Beer 그림자 맵(47.5e절 HV6a — 광원마다 맵 설정·시전 볼륨, 기록은 광원 데이터
    // 뒤)이다. 켜는 조건이 거짓이면 비었다.
    HeterogeneousVolumeShadowView heterogeneousVolumeShadows;
    // 광선 축(40.5g절 LS1b — 설정 켬·조명 view): 가림 광원(장면 행 순서 마지막의 가림 켬
    // directional — 없거나 카메라 뒤면 visible 거짓, UE처럼 마지막이 남는다), bloom 켬
    // directional마다 셰이더 값(카메라 앞만, 행 순서), 흐림 pass 수·첫 pass 거리다.
    LightShaftParameters lightShaftOcclusion;
    Array<LightShaftParameters> lightShaftBlooms;
    uint32 lightShaftBlurPasses = LightShaftDefaultBlurPasses;
    float lightShaftFirstPassDistance = LightShaftDefaultFirstPassDistance;
    // 광선 축 TAA(40.5h절 LS1c — 설정 켬 ∧ view AA가 TAA)다.
    bool lightShaftTemporal = false;
    // 거친 굴절 설정(53.10절 FU10)이다. 배경 TAA는 capture view에서 꺼진다.
    RoughRefractionSettings roughRefraction;
    // 겉층의 거친 굴절 설정(LayeredSurface 11.2절)이다. Deferred view가 아니면 꺼진다.
    LayeredRoughRefractionSettings layeredRoughRefraction;
    // 장면에 sky atmosphere가 있는가와 그 view 값·상수(28.5절 RS5d2 — 없으면 0)다.
    bool skyAtmosphere = false;
    // 하늘 pass를 그리는가(대기 renderInMainPass — 거짓이면 LUT만 만든다)다.
    bool skyAtmosphereMainPass = false;
    // 볼륨 구름(44.5b절 VC2 — 장면 구름 present·renderInMainPass·설정 켬·조명 view·머티리얼 있음,
    // capture view는 GPU가 거른다)과 그 상수·머티리얼·추적 크기(44.5c절 — Mode 0은 view의 1/4 올림,
    // Mode 1은 1/2 올림)·볼륨 렌더 타깃 방식(지원 값 0·1)·설정(재구성 칸 — GPU가 history와 함께
    // 싣는다)이다.
    bool volumetricCloud = false;
    VolumetricCloudConstants volumetricCloudConstants{};
    RenderMaterialId volumetricCloudMaterial;
    IntVec2 volumetricCloudTraceSize;
    uint32 volumetricCloudMode = VolumetricRenderTargetDefaultMode;
    VolumetricCloudSettings volumetricCloudSettings{};
    // 구름 바람 속도(world cm/s — 44.5g절 VC8c 11, 구름 history 재투영)다.
    Vec3d volumetricCloudWindVelocity;
    // 구름 그림자 맵(44.5d절 VC4 — UE ShouldRenderCloudShadowmap, renderInMainPass는 보지 않는다):
    // 맵을 만드는가(장면 구름 present·설정 켬·조명 view·머티리얼 있음·대기 광원 하나라도 맵을 원함
    // — capture view는 GPU가 거른다), 층 기하(world km), 대기 광원 번호마다 맵을 원하는가와 그 광원
    // 값이다. 맵 공간(행렬·기준점)은 GPU가 프레임의 첫 조명 view 카메라로 한 번 정한다.
    bool volumetricCloudShadow = false;
    VolumetricCloudLayer volumetricCloudLayer{};
    bool volumetricCloudShadowWanted[VolumetricCloudShadowMaxLights] = {};
    RenderLightDesc volumetricCloudShadowLights[VolumetricCloudShadowMaxLights]{};
    // 대기 광원 번호마다 그 광원의 view directional 목록 위치(광원 데이터 번호 — lights.directional
    // 순서, 목록에 없으면 −1)다(44.5d절 VC4b3 — 표면 구름 그림자를 받을 광원).
    int32 volumetricCloudShadowDirectional[VolumetricCloudShadowMaxLights] = {-1, -1};
    // 대기 광원 번호마다 대기에 드리우는 불투명 그림자다(53.6절 — UE bCastShadowsOnAtmosphere): 이
    // view의 배치된 가장 먼 cascade 데이터의 광원 데이터 float4 위치, 거리 fade 배율·오프셋,
    // 켬이다. 끄면 0이다(CloudShadowSamplingConstants skyOpaqueShadow0·1로 간다).
    shader::ShaderFloat4 skyOpaqueShadow[VolumetricCloudShadowMaxLights] = {};
    // 대기 LUT은 이 화면의 가상 그림자를 만들기 전에 돌아 지난 프레임의 표를 읽는다
    // (Docs/Design/VirtualShadows 8.4절). skyLutReadsPreviousShadow면 LUT은 위 값 대신 이 값과 투영
    // 차이(cm)를 쓴다. 읽을 지난 맵이 없으면 0(그림자 없음)이다.
    bool skyLutReadsPreviousShadow = false;
    shader::ShaderFloat4 skyLutOpaqueShadow[VolumetricCloudShadowMaxLights] = {};
    shader::ShaderFloat4 skyLutOpaqueShadowMapOffset{};
    // 구름 sky AO 맵(44.5e절 VC5 — UE ShouldRenderCloudSkyAO): 맵을 만드는가(장면 구름 present·설정
    // 켬·조명 view·머티리얼 있음·VolumetricCloudSkyAoWanted — capture view는 GPU가 거른다)와 그
    // sky light 값이다. 맵 공간은 구름 그림자 맵과 같은 주인 view 카메라로 정한다.
    bool volumetricCloudSkyAo = false;
    RenderSkyLightDesc volumetricCloudSkyAoLight{};
    SkyAtmosphereViewData skyAtmosphereView;
    SkyAtmosphereConstants skyAtmosphereConstants;
    // 보이는 장면 행(오름차순)이다.
    Array<uint32> visibleRows;
    // visibleRows의 인스턴스 묶음 가운데 보이는 chunk다(55.5절).
    VisibleInstances visibleInstances;
    // 이 카메라가 인스턴스 묶음마다 고른 LOD다(55.6절). 보이지 않는 묶음도 있다(cascade가 읽는다).
    InstanceLodSelection instanceLods;
    // visibleRows를 나눈 것이다(Docs/Design/Polyte 5.1.1절). Polyte로 그리는 인스턴스가 없으면
    // 비었다.
    PolyteViewRows polyte;
    // custom depth, 집기, 선택을 Polyte로 그리는 인스턴스다(같은 문서 5.8.3절). 그 행은
    // customDepthBatches, hitProxyBatches, selectionBatches에 없다.
    PolyteListRows polyteLists;

    // 이 view가 그리는 행 전부와 묶음의 보이는 부분이다.
    DrawRows VisibleDrawRows() const noexcept {
        return DrawRowsOf(visibleRows.View());
    }

    // visibleRows 가운데 rows만 그리는 목록이다.
    DrawRows DrawRowsOf(Span<const uint32> rows) const noexcept {
        return DrawRows(rows, &visibleInstances, &instanceLods);
    }

    // depth prepass, velocity, base pass를 보통 메시로 그리는 행이다. 이 pass들의 간추리기 후보
    // 번호는 이 목록에서 센다(CandidatesOfRow).
    DrawRows MeshRows() const noexcept {
        return DrawRowsOf(polyte.candidates.IsEmpty() ? visibleRows.View()
                                                      : polyte.meshRows.View());
    }

    // depth prepass 묶음이다(offset은 Renderer::InstanceIndices() 안).
    Array<InstanceBatch> batches;
    // velocity 묶음(움직인 행만 — historyReset view는 비었다, 22.9절)이다.
    Array<InstanceBatch> velocityBatches;
    // 머티리얼 velocity(53.5절 — 마스크·WPO·PDO section) 묶음이다. velocityBatches 바로 뒤에
    // 붙는다.
    Array<InstanceBatch> materialVelocityBatches;
    // motion vector offset을 내는 section의 velocity 묶음(54.7절 TS5b)이다.
    // materialVelocityBatches 바로 뒤에 붙는다.
    Array<InstanceBatch> motionVectorOffsetBatches;
    // 머티리얼 depth 묶음(마스크·WPO·PDO section — 23.4절)이다. prepass를 끄면 GPU가 쓰지 않는다.
    Array<InstanceBatch> materialDepthBatches;
    // base pass 묶음(Draw section 전부 — 23.5절)이다.
    Array<InstanceBatch> baseBatches;
    // 하늘 메시 묶음(53.2절 FU2 — base pass 끝, 깊이 쓰기 없음)과 하나라도 있는가다. 있으면 대기
    // pass가 하늘 화소를 그리지 않는다(UE bSceneHasSkyMaterial ∧ 보이는 하늘 메시).
    Array<InstanceBatch> skyBatches;
    bool hasSkyMaterial = false;
    // 투명 묶음(28.3절 — 뒤 → 앞 거리 정렬, 묶음마다 인스턴스 1, 간추리기 없음)이다.
    Array<InstanceBatch> translucentBatches;
    // 굴절 누적 묶음(28.4절 RS5c — 투명과 같은 규칙)이다.
    Array<InstanceBatch> distortionBatches;
    // 반투명 velocity 묶음(54.6절 TS5a — 투명과 같은 규칙, 깊이와 velocity를 쓴다)이다.
    Array<InstanceBatch> translucentVelocityBatches;
    // 앞층 반사의 표면 묶음(37.5r절 RD9c — 그 반사를 켠 view만, 투명과 같은 규칙, 깊이를 쓴다)이다.
    Array<InstanceBatch> radiaFrontLayerBatches;
    // 물 batch(32.13절 RS9d3a — 안개 뒤·반투명 앞의 물 pass, 투명과 같은 거리 정렬)다.
    Array<InstanceBatch> waterBatches;
    // 편집 Wireframe 묶음(42.5c절 RN6c — Wireframe view만, 간추리기 없음)이다. Wireframe view는
    // 다른 pass 묶음을 만들지 않는다.
    Array<InstanceBatch> wireframeBatches;
    // Lightmap Density view의 묶음(Ignis 14.19.3절 — base pass 항목, 간추리기 없음)이다. 그 view는
    // 다른 pass 묶음을 만들지 않는다.
    Array<InstanceBatch> lightmapDensityBatches;
    // custom depth 묶음(51.9.5절 PP6b — 켠 행만, 간추리기 없음)이다. mode 0과 Wireframe view는
    // 비었다.
    Array<InstanceBatch> customDepthBatches;
    // 볼륨 머티리얼 voxel화 묶음(40.5i절 VF5 — 볼륨 안개를 그리는 view만)이다.
    Array<InstanceBatch> volumetricFogVoxelizeBatches;
    // 편집 picking(49.4절 SP-RN2a): 이 view에 Ok 요청이 있는가와 hit proxy 묶음(HitProxy·허용이면
    // HitProxyTranslucent 항목 — 간추리지 않는다)이다.
    bool editorHitProxy = false;
    Array<InstanceBatch> hitProxyBatches;
    // 선택 깊이(49.5절 SP-RN2b): 보이는 선택·하위 선택 행이 있는가와 그 묶음(pass EditorSelection·
    // 컬 없음 — 반투명 section 포함)이다.
    bool editorSelection = false;
    Array<InstanceBatch> selectionBatches;
    // 편집 pass의 View 상수(MakeEditorViewConstants — editorHitProxy ∨ editorSelection일 때만
    // 채운다)다.
    ViewConstants editorConstants;
    // 반사 capture face view인가와 그 job 번호·face다(30.3절 RS7b2 — packet view 뒤에 붙는다.
    // 후처리· 이력·출력이 없고 장면 색을 capture cube로 옮긴다).
    bool reflectionCapture = false;
    uint32 captureJob = 0;
    uint32 captureFace = 0;
    // 장면 capture sky light의 face view인가다(30.3절 RS7b5c2 — reflectionCapture도 참이고
    // captureJob은 쓰지 않는다. 장면 색을 sky capture cube로 옮긴다).
    bool skyLightCapture = false;
    // 이 view가 읽는 그림자 묶음(ShadowFrame::groups — 53.3절)이다.
    uint32 shadowGroup = 0;
    // 이 view가 구운 그림자 mask를 읽는가다(30.6.7절 RS7e2b — ReadsStaticShadows).
    bool readsStaticShadows = false;
    // 가시 광원(장면 광원 테이블 행 — 24.2절)이다.
    ViewLights lights;
    // light grid 입력(24.4절 — 광원 데이터·판정 데이터·셀 모양)이다.
    ViewLightGrid lightGrid;
    // 그림자를 광선으로 구하는 광원이다(Docs/Design/RayScene 7.1절). 자리가 마스크의 층이다.
    Array<RayShadowLight> rayShadows;
    // 광선이 맞은 자리를 머티리얼로 비추는가와, 그때의 광원이다(Docs/Design/RayScene 8.4.3절,
    // 경로 추적 view는 10.6절). 비추지 않으면 광원은 비었다.
    bool shadesRayHits = false;
    RadiaLights rayHitLights;
    // 반투명 조명 볼륨 주입 후보(52.6절 TLV2 — 광원 데이터 순서의 directional과 남은 local 가운데
    // affectTranslucentLighting, 경계 구 world cm)다. 볼륨을 만들지 않는 view도 채운다.
    Array<TranslucencyLightingVolumeLight> translucencyLights;
    // 이 view의 단순 요소 정점([수집][깊이 그룹] — 39.5a절 RS13a, capture view는 비었다)이다.
    SimpleElementViewVertices simpleElements;
    // 편집 hit proxy 요소 정점과 그 요소 id 최대다(49.8절 SP-RN2c — editorHitProxy view만, hitProxy
    // 0이 아닌 요소, 출력 크기·jitter 없음).
    SimpleElementViewVertices hitProxyElements;
    uint32 hitProxyElementMax = 0;
    // 지형(45.2.9절 TNR1b3): 보이는 지형 행(오름차순), LOD 블록(테이블 LodCellCount 칸 — 장면에
    // 지형이 없으면 비었다), 그리기 항목(보이는 행 순서로 depth·base, Wireframe view는
    // Wireframe만)과 머티리얼 Wait로 뺀 행 수(capture view는 다시 찍는다)다.
    Array<uint32> visibleTerrain;
    // 에디터 view의 집기와 선택 외곽선이 그리는 지형 행이다. Polyte 메시가 대신 그리는 행도 있다:
    // 메시 하나에는 component가 여럿이라 어느 component인지 가릴 수 없다(지형 16.6절).
    Array<uint32> editorTerrain;
    // 보이는 지형 행마다 GPU 간추리기 후보 하나다(visibleTerrain 순 — GPU Scene 행 | 늘 보임 bit).
    // 후보 번호는 MeshRows 다음부터다. Wireframe view는 비었다(45.2.12절 TNR1d1).
    Array<uint32> terrainCullRows;
    Array<float> terrainLods;
    Array<TerrainDrawItem> terrainDraws;
    // 투명·굴절·물·Volume 영역 지형 항목이다. 메시 묶음과 섞어 translucentBatches 등에
    // 넣는다(45.2.12절 TNR1d2).
    Array<TerrainDrawItem> terrainBatchDraws;
    uint32 terrainWaiting = 0;
    // 보이는 지형 행 가운데 Polyte 메시가 대신 그려 visibleTerrain에서 뺀 수다(지형 16.6절).
    uint32 terrainPolyteRows = 0;
    // 머티리얼을 기다려 그리지 못한 지형 편집 표시의 수다(45.2.14절 — 편집 view가 아니면 0).
    uint32 terrainDisplaysWaiting = 0;
    // 그릴 후처리 머티리얼(51.9.6절 PP6c — SortPostMaterials 순)이다. 후처리를 끈 view, gamma만
    // 하는 view, capture view는 비었다.
    Array<PostMaterialItem> postMaterials;
    // 값을 바꾼 후처리 머티리얼의 상수다(PostMaterialItem::constantOffset — 51.9.7절 PP6d).
    Array<float> postMaterialConstants;
};

// 그림자 후보가 그리기 거리 안인가다(53.5절 FU5 — UE ShadowSetup.cpp의 caster 거리 거르기). views
// 가운데 하나라도 거리 안이면 참이다. 직교 view는 거리로 거르지 않는다. cascade는 자기 view 하나를,
// local 그림자는 묶음의 모든 view를 넘긴다. origin은 후보 bounds의 월드 중심이다.
ROCKS_RENDERER_API bool ShadowCasterInDrawDistance(const Vec3d& origin,
                                                   const DrawDistanceRange& range,
                                                   Span<const RenderViewResult> views) noexcept;

// 경계 구(origin, radius)가 그림자를 드리울 만큼 크게 보이는가다(Renderer 26.5절 — UE
// r.Shadow.RadiusThreshold). views 가운데 하나라도 radius > threshold × 거리 × lodDistanceFactor면
// 참이다. 직교 view는 거리로 작아지지 않아 늘 참이고, views가 비었거나 threshold가 0이어도 참이다.
ROCKS_RENDERER_API bool ShadowCasterIsLargeEnough(const Vec3d& origin, double radius,
                                                  double threshold,
                                                  Span<const RenderViewResult> views) noexcept;

// views 가운데 Polyte를 그리는 view가 있는가다(Docs/Design/Polyte PYD37). 여러 view가 함께 쓰는
// 것(그림자, Radia 카드)의 모양을 화면의 표면과 맞추는 데 쓴다.
ROCKS_RENDERER_API bool AnyViewDrawsPolyte(Span<const RenderViewResult> views) noexcept;

// 렌더러에 적용하지 못한 packet(lane이 열리지 않음·장면 기록 전 실패 — ApplyFrame을 부르지 않은
// packet)의 스트리밍 소스(SVT·메시 거리장)를 놓는다(48.9절 1 수명 — 소스마다 OnRendererReleased
// 정확히 한 번. ApplyFrame을 부른 packet은 ApplyFrame이 놓는다). 그 packet의 추가는 렌더러에 닿지
// 않는다(호스트 장면과 렌더러 장면이 어긋난다 — 그 프레임 실패는 처리기가 Error로 남긴다).
ROCKS_RENDERER_API void ReleaseUnappliedStreamSources(const RendererFramePacket& packet) noexcept;

// 렌더러에 적용하지 못한 packet(위와 같은 packet)의 볼륨 라이트맵 추가를 거부로 알린다(30.6.10절 —
// 이유는 DependencyFailed). 알리지 않으면 게임 lane이 "올리는 중"을 끝없이 기다려, 주 Level의 구운
// 결과를 쓰지 못한다. ApplyFrame을 부른 packet은 ApplyFrame이 알린다.
ROCKS_RENDERER_API void RejectUnappliedVolumeLightmaps(const RendererFramePacket& packet) noexcept;

class ROCKS_RENDERER_API Renderer {
public:
    // allocator는 테이블·결과와 가시성 ParallelFor 작업 본문을 할당한다 — 여러 스레드의 할당·해제를
    // 지원해야 한다(SystemAllocator 같은 범용 allocator, 단일 스레드 arena는 안 된다).
    Renderer(Allocator& allocator, const RendererDesc& desc) noexcept;
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // packet의 변경을 적용하고 view 결과를 만든다. frameNumber는 lane 프레임
    // 번호(RenderFrameContext:: FrameNumber — 22.9.2절)이고 그 장면의 직전 적용보다 커야
    // 한다(아니면 InvalidArgument, 아무것도 바꾸지 않는다). 장면 행·메시 테이블 용량을 먼저
    // 확보하므로 할당 실패면 packet이 바뀌지 않는다. 예외: 머티리얼 추가·갱신의 머티리얼별
    // 배열(텍스처·profile id) 할당 실패는 앞서 적용한 subsurface profile 추가·갱신과 앞선
    // 머티리얼이 남고, 메시 desc 목록 복사의 할당 실패는 앞선 메시 추가가 남는다. 둘 다 그 뒤
    // 변경은 적용하지 않는다(렌더러 프레임 실패 — 같은 packet을 다시 보내면 남은 추가는
    // AlreadyExists 계약 위반이 된다). view 단계의 할당 실패는 장면 변경이 적용된 뒤라 프레임
    // 번호를 올리고 실패를 돌려준다(view 결과 없음).
    Result<void> ApplyFrame(const RendererFramePacket& packet, uint64 frameNumber) noexcept;

    // InstanceIndices 목록 전체 상한(장치 texelBufferElements)을 바꾼다. 다음 ApplyFrame부터 쓴다.
    // 0이면 무시한다. 반사 캡처를 한 프레임에 여럿 찍으면 그림자 묶음까지 최소 보장 65536을 넘는다.
    void SetMaxInstanceIndices(uint32 entries) noexcept {
        if (entries != 0) {
            maxInstanceIndices_ = entries;
        }
    }

    uint32 MaxInstanceIndices() const noexcept {
        return maxInstanceIndices_;
    }

    // GPU Scene과 묶음 테이블 버퍼 하나의 float4 원소 상한(장치 texelBufferElements와 bufferBytes ÷
    // 16 가운데 작은 쪽 — 55.4절)이다. 그 뒤 처음 만드는 장면부터 쓴다. 부르지 않으면 상한이 없다.
    void SetMaxSceneBufferElements(uint32 elements) noexcept {
        maxSceneBufferElements_ = elements;
    }

    // light grid grid 버퍼 원소 상한(장치 texelBufferElements — 24.4절 RS1c2)을 바꾼다. 다음
    // ApplyFrame부터 쓴다. 0이면 무시한다.
    void SetMaxLightGridEntries(uint32 entries) noexcept {
        if (entries != 0) {
            maxLightGridEntries_ = entries;
        }
    }

    // 그림자 atlas 한 변의 장치 상한(장치 textureSize2D — 26.4절)을 바꾼다. 배치 상한은
    // min(RendererDesc::shadows.atlasMaxSize, 이 값)이다. 다음 ApplyFrame부터 쓴다. 0이면 무시한다.
    void SetShadowAtlasDeviceLimit(uint32 limit) noexcept {
        if (limit != 0) {
            shadowAtlasDeviceLimit_ = limit;
            shadowSettings_.atlasMaxSize =
                limit < shadowAtlasMaxSize_ ? limit : shadowAtlasMaxSize_;
        }
    }

    // 장면을 버린다(인스턴스를 지우고 메시 사용자 수를 내린다, 그 장면의 ViewHistory도 버린다).
    // 없으면 NotFound다.
    Result<void> RemoveScene(RenderSceneId id) noexcept;

    // 장면이다(없으면 nullptr).
    const RenderScene* FindScene(RenderSceneId id) const noexcept;
    RenderScene* FindScene(RenderSceneId id) noexcept;

    // 장면의 GPU Scene이다(없으면 nullptr).
    const GpuScene* FindGpuScene(RenderSceneId id) const noexcept;
    GpuScene* FindGpuScene(RenderSceneId id) noexcept;

    // 장면의 볼륨 라이트맵 테이블이다(없으면 nullptr). RendererGpu가 계획을 세우고 확정한다.
    RenderVolumeLightmapTable* FindVolumeLightmaps(RenderSceneId id) noexcept;

    // 마지막으로 적용에 성공한 장면이다(Views·InstanceIndices·LastSceneConstants가 이 장면 것이다).
    RenderSceneId LastScene() const noexcept {
        return lastScene_;
    }

    // 마지막 ApplyFrame의 InstanceIndices 목록(모든 view·pass 묶음을 이은 GPU 행 번호)과 Scene
    // 상수다.
    Span<const uint32> InstanceIndices() const noexcept {
        return instanceIndices_.View();
    }

    // InstanceIndices와 나란한 후보 목록(27.4절 — 후보 번호 | 간추리기 묶음 비트)이다.
    Span<const uint32> InstanceCandidates() const noexcept {
        return instanceCandidates_.View();
    }

    const SceneConstants& LastSceneConstants() const noexcept {
        return sceneConstants_;
    }

    // 지금까지 InstanceIndices 상한 때문에 그리지 못한 인스턴스 수다(pass마다 센다).
    uint64 UndrawnInstances() const noexcept {
        return undrawnInstances_;
    }

    const RenderMeshTable& Meshes() const noexcept {
        return meshes_;
    }

    const RenderMaterialTable& Materials() const noexcept {
        return materials_;
    }

    // subsurface profile 테이블이다(32.6.5절 — 렌더러 전역, 머티리얼이 행을 쓴다).
    const RenderSubsurfaceProfileTable& SubsurfaceProfiles() const noexcept {
        return subsurfaceProfiles_;
    }

    // toon profile 표다(Docs/Design/ToonShading 5절 — 렌더러 전역, 머티리얼이 행을 쓴다).
    const RenderToonProfileTable& ToonProfiles() const noexcept {
        return toonProfiles_;
    }

    // specular profile 테이블이다(Docs/Design/LayeredSurface 12.3절 — 렌더러 전역, 머티리얼이 행을
    // 쓴다).
    const RenderSpecularProfileTable& SpecularProfiles() const noexcept {
        return specularProfiles_;
    }

    // 라이트맵 atlas 테이블이다(30.6.3절 RS7e1 — 렌더러 전역, base pass가 atlas 텍스처를 묶는다).
    const RenderLightmapAtlasTable& LightmapAtlases() const noexcept {
        return lightmapAtlases_;
    }

    // atlas를 만드는 쪽(RendererGpu — 바뀐 행을 반영한 뒤 비운다)이 쓰는 테이블이다.
    RenderSubsurfaceProfileTable& SubsurfaceProfiles() noexcept {
        return subsurfaceProfiles_;
    }

    // sparse volume texture 테이블이다(48.8절 9 — 렌더러 전역, RendererGpu가 행마다 GPU tile 풀·
    // page table을 만든다).
    const RenderSparseVolumeTextureTable& SparseVolumeTextures() const noexcept {
        return sparseVolumeTextures_;
    }

    // atlas 표면 albedo·DMFP 열의 a 채널 기준이다(32.6.5절 — 설정
    // render.subsurface.profile.sampling_channel, UE r.SSProfilesSamplingChannelSelection).
    // 호스트가 프레임마다 준다(RendererLaneScenes::SetSubsurfaceSamplingChannel). 바뀌면 atlas가
    // 모든 행을 다시 만든다.
    void SetSubsurfaceSamplingChannel(SubsurfaceSamplingChannel channel) noexcept {
        subsurfaceSamplingChannel_ = channel;
    }

    SubsurfaceSamplingChannel GetSubsurfaceSamplingChannel() const noexcept {
        return subsurfaceSamplingChannel_;
    }

    // 동적 GI·반사 방식 능력이다(35.2절·36.4a절 — BuildViews의 낮춤·경고와 RendererGpu의 방식별
    // pass가 같은 값으로 결정한다). 렌더 lane은 적용 전에 매 프레임
    // RendererGpu::IndirectLightingCapsFor(장치)를 넣고, lane 없는 도구·시험은 Open 뒤에 넣는다.
    // 넣지 않으면 기본(구현 없음)이라 모든 동적 방식이 낮춰진다(Warning).
    void SetIndirectLightingCaps(const IndirectLightingCaps& caps) noexcept {
        indirectLightingCaps_ = caps;
    }

    // 넣은 능력에 지금 설정(Radia와 그 반사를 껐는가)을 더한 값이다. view의 방식을 정하는 곳은
    // 모두 이 값을 쓴다.
    IndirectLightingCaps EffectiveIndirectLightingCaps() const noexcept;

    const IndirectLightingCaps& GetIndirectLightingCaps() const noexcept {
        return indirectLightingCaps_;
    }

    // 구운 그림자 mask를 읽을 수 있는 경로다(30.6.7절 RS7e2b). 렌더 lane은 적용 전에 매 프레임
    // RendererGpu::StaticShadowCapsFor(장치)를 넣고, lane 없는 도구·시험은 Open 뒤에 넣는다. 넣지
    // 않으면 모든 view가 Stationary 광원을 장면 전체 동적 그림자로 그린다.
    void SetStaticShadowCaps(const StaticShadowCaps& caps) noexcept {
        staticShadowCaps_ = caps;
    }

    const StaticShadowCaps& GetStaticShadowCaps() const noexcept {
        return staticShadowCaps_;
    }

    // 장치에 wireframe 채우기(DeviceFeatures::wireframeFill — 42.5c절 RN6c)가 있는가다. 렌더 lane은
    // 적용 전에 매 프레임 장치 값을 넣고, lane 없는 도구·시험은 Open 뒤에 넣는다. 거짓이면
    // Wireframe view를 Lit으로 그리고 Error를 한 번 낸다(기본 거짓).
    void SetWireframeFill(bool supported) noexcept {
        wireframeFill_ = supported;
    }

    bool GetWireframeFill() const noexcept {
        return wireframeFill_;
    }

    // 엔진 셰이더 집합에 Lightmap Density 셰이더(개발 전용 — Ignis 14.19.3절)가 있는가다. 렌더
    // lane은 적용 전에 매 프레임 RendererGpu::HasLightmapDensityShaders를 넣고, lane 없는
    // 도구·시험은 Open 뒤에 넣는다. 거짓이면 그 view를 Lit으로 그리고 Error를 한 번 낸다(기본
    // 거짓).
    void SetLightmapDensityShaders(bool available) noexcept {
        lightmapDensityShaders_ = available;
    }

    // Stationary Light Overlap 셰이더(개발 전용 — Ignis 14.19.4절)가 있는가다. 규칙은 위와 같다
    // (RendererGpu::HasStationaryLightOverlapShaders).
    void SetStationaryLightOverlapShaders(bool available) noexcept {
        stationaryLightOverlapShaders_ = available;
    }

    // Automatic 노출 전 배율 view의 직전 노출 값을 주는 쪽이다(51.4.1절 PP1a — RendererGpu가 만들
    // 때 넣고 없앨 때 뺀다). null이면 Automatic view는 처음 값(직전 노출 없음)으로 정한다.
    void SetExposureFeedbackSource(const ExposureFeedbackSource* source) noexcept {
        exposureFeedback_ = source;
    }

    // voxel 전용 태양 그림자 view(36.6e절 BW5e — VoxelSun)를 만들 VoxelConeTracing 설정이다.
    // RendererGpu가 생성 때 RendererGpuDesc::voxelConeTracing을 넣는다. sunShadowMap이 꺼졌거나
    // 설정이 잘못되면(ValidateVoxelConeTracingSettings) VoxelSun view를 만들지 않는다.
    void SetVoxelConeTracingSettings(const VoxelConeTracingSettings& settings) noexcept {
        voxelConeTracing_ = settings;
    }

    const VoxelConeTracingSettings& GetVoxelConeTracingSettings() const noexcept {
        return voxelConeTracing_;
    }

    // 장치 기본 이방성으로 줄 값이다(33.2절 — 설정 render.max_anisotropy, UE r.MaxAnisotropy).
    // 호스트가 프레임마다 준다(RendererLaneScenes::SetMaxAnisotropy). RendererGpu가 장면 pass
    // 앞에서 장치에 준다. 0(시작 값 — 주지 않음)이면 장치 값을 건드리지 않는다. 그래서 설정을
    // 넘기는 호스트만 장치 전역 값을 정하고, 설정 없는 렌더러(시험·뷰포트)가 덮어쓰지 않는다.
    void SetMaxAnisotropy(uint32 maxAnisotropy) noexcept {
        maxAnisotropy_ = maxAnisotropy;
    }

    uint32 GetMaxAnisotropy() const noexcept {
        return maxAnisotropy_;
    }

    // 장면 거리장(37.5b절)이다. 장치 능력은 RendererLaneScenes가 준다.
    void SetDistanceFieldCaps(const DistanceFieldCaps& caps) noexcept {
        distanceFields_.SetCaps(caps);
        radia_.SetSupported(caps.radia);
    }

    RendererDistanceFields& DistanceFields() noexcept {
        return distanceFields_;
    }

    const RendererDistanceFields& DistanceFields() const noexcept {
        return distanceFields_;
    }

    // Polyte(Docs/Design/Polyte 4장)다. 장치 능력은 RendererLaneScenes가 준다.
    void SetPolyteCaps(const PolyteCaps& caps) noexcept {
        polyte_.SetCaps(caps);
    }

    RendererPolyte& Polyte() noexcept {
        return polyte_;
    }

    const RendererPolyte& Polyte() const noexcept {
        return polyte_;
    }

    // 가상 그림자(Docs/Design/VirtualShadows 8장)다. 장치 능력은 RendererLaneScenes가 준다.
    void SetVirtualShadowCaps(const VirtualShadowCaps& caps) noexcept {
        virtualShadows_.SetCaps(caps);
    }

    RendererVirtualShadows& VirtualShadows() noexcept {
        return virtualShadows_;
    }

    const RendererVirtualShadows& VirtualShadows() const noexcept {
        return virtualShadows_;
    }

    // Radia 장면(37.5f절)이다.
    RendererRadia& Radia() noexcept {
        return radia_;
    }

    const RendererRadia& Radia() const noexcept {
        return radia_;
    }

    // 광선 추적 장면(Docs/Design/RayScene 4장)이다. 장치 능력은 RendererLaneScenes가 준다.
    void SetRaySceneCaps(const RaySceneCaps& caps) noexcept {
        rayScenes_.SetCaps(caps);
    }

    RendererRayScenes& RayScenes() noexcept {
        return rayScenes_;
    }

    const RendererRayScenes& RayScenes() const noexcept {
        return rayScenes_;
    }

    // 광선 추적 그림자의 설정이다(Docs/Design/RayScene 7장).
    const RayShadowSettings& RayShadows() const noexcept {
        return rayShadows_;
    }

    // 광선 추적 GI의 설정이다(Docs/Design/RayScene 9.3.6절).
    const RayTracedGiSettings& RayTracedGi() const noexcept {
        return rayTracedGi_;
    }

    // 모든 view의 경로 추적에 걸리는 설정이다(Docs/Design/RayScene 10.9절).
    const PathTracingSystemSettings& PathTracing() const noexcept {
        return pathTracing_;
    }

    // 이번 프레임에 surface cache를 비추는 view와 광원이다(37.5h절 4.3).
    const RadiaLightingFrame& RadiaLighting() const noexcept {
        return radiaLighting_;
    }

    // sparse volume texture GPU 자원을 만드는가다(48.8절 4 — 설정 render.sparse_volume_texture,
    // 호스트가 RendererLaneScenes::SetSparseVolumeTexturesEnabled로 준다). 거짓이면 SVT 테이블은
    // 그대로 받고 RendererGpu가 GPU 자원을 놓는다(binding 없음).
    void SetSparseVolumeTexturesEnabled(bool enabled) noexcept {
        sparseVolumeTexturesEnabled_ = enabled;
    }

    bool SparseVolumeTexturesEnabled() const noexcept {
        return sparseVolumeTexturesEnabled_;
    }

    // sparse volume texture 스트리밍 관리자다(48.9절 3 — 표에 넣은 SVT를 Track하고 packet 요청을
    // 받는다. RendererGpu가 GPU 자원을 만들 때 Activate하고 렌더러 프레임마다 Update한다).
    SparseVolumeTextureStreaming& SparseVolumeTextureStreamingManager() noexcept {
        return sparseVolumeTextureStreaming_;
    }

    const SparseVolumeTextureStreaming& SparseVolumeTextureStreamingManager() const noexcept {
        return sparseVolumeTextureStreaming_;
    }

    // 스트리밍 설정을 준다(48.9절 9 — 호스트가 RendererLaneScenes로 준다).
    void SetSparseVolumeTextureStreamingSettings(
        const SparseVolumeTextureStreamingSettings& settings) noexcept {
        sparseVolumeTextureStreaming_.SetSettings(settings);
    }

    // 지형 렌더 설정을 바꾼다(45.2.9절 TNR1b3 — terrain.forced_lod·allow_shadows·
    // async_lod_computation·render_polyte). 호스트가 프레임마다
    // 준다(RendererLaneScenes::SetTerrainSettings). 다음 ApplyFrame부터 쓴다. 주지 않으면 CVar
    // 기본값과 같은 시작 값이다.
    void SetTerrainSettings(const TerrainRenderSettings& settings) noexcept {
        terrainSettings_ = settings;
    }

    const TerrainRenderSettings& GetTerrainSettings() const noexcept {
        return terrainSettings_;
    }

    // 런타임 가상 텍스처를 그릴 수 있는가다(Docs/Design/VirtualTexture 결정 VTD14). RendererGpu가
    // 장치와 셰이더 형식을 보고 준다. 거짓이면 render.virtual_texture.enabled를 끈 것과 같아서,
    // 가상 텍스처에 그리는 물체도 Never가 아니면 주 pass에 그린다. 처음에는 거짓이다.
    void SetVirtualTextureSupport(bool supported) noexcept {
        virtualTextureSupported_ = supported;
    }

    // 실행 중에 바뀌는 렌더러 설정을 바꾼다(53.1절 FU1). 호스트가 프레임마다 준다
    // (RendererLaneScenes::SetSystemSettings). 다음 ApplyFrame부터 쓴다. 그림자 atlas 상한은 장치
    // 상한(SetShadowAtlasDeviceLimit)을 넘지 않는다. CVar 범위 밖 값은 자르고 Warning을 렌더러마다
    // 한 번 낸다. GPU 쪽만 쓰는 칸(SSR·sky light 시간 분할)은 RendererGpu::SetSystemSettings가
    // 받는다. 주지 않으면 RendererDesc 값이다.
    void SetSystemSettings(const RendererSystemSettings& settings) noexcept;

    // HZB occlusion culling을 쓰는가다.
    bool OcclusionEnabled() const noexcept {
        return occlusion_;
    }

    // 광원 텍스처 atlas 설정이다.
    const LocalLightAtlasSettings& LightAtlasConfig() const noexcept {
        return lightAtlases_;
    }

    // 후처리 사슬 설정을 바꾼다(41.6c절 개정 606). 호스트가 프레임마다 준다(RendererLaneScenes::
    // SetPostChainSettings). RendererGpu가 view마다 사슬 입력에 넣는다. 주지 않으면 CVar 기본값과
    // 같은 시작 값이다.
    void SetPostChainSettings(const PostChainSettings& settings) noexcept {
        postChainSettings_ = settings;
    }

    // 볼륨 구름 설정을 바꾼다(44.5f절 VC6h2 — 호스트가 프레임마다 준다: RendererLaneScenes::
    // SetVolumetricCloudSettings). 다음 ApplyFrame부터 쓴다. 주지 않으면 RendererDesc 값이다.
    void SetVolumetricCloudSettings(const VolumetricCloudSettings& settings) noexcept {
        volumetricCloud_ = settings;
    }

    const PostChainSettings& GetPostChainSettings() const noexcept {
        return postChainSettings_;
    }

    // 지형 자료 버퍼(LOD 영역 + 레코드) float4 원소 상한(장치 texelBufferElements — 45.2.9절)을
    // 바꾼다. 다음 ApplyFrame부터 쓴다. 0이면 무시한다.
    void SetMaxTerrainDataElements(uint32 elements) noexcept {
        if (elements != 0) {
            maxTerrainDataElements_ = elements;
        }
    }

    // 입자 자료 버퍼(레코드 + 값 + 색인) uint4 원소 상한(장치 texelBufferElements — 53.13절)을
    // 바꾼다. 다음 ApplyFrame부터 쓴다. 0이면 무시한다.
    void SetMaxParticleDataElements(uint32 elements) noexcept {
        if (elements != 0) {
            maxParticleDataElements_ = elements;
        }
    }

    // 라이트맵 texel 상태 버퍼(42.5g절) 원소 상한(장치 texelBufferElements)을 바꾼다. 다음
    // ApplyFrame부터 쓴다. 0이면 무시한다.
    void SetMaxLightmapTexelElements(uint32 elements) noexcept {
        if (elements != 0) {
            maxLightmapTexelElements_ = elements;
        }
    }

    // 머티리얼 판정 문맥을 바꾸고 모든 머티리얼을 다시 판정한다(23.4절 개정 32 — 장치 형식·묶음
    // 판정·텍스처 상태 hook; null이면 문맥 없음, 모든 머티리얼이 Wait). 바뀐 판정은 다음
    // ApplyFrame이 모든 장면의 그리기 항목에 반영한다.
    void SetMaterialContext(const RendererMaterialContext* context) noexcept;

    // 그림자 설정이다(배치 상한은 장치 한도를 반영한 값 — 26.4절).
    const ShadowSettings& ShadowConfig() const noexcept {
        return shadowSettings_;
    }

    // 마지막 ApplyFrame의 그림자 프레임이다(26장 — 다음 ApplyFrame 전까지 유효).
    const ShadowFrame& Shadows() const noexcept {
        return shadows_;
    }

    // 마지막 ApplyFrame의 물체별 반투명 그림자 프레임이다(52.12절 TLV6c1 — 다음 ApplyFrame 전까지
    // 유효).
    const TranslucentShadowFrame& TranslucentShadows() const noexcept {
        return translucentShadows_;
    }

    // 마지막 ApplyFrame의 지형 프레임 자료다(45.2.9절 TNR1b3 — LOD 영역 + 레코드, 다음 ApplyFrame
    // 전까지 유효).
    const TerrainFrame& Terrain() const noexcept {
        return terrain_;
    }

    // 마지막 ApplyFrame의 voxel 단계 LOD 블록이다(45.2.12절 TNR1d3b — 단계 순으로 이은
    // LodCellCount 칸씩). VoxelConeTracing을 요청한 view가 없거나, 지형이 없거나, 설정이
    // 잘못됐거나, 블록까지 넣으면 자료 상한을 넘으면 비었다(그 프레임은 지형을 voxel에 넣지
    // 않는다).
    Span<const float> TerrainVoxelLods() const noexcept {
        return terrainVoxelLods_.View();
    }

    // voxel 단계의 LOD 블록 번호다(view 블록 뒤 — TerrainFrame LOD 영역). TerrainVoxelLods가 비지
    // 않았을 때만 뜻이 있다.
    uint32 TerrainVoxelLodBlock(uint32 level) const noexcept {
        return static_cast<uint32>(viewCount_) + level;
    }

    // Radia의 지형 카드를 찍는 LOD 블록 번호다(37.5s절 RDD163 — 모든 칸이 0이라 가장 고운 LOD다).
    // 찍을 지형 카드가 없거나, 블록까지 넣으면 자료 상한을 넘으면 NoRadiaTerrainLodBlock이다.
    uint32 TerrainCardLodBlock() const noexcept {
        return terrainCardLodBlock_;
    }

    // 화면마다 그린 입자의 차례를 기록할지다(53.13절 5.4 — 시험·도구용). 렌더 lane에서 부른다. 다음
    // ApplyFrame부터 듣고, 결과는 Particles().Orders()다. 끄면(기본) 비용이 없다.
    void SetRecordsParticleOrder(bool records) noexcept {
        particles_.SetRecordsOrder(records);
    }

    // 마지막 ApplyFrame의 입자 그리기와 올릴 자료다(53.13절 — 다음 ApplyFrame 전까지 유효).
    const ParticleDrawTable& Particles() const noexcept {
        return particles_;
    }

    // 마지막 ApplyFrame 장면의 sky light 값이다(30.2절 RS7a2 — 다음 ApplyFrame 전까지 유효).
    const SkyLightFrame& SkyLight() const noexcept {
        return skyLight_;
    }

    // 장면 scene의 반사 capture 행을 다시 찍게 한다(30.3절 RS7b4 — RendererGpu가 capture face
    // view에서 준비 안 된 메시를 건너뛰었을 때). 장면·행이 없으면 아무것도 하지 않는다.
    void RetryReflectionCapture(RenderSceneId scene, uint32 row,
                                ReflectionCaptureRetry reason) noexcept;

    // GPU 쪽이 Polyte의 셰이더를 다시 열었다. 그리기가 실패해 꺼 두었던 Polyte를 다시 켜고, 모든
    // 장면의 반사 capture와 장면 sky light capture를 다시 찍게 한다. 꺼져 있는 동안의 cube에는
    // 그리지 못한 표면이나 대체 메시가 들어 있다. 꺼진 적이 없으면 아무 일도 하지 않는다.
    void ReopenPolyte() noexcept;

    // 장면 scene의 장면 capture sky light를 다음 준비된 프레임에 다시 찍게 한다(30.3절 RS7b5c2 —
    // RendererGpu가 sky face view에서 메시를 건너뛰었거나 찍은 cube가 없을 때). 장면이 없으면
    // 아무것도 하지 않는다.
    void RetrySkyLightCapture(RenderSceneId scene, SkyLightCaptureRetry reason) noexcept;

    // 마지막 ApplyFrame 장면의 반사 capture 값이다(30.3절 RS7b2 — 다음 ApplyFrame 전까지 유효).
    const ReflectionCaptureFrame& ReflectionCaptures() const noexcept {
        return reflectionCaptures_;
    }

    // 마지막 ApplyFrame 장면의 rect light source texture atlas 배치다(32.14.5절 RS9e2c — 다음
    // ApplyFrame 전까지 유효, 한 변 0이면 texture 있는 rect가 없다).
    const RectLightAtlasLayout& RectLightAtlas() const noexcept {
        return rectLightAtlas_;
    }

    // 마지막 ApplyFrame 장면의 광원 profile atlas 배치다(32.14.6절 RS9e3 — slice 0 LTC 테이블,
    // 1부터 IES, 한 변은 늘 LightProfileAtlasResolution, 다음 ApplyFrame 전까지 유효).
    const LightProfileAtlasLayout& LightProfileAtlas() const noexcept {
        return lightProfileAtlas_;
    }

    // 마지막 ApplyFrame 장면의 광원 함수 slot 머티리얼이다(32.14.7절 RS9e4 — slot k는 광원 profile
    // atlas slice FirstLightFunctionSlice() + k, 다음 ApplyFrame 전까지 유효).
    Span<const RenderMaterialId> LightFunctionSlots() const noexcept {
        return lightFunctionSlots_.View();
    }

    // 마지막 ApplyFrame의 view 결과다(다음 ApplyFrame 전까지 유효). packet view 다음에 반사 capture
    // face view가 온다(RenderViewResult::reflectionCapture).
    // 볼륨 안개 설정이다(RendererDesc::volumetricFog — RendererGpu가 시간 재투영 상수·history에
    // 쓴다).
    const VolumetricFogSettings& GetVolumetricFogSettings() const noexcept {
        return volumetricFog_;
    }

    // 이종 볼륨 설정이다(RendererDesc::heterogeneousVolume — RendererGpu가 pass 상수에 쓴다).
    const HeterogeneousVolumeSettings& GetHeterogeneousVolumeSettings() const noexcept {
        return heterogeneousVolume_;
    }

    // 반투명 조명 볼륨 설정이다(RendererDesc::translucencyLightingVolume — RendererGpu가 경계·
    // 주입에 쓴다).
    const TranslucencyLightingVolumeSettings&
    GetTranslucencyLightingVolumeSettings() const noexcept {
        return translucencyLightingVolume_;
    }

    // 셰이더 print 설정이다(RendererDesc::debugPrint — 글자 크기는 1 이상으로 자른 값).
    const DebugPrintSettings& GetDebugPrintSettings() const noexcept {
        return debugPrint_;
    }

    // 이번 장면 렌더의 voxel 격자다(47.5f절 HV7b1 — 격자 그림자 pipeline이 아니면 빈 격자,
    // BuildHeterogeneousVolumeShadows가 정한다). RendererGpu가 GPU 격자를 만든다.
    const HeterogeneousVolumeVoxelGrid& GetHeterogeneousVolumeVoxelGrid() const noexcept {
        return heterogeneousVolumeGrid_;
    }

    Span<const RenderViewResult> Views() const noexcept {
        return Span<const RenderViewResult>(views_.Data(), viewCount_);
    }

    // ViewHistory 항목 수다(시험·진단).
    uint32 ViewHistoryCount() const noexcept {
        return static_cast<uint32>(history_.Size());
    }

    // history를 버리는 장면 적용 수(프레임 slot 수 + 1 — 22.4절)다.
    uint32 ViewHistoryIdleFrames() const noexcept {
        return frameSlots_ + 1;
    }

    // 마지막으로 적용에 성공한 프레임 번호다(처음 0).
    uint64 FrameNumber() const noexcept {
        return frame_;
    }

    // 지금까지 무시한 메시·머티리얼 명령·view 계약 위반 수다(장면 명령은
    // RenderScene::ContractViolations).
    uint64 MeshContractViolations() const noexcept {
        return meshContractViolations_;
    }

    uint64 MaterialContractViolations() const noexcept {
        return materialContractViolations_;
    }

    uint64 ViewContractViolations() const noexcept {
        return viewContractViolations_;
    }

    // 장면 무효화 값이다(35.2절 RS11b — UE FScene::PathTracingInvalidationCounter): 장면
    // 변경(인스턴스· 메시·머티리얼·profile·광원·반사 capture·decal·sky·안개·대기·엔진 기본
    // 머티리얼)이 있는 packet마다 하나 오른다. PathTracing 누적이 view마다 기억해 다르면 리셋한다.
    uint64 PathTracingInvalidation() const noexcept {
        return pathTracingInvalidation_;
    }

    // 그리지 않은 PathTracing view 수(누적 — path tracer가 없어 Unsupported, 35.2절 RS11b)다.
    uint64 UnsupportedViewCount() const noexcept {
        return unsupportedViews_;
    }

    // 마지막 ApplyFrame의 picking 판정(packet 요청 순 — 49.4절 SP-RN2a)이다. 요청마다 결과 텍스처
    // 하나가 생긴다(Ok는 모음 결과, Rejected는 헤더만).
    Span<const EditorPickPlan> EditorPicks() const noexcept {
        return editorPicks_.View();
    }

    // 마지막 ApplyFrame packet의 grass map 요청이다(55.7절 TNR10).
    Span<const RenderTerrainGrassMapRequest> TerrainGrassMaps() const noexcept {
        return terrainGrassMaps_.View();
    }

    // 마지막 ApplyFrame packet의 표면 물리 재질 요청이다(Docs/Design/MaterialSystem 21.6절).
    Span<const RenderSurfaceMaterialTraceRequest> SurfaceMaterialTraces() const noexcept {
        return surfaceMaterialTraces_.View();
    }

    // 마지막 ApplyFrame packet의 render target 그리기 요청이다(Docs/Design/RenderTargetTexture
    // 7.4절).
    RenderTargetDrawList TargetDraws() const noexcept {
        return RenderTargetDrawList{targetDrawRequests_.View(), targetDrawsOldestLive_};
    }

    // GPU Scene 행마다 (장면 행, generation, 묶음의 자리, 자리 세대) 네 칸이다(Ok 요청이 있는
    // 프레임만 — 아니면 빈다). 빈 행은 generation이 0이고, 묶음이 아닌 행은 뒤의 둘이 0이다. 지형
    // 행의 첫 칸은 지형 테이블 행 | EditorPickTerrainMarker다.
    Span<const uint32> EditorPickInstanceIds() const noexcept {
        return editorPickInstanceIds_.View();
    }

    // 거부한 picking 요청 수(누적 — 거부마다 Warning 한 번)다.
    uint64 EditorPickRejections() const noexcept {
        return editorPickRejections_;
    }

private:
    struct ViewHistoryEntry {
        RenderSceneId scene;
        ViewId view;
        RenderView previous;
        // 이 view가 마지막으로 온 장면 적용 번호(RenderScene::ApplyCount)다.
        uint64 sceneFrame = 0;
        MotionBlurTimeState motionBlurTime;
    };

    Result<usize> FindOrCreateScene(RenderSceneId id) noexcept;
    // 편집 picking(49.4절 SP-RN2a): 요청을 옮기고, view 결과마다 판정하고, packet view 뒤 남은
    // 요청을 거부하고 행 → id 표를 만든다. 편집 묶음·편집 View 상수(49.5절)를 붙인다.
    Result<void> PrepareEditorPicks(const RendererFramePacket& packet) noexcept;
    void ResolveEditorPicks(RenderViewResult& result, uint32 viewResult) noexcept;
    void RejectEditorPick(EditorPickPlan& plan, const char* reason) noexcept;
    Result<void> FinishEditorPicks(const RenderScene& scene, const GpuScene& gpuScene) noexcept;
    // rows에서 use를 Polyte로 그리는 행을 result.polyteLists에 넣고 보통 메시로 그릴 행을 준다
    // (Docs/Design/Polyte 5.8.3절). 결과는 다음 호출까지 유효하다. allowed가 거짓이면 모두 보통
    // 메시다. 오류: 할당 실패.
    Result<Span<const uint32>> SplitListRows(const RenderScene& scene, const GpuScene& gpuScene,
                                             Span<const uint32> rows, PolyteListUse use,
                                             bool allowed, RenderViewResult& result) noexcept;
    Result<void> AppendEditorBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                     RenderViewResult& result, bool reflectionCapture,
                                     uint32& undrawn) noexcept;
    // 메시를 표에 넣고 거리장을 스트리밍에 준다. consumed는 처리한 추가 수다(그 거리장 소스는
    // 스트리밍이 갖거나 여기서 놓았다 — 남은 추가의 소스는 ApplyFrame이 놓는다). 오류: 할당 실패.
    Result<void> AddMeshes(const SceneChangeList& changes, usize& consumed) noexcept;
    void RemoveMeshes(const SceneChangeList& changes) noexcept;
    // 라이트맵 atlas 추가(인스턴스 추가 앞)와 제거(인스턴스 제거 뒤)다(30.6.3절). 계약 위반은 그
    // change만 무시한다(Error 로그). 오류: 할당 실패.
    Result<void> AddAndReplaceLightmapAtlases(const SceneChangeList& changes) noexcept;
    void RemoveLightmapAtlases(const SceneChangeList& changes) noexcept;
    Result<void> AddAndUpdateMaterials(const SceneChangeList& changes) noexcept;
    void RemoveMaterials(const SceneChangeList& changes) noexcept;
    // subsurface·toon profile 추가·갱신(머티리얼 추가 앞)과 제거(머티리얼 제거 뒤)다(32.6.5절).
    // 계약 위반은 그 change만 무시한다(Error 로그, materialContractViolations_). 오류: 할당 실패.
    Result<void> AddAndUpdateProfiles(const SceneChangeList& changes) noexcept;
    void RemoveProfiles(const SceneChangeList& changes) noexcept;
    // SVT를 표에 넣고 스트리밍 관리자에 Track한다(48.8절 2·48.9절 3). consumed는 처리한 추가 수다
    // (그 소스는 관리자가 갖거나 여기서 놓았다 — 남은 추가의 소스는 ApplyFrame이 놓는다). 오류:
    // 할당 실패.
    Result<void> AddSparseVolumeTextures(const SceneChangeList& changes, usize& consumed) noexcept;
    void RemoveSparseVolumeTextures(const SceneChangeList& changes) noexcept;
    // 바뀐 머티리얼을 쓰는 모든 장면 행을 다시 만들고 바뀐 목록을 비운다.
    void ApplyMaterialChanges(RenderSceneId applying) noexcept;
    // packet의 view 가운데 경로 추적의 것을 PathTracingViewOf로 바꾼 목록이다. 없으면 packet의 것
    // 그대로다. 이번 적용 동안만 쓴다. 오류: 할당 실패.
    Result<Span<const ViewDesc>> LowerPathTracedViews(Span<const ViewDesc> views) noexcept;
    // 경로 추적 view를 그릴 수 있는가다. 없으면 그 view를 세고 까닭을 한 번 알린다.
    bool AcceptPathTracedView(const ViewDesc& desc) noexcept;
    // views는 LowerPathTracedViews가 준 것이다(packet.views와 같은 순서).
    Result<void> BuildViews(const RendererFramePacket& packet, Span<const ViewDesc> views,
                            const RenderScene& scene, const GpuScene& gpuScene,
                            uint64 frame) noexcept;
    // 볼륨 안개를 그리는 view의 볼륨 머티리얼 묶음(40.5i절 VF5)이다.
    Result<void> AppendFogVoxelizeBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                          const TerrainBatchSource& terrain,
                                          RenderViewResult& result, uint32& skipped) noexcept;
    // 장면 sky light 프레임 값을 만든다(30.2절 RS7a2). view보다 먼저 돌고 장면 capture sky의 찍기를
    // 계획한다(30.3절 RS7b5c2 — RenderScene::SkySceneCapture를 고친다).
    void BuildSkyLightFrame(RenderScene& scene) noexcept;
    // 루트 page를 기다리느라 아직 대체 메시로 그리는 Polyte 메시의 수다. Polyte가 꺼져 있으면
    // 0이다.
    uint32 WaitingPolyteMeshes() const noexcept;
    // 실시간 capture 구름 face 값을 채운다(44.5f절 VC6d1 — BuildSkyLightFrame 끝, 실시간 capture일
    // 때).
    void BuildSkyCloudCaptureFaces(const RenderScene& scene) noexcept;
    // 장면 capture sky를 찍는 프레임이면 face view 6개를 덧붙인다(반사 capture view 앞).
    Result<void> AddSkyLightCaptureViews(const RenderScene& scene, const GpuScene& gpuScene,
                                         uint64 frame, RenderPath path, uint32& undrawn) noexcept;
    // 그림자 프레임을 만든다(26.2–26.5절 — RendererShadows.cpp).
    // view마다 단순 요소 정점을 만든다(39.5a절 RS13a — BuildViews 뒤).
    void BuildSimpleElements(const RendererFramePacket& packet) noexcept;
    Result<void> BuildShadows(const RenderScene& scene, const GpuScene& gpuScene) noexcept;
    // 가상 그림자로 읽는 광원의 맵과 그 그림자에 그릴 물체를 고른다(VirtualShadows 8.2절). 읽을
    // 화면이 없으면 아무 일도 하지 않는다. casterRows는 그림자를 드리우는 행, screenViews는 capture
    // 앞의 화면 수, directionalRow는 그림자 directional의 행(없으면 null)이다. 오류: 할당 실패.
    Result<void> BuildVirtualShadows(const RenderScene& scene, const PolyteRowSource& polyte,
                                     Span<const uint32> casterRows, usize screenViews,
                                     const uint32* directionalRow) noexcept;
    // view 결과 [firstView, firstView + viewCount)이 같이 쓰는 그림자 묶음 하나의 그림자 view를
    // 만들고 atlas에 놓는다(53.3절). directionalRow는 그림자 directional의 행(없으면 null)이다.
    // 오류: 할당 실패.
    Result<void> AddShadowGroup(const RenderScene& scene, usize firstView, usize viewCount,
                                const uint32* directionalRow) noexcept;
    // 화면 view 여럿이 같이 쓰는 그림자의 LOD를 고른다(55.6절 — ShadowFrame::instanceLods). 오류:
    // 할당 실패.
    Result<void> SelectSharedShadowLods(const RenderScene& scene) noexcept;
    // 그림자 묶음의 view들이 같이 쓰는 그림자(local, 물체별)의 판정표와, 그림자 view 하나의
    // 판정표다. voxel 태양 그림자는 카메라와 무관하므로 null(첫 LOD)이다.
    const InstanceLodSelection* GroupShadowLods(const ShadowViewGroup& group) const noexcept;
    const InstanceLodSelection* ShadowLodsOf(const ShadowViewSetup& setup) const noexcept;
    // 만들고 있는 묶음에 그림자 view 하나를 더한다. firstView는 그 묶음의 첫 view다.
    Result<void> PushShadowView(ShadowViewSetup setup, usize firstView) noexcept;
    // directional의 물체별 그림자(53.3·30.6.6절 — RendererObjectShadows.cpp)를 만들고 있는 묶음에
    // 더한다: 물체 자신의 그림자와, 구운 mask가 없는 물체가 받는 정적 그림자다. 오류: 할당 실패.
    Result<void> AddObjectShadows(const RenderScene& scene, usize firstView, usize viewCount,
                                  uint32 lightRow) noexcept;
    // local 광원의 그림자 view를 더한다. isSplit이면 구운 물체를 뺀 view들이고, 구운 mask가 없는
    // 화소가 있으면(needsBaked) 구운 물체만 그린 view들이 같은 수만큼 뒤에 온다.
    Result<void> AddLocalShadow(const RenderLightDesc& light, uint32 lightRow,
                                const LocalShadowResolution& resolution, usize firstView,
                                bool isSplit, bool needsBaked) noexcept;
    // views에서 구운 mask를 읽지 않는 화소를 낼 수 있는 것들(움직이는 물체, 라이트맵 없는 물체,
    // 투명, 물, 지형, 볼륨)을 모은다. 오류: 할당 실패.
    Result<void> CollectUnmaskedReceivers(const RenderScene& scene,
                                          Span<const RenderViewResult> views,
                                          UnmaskedReceivers& receivers) const noexcept;
    // 물체별 반투명 그림자 목록·atlas 배치를 만든다(52.12절 TLV6c1 —
    // RendererTranslucentShadows.cpp, BuildShadows 뒤).
    Result<void> BuildTranslucentShadows(const RenderScene& scene,
                                         const GpuScene& gpuScene) noexcept;
    // view마다 반투명 그림자 표를 광원 데이터 뒤에 붙이고 View 상수·광원 칸 10.z·w를 적는다
    // (52.12절 TLV6c3·c4 — BuildTranslucentShadows 끝).
    Result<void> AppendTranslucentShadowTables(const RenderLightTable& lights) noexcept;
    // viewIndex 화면이 가상 그림자로 읽고 볼륨 그림자를 드리우는 광원마다, atlas를 쓸 때와 같은
    // 모양의 그림자 view(방향광은 단마다, spot은 하나, point는 면 여섯)를 shapes 뒤에 더한다.
    // atlas에 넣지 않고 이종 볼륨 그림자 맵의 범위와 투영만
    // 정한다(Docs/Design/VirtualShadows 8.8절). 오류: 할당 실패.
    Result<void> AddVirtualShadowShapes(const RenderLightTable& lights, usize viewIndex,
                                        Array<ShadowViewSetup>& shapes) const noexcept;
    // view마다 HV 그림자 맵을 만들고 기록을 광원 데이터 뒤에 붙인다(47.5e절 HV6a —
    // RendererHeterogeneousVolumeShadow.cpp, BuildShadows 뒤).
    Result<void> BuildHeterogeneousVolumeShadows(const RenderScene& scene) noexcept;
    // result의 지형 결과를 비운다(AddViewTerrain이 채우는 것 전부).
    static void ClearViewTerrain(RenderViewResult& result) noexcept;
    // view 하나의 지형 가시성·LOD 블록·그리기 항목을 만든다(45.2.9절 TNR1b3 — RendererTerrain.cpp).
    // usesPolyte면 메시가 대신 그리는 행을 뺀다(지형 16.6절).
    Result<void> AddViewTerrain(const RenderScene& scene, RenderViewResult& result, bool editorView,
                                bool usesPolyte) noexcept;
    // voxel 단계마다 지형 LOD 블록을 만든다(45.2.12절 TNR1d3b — BuildViews 뒤, BuildShadows 앞).
    Result<void> BuildTerrainVoxelLods(const RenderScene& scene) noexcept;
    // 그림자 view 하나의 지형 caster를 붙인다(45.2.9절 — BuildShadows가 정적 서명 끝에서 부른다).
    // usesPolyte면 메시가 대신 드리우는 행을 뺀다(지형 16.6절).
    Result<void> AddShadowTerrain(const RenderScene& scene, const ShadowViewSetup& setup,
                                  bool split, bool usesPolyte, ShadowViewBatches& range) noexcept;
    // 이번 프레임에 찍을 지형 카드가 있으면 그 LOD 블록을 blocks 끝에 붙인다(37.5s절 4).
    Result<void> AddTerrainCardLods(const RenderScene& scene,
                                    Array<Span<const float>>& blocks) noexcept;
    // 지형 프레임 자료를 만든다(45.2.9절 — 모든 view·그림자 목록 뒤).
    Result<void> BuildTerrain(const RenderScene& scene) noexcept;
    Result<void> SelectViewRayShadows(const RenderScene& scene, bool capture,
                                      RenderViewResult& result) noexcept;
    Result<void> UpdateRayScenes(Span<const ViewDesc> views, RenderScene& scene,
                                 const GpuScene& gpuScene, uint64 frame) noexcept;
    Result<RenderViewResult*> NextViewResult() noexcept;
    // view 하나의 결과(광원·grid·안개·대기·가시성·묶음)를 만든다 — packet view와 capture view가
    // 같이 쓴다. capture view는 반사 capture를 셰이딩하지 않는다(30.3절). SkyMeshes는 실시간 sky
    // light capture의 face view다(53.2절 FU2 — 하늘 메시·안개·구름만).
    enum class ViewCaptureKind : uint8 {
        None,
        Reflection,
        SkyMeshes
    };
    Result<void> AddViewResult(const RenderScene& scene, const GpuScene& gpuScene, uint64 frame,
                               const RenderView& view, bool historyReset,
                               const RenderView& previous, ViewCaptureKind capture,
                               uint32& undrawn) noexcept;
    // 반사 capture 계획과 프레임 값(30.3절 RS7b2)이다.
    Result<void> PlanReflectionCaptures(RenderScene& scene, Span<const ViewDesc> views) noexcept;
    // 장면 rect light의 source texture를 모아 atlas 배치와 광원 행 → 슬롯 테이블을 만든다(32.14.5절
    // RS9e2c).
    Result<void> BuildRectLightAtlas(const RenderScene& scene) noexcept;
    // 장면 local 광원의 IES profile을 모아 atlas 배치와 광원 행 → slice 테이블을 만든다(32.14.6절
    // RS9e3 — 넘친 광원은 slice 없음, Warning 한 번).
    Result<void> BuildLightProfileAtlas(const RenderScene& scene) noexcept;
    // 광원 함수가 있는 광원의 slot을 정한다(32.14.7절 RS9e4 — UE AllocateAtlasSlots: view 원점과의
    // 거리 순, 같은 머티리얼 공유, 호환 아닌·그릴 수 없는 머티리얼은 머티리얼마다 Warning 한 번).
    Result<void> BuildLightFunctionAtlas(const RendererFramePacket& packet,
                                         const RenderScene& scene) noexcept;
    // 위 셋이 정한 자리다.
    ForwardLightAtlasSlots LightAtlasSlots() const noexcept;
    // 상한을 넘어 붙이지 못한 기록을 종류마다 한 번 알린다.
    void ReportForwardLightDrops(const ForwardLightRecordDrops& drops) noexcept;
    // Radia를 쓰는 view와 surface cache를 비추는 광원을 모은다(37.5h절 4.3 — view를 만든 뒤).
    Result<void> BuildRadiaLighting(const RenderScene& scene) noexcept;
    // 광선이 맞은 자리를 비추는 view마다 장면의 광원을 모은다(Docs/Design/RayScene 8.4.3절).
    Result<void> BuildRayHitLighting(const RenderScene& scene) noexcept;
    // packet의 표면 물리 재질 요청을 그 draws까지 복사한다(packet보다 오래 쓴다).
    Result<void>
    CopySurfaceMaterialTraces(Span<const RenderSurfaceMaterialTraceRequest> requests) noexcept;
    // view의 후처리 머티리얼을 모아 정렬한다(51.9.6절 PP6c). 그릴 수 없는 것은 한 번 알리고 뺀다.
    Result<void> GatherPostMaterials(const ViewDesc& desc, RenderViewResult& result) noexcept;
    // 머티리얼 id를 한 번만 알린다(이미 알렸으면 false).
    bool FirstLightFunctionReport(RenderMaterialId material) noexcept;
    // 계획의 capture마다 face view 6개를 덧붙인다.
    Result<void> AddReflectionCaptureViews(const RenderScene& scene, const GpuScene& gpuScene,
                                           uint64 frame, RenderPath path, uint32& undrawn) noexcept;
    // 캡처의 면 view(firstView부터)가 보통 메시로 그리는 삼각형을 세고, 너무 많으면 알린다.
    void CountCaptureTriangles(usize firstView) noexcept;
    bool CheckView(const RendererFramePacket& packet, usize index) noexcept;
    ViewHistoryEntry* FindHistory(RenderSceneId scene, ViewId view) noexcept;
    void PruneHistory(const RenderScene& scene) noexcept;

    Allocator* allocator_;
    WorkerScheduler* scheduler_;
    uint32 frameSlots_;
    RenderMeshTable meshes_;
    RenderLightmapAtlasTable lightmapAtlases_;
    // 머티리얼 테이블이 행을 읽고 사용자 수를 잡으므로 머티리얼 테이블보다 먼저 만들고 나중에
    // 지운다.
    RenderSubsurfaceProfileTable subsurfaceProfiles_;
    RenderToonProfileTable toonProfiles_;
    RenderSpecularProfileTable specularProfiles_;
    SubsurfaceSamplingChannel subsurfaceSamplingChannel_ =
        SubsurfaceSamplingChannel::MaxMeanFreePath;
    uint32 maxAnisotropy_ = 0;
    bool sparseVolumeTexturesEnabled_ = true;
    TerrainRenderSettings terrainSettings_;
    PostChainSettings postChainSettings_;
    // 지형 자료 버퍼 원소 상한이다(SetMaxTerrainDataElements — 시작 값은 instance index 기본 상한).
    uint32 maxTerrainDataElements_ = DefaultMaxInstanceIndices;
    // 입자 자료 버퍼 원소 상한이다(SetMaxParticleDataElements).
    uint32 maxParticleDataElements_ = DefaultMaxInstanceIndices;
    // 라이트맵 texel 상태 버퍼 원소 상한이다(SetMaxLightmapTexelElements).
    uint32 maxLightmapTexelElements_ = RenderLightmapTexelTable::MaxElements;
    RenderMaterialTable materials_;
    RenderSparseVolumeTextureTable sparseVolumeTextures_;
    // 표 행을 가리키므로 표 뒤에 두어 먼저 지운다(소멸자가 진행 읽기를 기다리고 소스를 놓는다).
    SparseVolumeTextureStreaming sparseVolumeTextureStreaming_;
    // 거리장 스트리밍과 장면마다의 객체 표다(37.5b절).
    RendererDistanceFields distanceFields_;
    RendererPolyte polyte_;
    RendererVirtualShadows virtualShadows_;
    // 장면마다의 카드와 surface cache다(37.5f절).
    RendererRadia radia_;
    RendererRayScenes rayScenes_;
    RadiaLightingFrame radiaLighting_;
    bool radiaViewsOverLimitReported_ = false;
    bool radiaLightsOverLimitReported_ = false;
    bool rayHitLightsOverLimitReported_ = false;
    // 장면 id 순서가 아니라 처음 본 순서다(찾기만 한다 — 적용은 packet 하나에 장면 하나).
    Array<UniquePtr<RenderScene>> scenes_;
    // scenes_와 같은 번호의 GPU Scene이다.
    Array<UniquePtr<GpuScene>> gpuScenes_;
    Array<uint32> instanceIndices_;
    Array<uint32> instanceCandidates_;
    // 편집 picking(49.4절): 판정, GPU Scene 행 → 인스턴스 id, 선택 행 모음(임시)이다.
    Array<EditorPickPlan> editorPicks_;
    Array<RenderTerrainGrassMapRequest> terrainGrassMaps_;
    // 요청의 draws는 surfaceTraceDraws_를 가리킨다.
    Array<RenderSurfaceMaterialTraceRequest> surfaceMaterialTraces_;
    Array<RenderSurfaceTraceDraw> surfaceTraceDraws_;
    Array<RenderTargetDrawRequest> targetDrawRequests_;
    uint64 targetDrawsOldestLive_ = 0;
    Array<uint32> editorPickInstanceIds_;
    Array<uint32> editorSelectedRows_;
    // 고를 수 있는 행이다(AppendEditorBatches의 임시 목록).
    Array<uint32> editorPickRows_;
    // custom depth, 집기, 선택을 보통 메시로 그리는 행이다(AppendPolyteListRows).
    Array<uint32> listMeshRows_;
    // LowerPathTracedViews의 목록이다.
    Array<ViewDesc> loweredViews_;
    uint64 editorPickRejections_ = 0;
    SceneConstants sceneConstants_;
    uint32 gpuSceneCapacity_;
    uint32 gpuSceneGrowthRows_;
    uint32 maxSceneBufferElements_ = 0;
    uint32 maxInstanceIndices_;
    // 단순 요소(39.5a절 RS13a): view당 정점 상한과 알렸는가(거부한 집합·모르는 view·뺀 요소 —
    // 한 번씩)다.
    uint32 maxSimpleElementVertices_ = DefaultMaxSimpleElementVertices;
    bool simpleElementInvalidReported_ = false;
    bool simpleElementViewReported_ = false;
    bool simpleElementDroppedReported_ = false;
    LightGridSettings lightGrid_;
    uint32 maxLightGridEntries_;
    VolumetricFogSettings volumetricFog_;
    LocalFogVolumeSettings localFogVolume_;
    HeterogeneousVolumeSettings heterogeneousVolume_;
    TranslucencyLightingVolumeSettings translucencyLightingVolume_;
    DebugPrintSettings debugPrint_;
    // Forward+ view에 이종 볼륨이 있어 그리지 않음을 알렸는가(Warning 한 번 — 47.5b절)다.
    bool heterogeneousVolumeForwardReported_ = false;
    LightShaftSettings lightShaft_;
    RoughRefractionSettings roughRefraction_;
    LayeredRoughRefractionSettings layeredRoughRefraction_;
    bool roughDiffuse_ = false;
    VolumetricCloudSettings volumetricCloud_;
    // 지원하지 않는 볼륨 렌더 타깃 방식(2·3)을 0으로 그림을 알렸는가(Warning 한 번 — 44.5c절)다.
    // 빈 노출 커브 LUT 범위를 알렸는가(Warning 한 번 — 51.4.6절 PP1f2)다.
    bool curveLutRangeReported_ = false;
    // 실시간 capture 구름 face view를 만들 수 없음을 알렸는가(Error 한 번)다.
    bool skyCloudViewReported_ = false;
    // light grid pixel size를 장치 상한에 맞춰 올렸음을 알렸는가(Warning 한 번 — 24.4절).
    bool lightGridRaiseLogged_ = false;
    // local 광원을 상한으로 잘랐음을 알렸는가(Warning 한 번 — 24.4절)다.
    bool lightGridDropLogged_ = false;
    uint64 undrawnInstances_ = 0;
    // view 결과는 프레임 사이에 다시 쓴다(가시 목록 용량 유지).
    Array<RenderViewResult> views_;
    usize viewCount_ = 0;
    Array<ViewHistoryEntry> history_;
    // 장면 렌더마다 다시 정하는 voxel 격자다(47.5f절 HV7b1 — 볼륨 목록 용량 유지).
    HeterogeneousVolumeVoxelGrid heterogeneousVolumeGrid_;
    uint64 frame_ = 0;
    RenderSceneId lastScene_;
    uint64 meshContractViolations_ = 0;
    uint64 materialContractViolations_ = 0;
    uint64 viewContractViolations_ = 0;
    // capture face view(sky·반사)의 Subsurface 투과 기준 거리다(호스트가 준 마지막 packet view 값 —
    // UE는 모든 view가 같은 CVar, 32.3절 RS9a1).
    float captureSubsurfaceTransmittanceDistance_ = DefaultSubsurfaceTransmittanceDistance;
    // 동적 GI·반사 방식을 낮춘 (축, 요청) 조합을 알렸는가(bit — 축 × 8 + 요청, 렌더러마다 Warning
    // 한 번 — 35.2절 RS11a)다.
    uint32 indirectLoweringReported_ = 0;
    IndirectLightingCaps indirectLightingCaps_{};
    StaticShadowCaps staticShadowCaps_{};
    VoxelConeTracingSettings voxelConeTracing_{};
    // 장면 무효화 값과 그리지 않은 PathTracing view 수, 그것을 알렸는가(Error 한 번)다(35.2절
    // RS11b).
    uint64 pathTracingInvalidation_ = 0;
    uint64 unsupportedViews_ = 0;
    bool pathTracingUnsupportedReported_ = false;
    // wireframe 채우기 능력과 그것이 없어 Wireframe view를 Lit으로 그린 것을 알렸는가(Error 한
    // 번 — 42.5c절 RN6c)다.
    bool wireframeFill_ = false;
    bool wireframeUnsupportedReported_ = false;
    // Lightmap Density 셰이더가 있는가, 없어 Lit으로 그린 것을 알렸는가(Error 한 번), 기준값과
    // 그것이 틀렸다고 알렸는가(Warning 한 번)다(Ignis 14.19.3절).
    bool lightmapDensityShaders_ = false;
    bool lightmapDensityUnsupportedReported_ = false;
    bool stationaryLightOverlapShaders_ = false;
    bool stationaryLightOverlapUnsupportedReported_ = false;
    bool lightmapDensityReported_ = false;
    LightmapDensitySettings lightmapDensity_;
    // 지형 편집 덧그리기의 wireframe을 그리지 못한다고 알렸는가다(45.2.14절).
    bool terrainWireframeOverlayReported_ = false;
    // 직전 노출 값을 주는 쪽이다(51.4.1절 PP1a).
    const ExposureFeedbackSource* exposureFeedback_ = nullptr;
    // 마스크·WPO·PDO section의 velocity 제외를 알렸는가(렌더러마다 Info 한 번 — 결정 RB7).
    // directional 상한 초과를 알렸는가(렌더러마다 Warning 한 번 — 24.2절).
    bool directionalCapLogged_ = false;
    ShadowSettings shadowSettings_;
    bool occlusion_ = true;
    bool supportPrimitiveAlphaHoldout_ = false;
    // 설정의 atlas 한 변 상한(장치 한도와 짝 — SetShadowAtlasDeviceLimit)이다.
    uint32 shadowAtlasMaxSize_ = 0;
    // 마지막으로 받은 장치 상한이다(0이면 아직 없음).
    uint32 shadowAtlasDeviceLimit_ = 0;
    LocalLightAtlasSettings lightAtlases_;
    // local 광원 거리 fade 설정(53.4절)이다.
    LightDistanceSettings lightDistance_;
    double viewDistanceScale_ = 1.0;
    // 런타임 가상 텍스처의 설정과 장치 지원이다(VirtualTexture 8.2절).
    bool virtualTextureEnabled_ = true;
    bool virtualTextureSupported_ = false;
    // 입자 그리기 설정(53.13절)이다.
    ParticleDrawSettings particleSettings_;
    // SetSystemSettings가 범위 밖 값을 잘랐음을 알렸는가(Warning 한 번)다.
    bool systemSettingsClampReported_ = false;
    ShadowFrame shadows_;
    TranslucentShadowFrame translucentShadows_;
    // 반투명 그림자 atlas 넘침 수(바뀔 때 Warning 한 번)다.
    uint32 lastTranslucentShadowDropped_ = 0;
    // 반투명 그림자 표가 광원 데이터 상한을 넘은 view 수(바뀔 때 Warning 한 번)다.
    uint32 lastTranslucentShadowOverLimit_ = 0;
    TerrainFrame terrain_;
    // 이번 프레임에 지형 묶음마다 무엇으로 그리는가다(지형 16.6절).
    TerrainPolyteChoice terrainPolyte_;
    // 광선 추적 장면에 넘기는 view마다의 지형 LOD다(적용 동안만 쓴다).
    Array<RayTerrainViewLods> rayTerrainLods_;
    // 광선 추적 그림자의 설정과 그것을 쓰는 view, 상한을 넘은 광원을 알렸는가(한 번)다.
    RayShadowSettings rayShadows_;
    Array<ViewId> rayShadowViews_;
    bool rayShadowLimitReported_ = false;
    RayTracedGiSettings rayTracedGi_;
    PathTracingSystemSettings pathTracing_;
    // 지형 자료가 typed buffer 상한을 넘은 Error를 냈다(넘는 동안 한 번).
    bool terrainOverLimitLogged_ = false;
    // voxel 단계 LOD 블록이다(TerrainVoxelLods).
    Array<float> terrainVoxelLods_;
    // voxel 블록만 상한에 걸린 Error를 냈다(걸리는 동안 한 번).
    bool terrainVoxelOverLimitLogged_ = false;
    // 지형 카드의 LOD 블록(모두 0)과 그 번호, 그 블록만 상한에 걸린 Error를 냈는가다.
    Array<float> terrainCardLods_;
    uint32 terrainCardLodBlock_ = NoRadiaTerrainLodBlock;
    bool terrainCardOverLimitLogged_ = false;
    ParticleDrawTable particles_;
    SkyLightFrame skyLight_;
    ReflectionCapturePlan capturePlan_;
    ReflectionCaptureFrame reflectionCaptures_;
    // rect light source texture atlas(32.14.5절 RS9e2c): 슬롯 소스, 배치, 광원 행 → 슬롯(없으면
    // RectLightAtlasNoSlot), 배치 실패를 알렸는가다.
    Array<RectLightAtlasSource> rectLightAtlasSources_;
    RectLightAtlasLayout rectLightAtlas_;
    Array<uint32> rectLightAtlasSlotOfRow_;
    bool rectLightAtlasFailureLogged_ = false;
    // 광원 profile atlas(32.14.6절 RS9e3): 배치, 광원 행 → slice(없으면 LightProfileAtlasNoSlice),
    // 넘침을 알렸는가다.
    LightProfileAtlasLayout lightProfileAtlas_;
    Array<uint32> lightProfileSliceOfRow_;
    bool lightProfileOverflowReported_ = false;
    // 광원 함수 atlas(32.14.7절 RS9e4): slot 머티리얼, 광원 행 → slot(없으면 LightFunctionNoSlot),
    // 배정 후보, 알린 머티리얼, 넘침·광원 데이터 상한을 알렸는가다.
    Array<RenderMaterialId> lightFunctionSlots_;
    Array<uint32> lightFunctionSlotOfRow_;
    Array<LightFunctionCandidate> lightFunctionCandidates_;
    Array<RenderMaterialId> lightFunctionReported_;
    Array<RenderMaterialId> postMaterialReported_;
    bool lightFunctionOverflowReported_ = false;
    bool lightFunctionOverLimitReported_ = false;
    bool atmosphereTransmittanceOverLimitReported_ = false;
    uint32 maxReflectionCaptures_;
    uint32 reflectionCaptureResolution_;
    uint32 reflectionCapturesPerFrame_;
    ReflectionCaptureUpdateSettings reflectionCaptureUpdate_;
    // 하늘 메시 실시간 capture의 주기를 정한다(53.2절 FU2 — RendererGpu와 같은 값).
    SkyLightTimeSliceSettings skyLightTimeSlice_{};
    // capture 한도 넘침을 알린 직전 수(바뀔 때 Warning 한 번)다.
    uint32 lastCapturesDropped_ = 0;
    // 장면 준비 전이라 capture를 미뤘음을 알렸는가(Info — 미루기가 끝나면 다시 알릴 수 있다)다.
    bool capturesDeferredReported_ = false;
    // 캡처가 보통 메시로 그리는 삼각형이 한도를 넘었음을 알렸는가다(한도 안으로 돌아온 캡처가
    // 있으면 다시 알릴 수 있다).
    bool captureTrianglesReported_ = false;
    // sky light 알림의 직전 값이다(바뀔 때 한 번 — cube 크기 자름).
    uint32 skyLightClampedResolution_ = 0;
    // 그림자 생략·강등 수가 바뀔 때 Warning 한 번이다(26.4절 — 직전 값).
    uint32 lastShadowDemoted_ = 0;
    uint32 lastShadowDropped_ = 0;
    uint32 lastShadowDroppedDirectional_ = 0;
    uint32 lastShadowDroppedLocal_ = 0;
    uint32 lastShadowDroppedObjects_ = 0;
    // capture 묶음 atlas 넘침을 알렸는가(렌더러마다 Warning 한 번 — 53.3절)다.
    bool captureShadowOverflowLogged_ = false;
    // 직전 프레임에 그리지 못한 그림자 인스턴스 수다(InstanceIndices 상한 — 바뀔 때 Error 한 번).
    uint32 lastShadowUndrawn_ = 0;
    // 직전 프레임의 광원 데이터 상한으로 뺀 그림자 수다(바뀔 때 Warning 한 번).
    uint32 lastShadowOverLimit_ = 0;
    // 직전 프레임의 광원 데이터 상한으로 뺀 HV 그림자 맵 수와 설정을 만들지 못한 맵 수다(바뀔 때
    // Warning 한 번 — 47.5e절 HV6a).
    uint32 lastHeterogeneousVolumeShadowOverLimit_ = 0;
    uint32 lastHeterogeneousVolumeShadowSetupFailures_ = 0;
    // 직전 프레임의 표본 자리 한도로 뺀 AVSM 맵 수다(바뀔 때 Warning 한 번 — 47.5e절 HV6b).
    uint32 lastHeterogeneousVolumeAvsmTooLarge_ = 0;
    // 반투명 합성 카메라 맵 경고(47.5e절 HV6c1 — 종류 0·설정 실패는 한 번, 한도 넘침은 바뀔 때)다.
    bool heterogeneousVolumeCameraSetupReported_ = false;
    uint32 lastHeterogeneousVolumeCameraTooLarge_ = 0;
};

} // namespace rocks::render
