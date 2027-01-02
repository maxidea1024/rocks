#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewBloomSettings.h>
#include <RenderData/ViewColorSettings.h>
#include <RenderData/ViewDepthOfFieldSettings.h>
#include <RenderData/ViewDisplayOutput.h>
#include <RenderData/ViewLensSettings.h>
#include <RenderData/ViewCustomDepthSettings.h>
#include <RenderData/ViewPostMaterialSettings.h>
#include <RenderData/ViewReflectionMixingSettings.h>
#include <RenderData/ViewMotionBlurSettings.h>

// view 기술이다(Docs/Design/Renderer 22.2·22.4절, 5.1절). 렌더러가 행렬·View 상수를 만든다(UE 좌표
// — translated world = world − 카메라, view 공간 +X 오른쪽·+Y 위·+Z 전방, reversed-Z).
namespace rocks::render {

enum class ViewProjection : uint8 {
    Perspective = 0,
    Orthographic = 1
};

// 렌더 경로다(Docs/Design/Renderer 25.2절 — view마다 고르고 한 장면의 두 view가 달라도 된다). 그
// 경로가 쿠킹 렌더 경로 집합에 없으면 그 view의 머티리얼 pass는 그리지 않는다(25.4절).
enum class RenderPath : uint8 {
    ForwardPlus = 0,
    Deferred = 1
};

// view 렌더 모드다(Docs/Design/Renderer 12.3절·35.2절 RS11b, RayScene 10장 — UE PathTracing show
// flag). PathTracing은 ray query를 지원하고 히트의 머티리얼을 쿠킹한 곳에서만 그린다. 아니면
// 렌더러가 그 view를 그리지 않고 Error를 한 번 남긴다(Raster로 몰래 바꾸지 않는다).
enum class RenderMode : uint8 {
    Raster = 0,
    PathTracing = 1
};
inline constexpr uint8 LastRenderMode = 1;

// 직교 기본 near·far(cm — UE OrthoNearClipPlane·OrthoFarClipPlane 기본값)다.
inline constexpr double DefaultOrthoNearPlane = 0.0;
inline constexpr double DefaultOrthoFarPlane = 2097152.0;
// Subsurface 투과 기준 거리의 기본값과 범위다(m — UE r.SSS.SubSurfaceColorAsTansmittanceAtDistance
// 기본 0.15, SceneRendering.cpp의 [0.05, 1] 자름, Renderer 32.3절 RS9a1).
inline constexpr float DefaultSubsurfaceTransmittanceDistance = 0.15f;
inline constexpr float MinSubsurfaceTransmittanceDistance = 0.05f;
inline constexpr float MaxSubsurfaceTransmittanceDistance = 1.0f;
// SubsurfaceProfile 산란 배율의 기본값과 범위다(UE r.SSS.Scale 기본 1, [0, N] — 1보다 크면 산란
// 반경을 키운다, GetSubsurfaceRadiusScale은 max(0, ·)만. Renderer 32.6.13절 RS9b2b). 상한은 float
// 최댓값(설정 범위가 상한을 요구한다)이다.
inline constexpr float DefaultSubsurfaceScale = 1.0f;
inline constexpr float MinSubsurfaceScale = 0.0f;
inline constexpr float MaxSubsurfaceScale = NumericLimits<float>::Max();
// 산란 passthrough 문턱(중심 표본 CDF — UE r.SSS.Subpixel.Threshold 기본 1, max(0, ·))의 기본값과
// 범위다(Renderer 32.8.3절 RS9b3a). 1을 넘으면 passthrough가 생기지 않는다.
inline constexpr float DefaultSubsurfaceSubpixelThreshold = 1.0f;
inline constexpr float MinSubsurfaceSubpixelThreshold = 0.0f;
inline constexpr float MaxSubsurfaceSubpixelThreshold = NumericLimits<float>::Max();
// 분리형 산란 표본 집합(UE r.SSS.SampleSet — 0: 6 표본 커널, 1: 9, 2: 13)의 기본값과 최댓값이다
// (Renderer 32.8.4절 RS9b3b). 렌더러가 최댓값으로 자른다.
inline constexpr uint32 DefaultSubsurfaceSampleSet = 2;
inline constexpr uint32 MaxSubsurfaceSampleSet = 2;
// Burley AFIS 표본 수 고정값(UE r.SSS.Burley.NumSamplesOverride — 0이면 history로 정한다)의 상한과
// mip을 쓰는 최소 AFIS 타일 수(UE r.SSS.Burley.MinGenerateMipsTileCount)의 기본값이다(Renderer
// 32.9.2절 RS9b4). 표본 수 상한은 history 식의 최댓값(UE BURLEY_NUM_SAMPLES)이다.
inline constexpr uint32 MaxSubsurfaceBurleyNumSamplesOverride = 64;
inline constexpr uint32 DefaultSubsurfaceBurleyMinMipsTileCount = 4000;

// 편집 보기 모드다(Renderer 42.2절 RN6 — UE EViewModeIndex: Lit VMI_Lit, Unlit VMI_Unlit, Wireframe
// VMI_Wireframe, DetailLighting VMI_Lit_DetailLighting, LightingOnly VMI_LightingOnly, Reflections
// VMI_ReflectionOverride, LightmapDensity VMI_LightmapDensity — Ignis 14.19.3절,
// StationaryLightOverlap VMI_StationaryLightOverlap — Ignis 14.19.4절, LightmapTexels는 Rocks가
// 더한 것 — Ignis 14.19.6절, VirtualTextureResidency·VirtualTexturePages — VirtualTexture 9.1.5절).
// 값은 셰이더 상수(View viewMode)와 같다.
enum class RenderViewMode : uint8 {
    Lit = 0,
    Unlit = 1,
    Wireframe = 2,
    DetailLighting = 3,
    LightingOnly = 4,
    Reflections = 5,
    LightmapDensity = 6,
    StationaryLightOverlap = 7,
    LightmapTexels = 8,
    VirtualTextureResidency = 9,
    VirtualTexturePages = 10
};
inline constexpr uint8 LastRenderViewMode = static_cast<uint8>(RenderViewMode::VirtualTexturePages);

// 조명과 후처리가 있는 보기 모드인가다(UE EngineShowFlagOverride).
constexpr bool HasSceneLighting(RenderViewMode mode) noexcept {
    return mode != RenderViewMode::Unlit && mode != RenderViewMode::Wireframe &&
           mode != RenderViewMode::LightmapDensity && mode != RenderViewMode::LightmapTexels &&
           mode != RenderViewMode::StationaryLightOverlap &&
           mode != RenderViewMode::VirtualTextureResidency &&
           mode != RenderViewMode::VirtualTexturePages;
}

// 노출 전 배율을 정하는 방식이다(Renderer 51.4.1절 PP1a). Fixed는 ViewDesc::preExposure 그대로,
// Automatic은 렌더러가 직전 프레임 노출 readback으로 정한다(UE FViewInfo::UpdatePreExposure — 실제
// 게임·편집 view).
enum class PreExposureMode : uint8 {
    Fixed = 0,
    Automatic = 1
};
inline constexpr uint8 LastPreExposureMode = static_cast<uint8>(PreExposureMode::Automatic);

// 거리장 시각화다(Renderer 37.5d절 RD2c — UE show flag VisualizeMeshDistanceFields·
// VisualizeGlobalDistanceField). Mesh는 메시마다의 거리장을, Global은 그것을 카메라 둘레에 합친
// 전역 거리장을 그린다.
enum class DistanceFieldVisualization : uint8 {
    None = 0,
    Mesh = 1,
    Global = 2
};
inline constexpr uint8 LastDistanceFieldVisualization =
    static_cast<uint8>(DistanceFieldVisualization::Global);

// 광선 추적 장면의 시각화다(Docs/Design/RayScene 4.6절). 카메라 광선이 맞은 자리의 값으로 장면 색을
// 덮는다.
enum class RaySceneVisualization : uint8 {
    None = 0,
    // 맞은 삼각형의 법선이다.
    Normals = 1,
    // 인스턴스마다, 삼각형마다의 색이다.
    Instances = 2,
    Triangles = 3,
    Distance = 4,
    // 구획의 종류다: 불투명 회색, 마스크 초록, 반투명 파랑. 뒷면은 빨강을 섞는다.
    Masks = 5,
    // 맞은 자리에서 머티리얼을 평가한 표면이다: 확산색, 정면 반사색, 거칠기, 셰이딩 법선, 자체발광.
    // 표면을 구하지 못한 자리는 자홍색이다. 대상 프로필의 shaderSettings.rayHitMaterials로 쿠킹한
    // 셰이더가 필요하다.
    SurfaceDiffuse = 6,
    SurfaceSpecular = 7,
    SurfaceRoughness = 8,
    SurfaceNormal = 9,
    SurfaceEmissive = 10
};
inline constexpr uint8 LastRaySceneVisualization =
    static_cast<uint8>(RaySceneVisualization::SurfaceEmissive);

// 맞은 자리에서 머티리얼을 평가해야 그릴 수 있는 종류인가다.
constexpr bool ShowsRaySurface(RaySceneVisualization mode) noexcept {
    return mode >= RaySceneVisualization::SurfaceDiffuse;
}

// Radia 시각화다(Renderer 37.5f절 4.3·37.5j절 5 — UE r.Lumen.Visualize). CardPlacement는 메시마다
// 놓은 surface cache 카드의 상자를 장면 위에 그린다. 나머지는 카메라 광선이 거리장에서 맞은 자리를
// surface cache에서 읽어 장면 색을 덮는다.
enum class RadiaVisualization : uint8 {
    None = 0,
    CardPlacement = 1,
    // 최종 조명이다. 읽지 못한 곳은 검정이다.
    Scene = 2,
    // 최종 조명이다. 카드가 없는 곳은 노랑, 카드는 있는데 읽지 못한 곳은 분홍이다.
    SurfaceCache = 3,
    // 거리장의 법선이다.
    GeometryNormals = 4,
    // 카드로 찍은 색, 법선, 자체 발광이다.
    Albedo = 5,
    Normals = 6,
    Emissive = 7,
    // 섞은 카드마다의 색과 texel 격자다.
    CardWeights = 8,
    // 직접광의 조도다.
    DirectLighting = 9,
    // 마지막으로 비춘 뒤 지난 프레임이다: 이번이면 흰색, 오래될수록 빨강에서 파랑이다.
    DirectLightingUpdates = 10,
    // 간접광(radiosity)의 조도와 그 갱신이다.
    IndirectLighting = 11,
    IndirectLightingUpdates = 12,
    // 간접광의 시간 누적에 센 수다: 상한이면 흰색, 이력이 없으면 검정이다.
    RadiosityFrames = 13
};
inline constexpr uint8 LastRadiaVisualization =
    static_cast<uint8>(RadiaVisualization::RadiosityFrames);

// Polyte 시각화다(Docs/Design/Polyte 6.5절 — UE r.Nanite.Visualize). 보통 메시와 빈 곳은 어둡다.
enum class PolyteVisualization : uint8 {
    None = 0,
    Triangles = 1,
    Clusters = 2,
    // cluster를 그린 방식이다: 소프트웨어면 파랑, 하드웨어면 주황이다.
    RasterMode = 3,
    // Polyte가 그린 픽셀은 모두 초록이다.
    Mask = 4,
    // 함께 자세해지고 거칠어지는 cluster 묶음, 인스턴스, page 자리다.
    Groups = 5,
    Instances = 6,
    Pages = 7,
    // 래스터와 셰이딩의 머티리얼 묶음이다. 고정 기능 래스터는 어두운 보라다.
    RasterBins = 8,
    ShadingBins = 9,
    // cluster에 든 섹션 구간의 수다.
    MaterialCount = 10,
    // 픽셀을 덮은 삼각형 수다. 밝을수록 많다.
    Overdraw = 11,
    // 원래 화면과 위의 종류를 칸마다 함께 보인다.
    Overview = 12,
    // 보통 메시로 그린 인스턴스와 그 이유다. Polyte가 그린 픽셀은 초록이다.
    Fallback = 13,
    // 조립 메시의 부품이다. 조립 메시 자신의 cluster는 어두운 파랑, 조립 메시가 아니면 회색이다.
    AssemblyParts = 14
};
inline constexpr uint8 LastPolyteVisualization =
    static_cast<uint8>(PolyteVisualization::AssemblyParts);

// 가상 그림자 시각화다(Docs/Design/VirtualShadows 13.6절 — UE r.Shadow.Virtual.Visualize). 화소마다
// 방향광, 없으면 그 화소에 닿는 첫 지역 광원의 그림자를 본다.
enum class VirtualShadowVisualization : uint8 {
    None = 0,
    // 읽는 clipmap 단계나 mip의 색이다. 페이지의 가장자리는 어둡다.
    Detail = 1,
    // 그 페이지를 이번 프레임에 얼마나 새로 그렸는지다.
    Cache = 2
};
inline constexpr uint8 LastVirtualShadowVisualization =
    static_cast<uint8>(VirtualShadowVisualization::Cache);

// 표면 저장 시각화다(Docs/Design/LayeredSurface 13장 — UE Substrate 보기 메뉴). 표면이 없는 화소는
// 어둡다.
enum class LayeredVisualization : uint8 {
    None = 0,
    // ViewDesc::layeredVisualizationPixel의 저장 방식과 closure마다의 값을 글자로 쓴다.
    Properties = 1,
    // 화소의 closure 수와, 화소가 읽는 byte다.
    ClosureCount = 2,
    ByteCount = 3,
    // 화소의 저장 배치다. 배치마다 색이 하나다.
    StorageKind = 4,
    // 원래 화면과 closure 하나씩만 남긴 화면을 칸마다 보인다.
    Closures = 5
};
inline constexpr uint8 LastLayeredVisualization =
    static_cast<uint8>(LayeredVisualization::Closures);

// view 노출 설정이다(Renderer 51.4.6절 PP1f1·PP1f2 — UE r.EyeAdaptation.MethodOverride·
// r.EyeAdaptationQuality·LensAttenuation·BlackHistogramBucketInfluence·ExponentialTransitionDistance·
// r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange·r.AutoExposure.LuminanceMethod·
// r.EyeAdaptation.ExposureCompensationCurveLUT·NumSamples·MinX·MaxX). 렌더러는 CVar를 view
// 만들기에서 읽지 않으므로(설정 snapshot은 호스트 스레드에 묶인다) 호스트가
// render::FillViewExposureSettings로 채운다. 기본값은 UE 기본(확장은 참)이고 범위는 같은 이름의
// CVar 범위다(ValidateViewDesc).
struct ViewExposureSettings {
    int32 methodOverride = -1;
    int32 quality = 2;
    float lensAttenuation = 0.78f;
    float blackHistogramBucketInfluence = 0.0f;
    float exponentialTransitionDistance = 1.5f;
    bool extendLuminanceRange = true;
    int32 luminanceMethod = 0;
    bool curveLut = true;
    int32 curveLutSamples = 64;
    float curveLutMinX = -10.0f;
    float curveLutMaxX = 20.0f;
    // illuminance 노출(Renderer 51.4.6절 PP1f4 — UE r.AutoExposure.IgnoreMaterials와 그 아래
    // ReconstructFromSceneColor·EvaluationPositionBias·LuminanceScale·MinBaseColorLuminance·
    // UsePrecalculatedIlluminance·DownscaleFactor·Debug, 뜻은
    // render::ExposureIlluminanceOptions)다.
    bool ignoreMaterials = false;
    bool ignoreMaterialsReconstruct = true;
    float ignoreMaterialsPositionBias = 10.0f;
    float ignoreMaterialsLuminanceScale = 0.18f;
    float ignoreMaterialsMinBaseColorLuminance = 0.01f;
    bool ignoreMaterialsPrecalculated = true;
    int32 ignoreMaterialsDownscaleFactor = 2;
    bool ignoreMaterialsDebug = false;
};

// view에 거는 후처리 머티리얼 하나다(Renderer 51.9.6·51.9.7절). material은 같은 packet까지 추가된
// PostProcess 영역 머티리얼이다.
//
// parameterValues가 비면 머티리얼 자신의 값으로 그린다. 있으면 이 view에서만 그 숫자 값으로
// 그린다(섞은 인스턴스 값) — 머티리얼의 parameters 표(RenderMaterialDesc)와 같은 순서·길이다.
// 텍스처는 늘 머티리얼의 것이다.
//
// 사용 예(볼륨 없이 게임 코드가 거는 머티리얼):
//   view.postMaterials = Span<const ViewPostMaterial>(entries, entryCount);   // {id, {}}
struct ViewPostMaterial {
    RenderMaterialId material;
    Span<const Vec4d> parameterValues;
};

struct ViewDesc {
    ViewId id;
    // 에디터 view인가다(Renderer 39.5b절 RS13b — 참이면 편집 단순 요소를 PC9a로 합성한다, UE
    // ShouldCompositeEditorPrimitives).
    bool editorView = false;
    // 런타임 가상 텍스처에만 그리는 물체도 보이는가다(UE show flag VirtualTexturePrimitives —
    // Docs/Design/VirtualTexture 8.2절). 에디터 view에서만 뜻이 있다.
    bool showVirtualTexturePrimitives = false;
    Vec3d cameraLocation;
    // UE pitch·yaw·roll(도)이다.
    Rotator<double> cameraRotation;
    ViewProjection projection = ViewProjection::Perspective;
    // 원근: 수평 화각(라디안)과 가까운 평면(cm)이다.
    double horizontalFov = 1.5707963267948966;
    double nearPlane = 10.0;
    // 원근 view의 먼 거리(cm, 0이면 끝없음 — UE OverrideFarClippingPlaneDistance)다. 넘은 물체를
    // 고르지 않는다. finiteFarPlane이면 투영의 먼 평면도 이 거리다(UE bFiniteFarPlane — Renderer
    // 53.9절). 직교는 orthoFarPlane을 쓴다.
    double maxViewDistance = 0.0;
    bool finiteFarPlane = false;
    // 거리로 고르는 것(광원 fade)의 거리 배율이다(UE FSceneView::LODDistanceFactor — Renderer
    // 53.4절). 게임 카메라는 현재 화각 ÷ 기본 화각(CameraDirector::LodDistanceFactor)이라 확대하면
    // 먼 것이 더 오래 남는다. 0 이상이어야 한다.
    double lodDistanceFactor = 1.0;
    // 직교: 보이는 폭(cm)과 near·far(cm)다.
    double orthoWidth = 0.0;
    double orthoNearPlane = DefaultOrthoNearPlane;
    double orthoFarPlane = DefaultOrthoFarPlane;
    // render 크기·render target 버퍼 크기(≥ render)·view 사각형 왼쪽 위(픽셀 — UE FIntPoint)다.
    IntVec2 renderSize;
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    // 표시 대상의 출력 사각형(UE UnscaledViewRect — 29.8절 RS6c)이다. outputSize가 (0, 0)이면 출력
    // 사각형은 render 사각형(viewRectMin·renderSize, native)이다. 아니면 PostChain이 render 크기
    // 결과를 이 사각형으로 upscale한다(render ÷ 출력 비는 축마다 [0.01, 4] — ViewResolution.h).
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // view 출력 대상이다(Renderer 41.6a절 RS14a — UE FSceneViewport의 별도 렌더 타깃). 비어 있지
    // 않으면 후처리 사슬과 단순 요소 합성이 스왑체인·일시 표시 텍스처 대신 이 텍스처
    // (render::DisplayOutputFormat(displayOutput) 렌더 타깃 — UI 렌더 타깃)의 출력 사각형에 쓰고,
    // 그래프 끝에 셰이더 읽기 상태로 둔다. outputTargetSize는 그 텍스처 크기(호출자가 안다 — 장치에
    // desc 조회가 없다)이고 출력 사각형이 그 안이어야 한다(아니면 view를 버리고 Error). 한 프레임에
    // 같은 대상에 처음 쓰는 view가 outputClear로 지우고, 뒤 view는 이어 쓴다(분할 viewport).
    // 예(에디터 viewport): view.outputTarget = RenderTextureRef{laneUi.HandleOf(id).slot};
    //                      view.outputTargetSize = IntVec2(width, height);
    RenderTextureRef outputTarget;
    IntVec2 outputTargetSize;
    LinearColor outputClear{0.0f, 0.0f, 0.0f, 1.0f};
    // 게임 시간·실시간·프레임 간격(초)이다.
    float time = 0.0f;
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    // 게임 시간 배율과 멈춤을 빼고 잰 프레임 간격(초 — UE RealDeltaTime, motion blur가 흐림 길이를
    // 맞추는 데 쓴다)과 월드가 멈췄는가(UE bWorldIsPaused)다. 0 이상이고 유한해야 한다.
    float realDeltaTime = 0.0f;
    bool worldPaused = false;
    // 호스트가 view마다 늘리는 프레임 번호(UE ViewState 프레임 번호 — 양자화 dither grain, RS6d
    // jitter)다.
    uint32 frameIndex = 0;
    // 첫 프레임·카메라 컷이면 참이다(이전 값 = 현재, history를 버린다).
    bool cut = false;
    // 거울 view면 −1(RS0은 +1만 받는다 — 22.4절)이다.
    float cullingSign = 1.0f;
    // 노출 전 배율이다(preExposureMode가 Fixed일 때 — 양수·유한, ValidateViewDesc).
    float preExposure = 1.0f;
    // 노출 전 배율 방식이다(51.4.1절 PP1a — 기본 Fixed라 기존 호스트·시험은 그대로). Automatic이면
    // preExposure는 쓰지 않는다. 예(게임·편집 view 호스트):
    //   desc.preExposureMode = PreExposureMode::Automatic;
    //   desc.preExposureOverride = render::PreExposureOverrideSetting();
    PreExposureMode preExposureMode = PreExposureMode::Fixed;
    // Automatic의 고정값이다(UE r.EyeAdaptation.PreExposureOverride — 0 이하면 없음, 유한해야
    // 한다). 호스트가 설정 render.eye_adaptation.pre_exposure_override를 준다.
    float preExposureOverride = 0.0f;
    // 렌더 경로다(기본 Forward+ — 기존 호스트·기준 영상 유지, 25.2절).
    RenderPath renderPath = RenderPath::ForwardPlus;
    // 렌더 모드다(35.2절 RS11b — 기본 Raster).
    RenderMode renderMode = RenderMode::Raster;
    // 편집 보기 모드다(42절 RN6 — 기본 Lit, 에디터 viewport의 View Modes 메뉴). Unlit·Wireframe은
    // 조명·안개·대기·후처리 없이 그린다(UE ApplyViewMode·EngineShowFlagOverride).
    RenderViewMode viewMode = RenderViewMode::Lit;
    // 볼륨 라이트맵의 표본을 구로 보이는가다(UE show flag VisualizeVolumetricLightmap —
    // Docs/Design/ Ignis 14.19.5절). 보기 모드가 아니라 표시 설정이다. 조명이 있는 보기 모드(Lit,
    // Detail Lighting, Lighting Only, Reflections)에서만 그리고, 켜진 볼륨이 없으면 아무것도 없다.
    bool showVolumeLightmapSamples = false;
    // Wireframe 보기 모드의 배경색(선형 — 42.5c절 RN6c, UE C_WireBackground 검정)이다. r·g·b는
    // 유한하고 음수가 아니어야 한다(ValidateViewDesc).
    LinearColor wireframeBackground{0.0f, 0.0f, 0.0f, 1.0f};
    // 지형 강제 LOD다(Renderer 45.2.9절 TNR1b3 — UE GetViewLodOverride, −1 = 없음, 0 이상이면 그
    // LOD를 지형 마지막 LOD로 자른 값). WorldIntegration이 설정 render.force_lod로 채운다(공급
    // 함수가 덮어쓸 수 있다). −1 미만은 렌더러가 거부한다(ValidateViewDesc).
    int32 forcedLod = -1;
    // 후처리 설정이다(29.2절 RS6a — 기본은 UE 기본값).
    PostSettings post;
    // Subsurface 모델의 subsurface 색을 투과율로 보는 거리(m — 32.3절 RS9a1)다. 호스트가 설정
    // render.subsurface.transmittance_distance를 준다. 렌더러가 [0.05, 1]로 자른다(UE와 같다),
    // 유한해야 한다.
    float subsurfaceTransmittanceDistance = DefaultSubsurfaceTransmittanceDistance;
    // SubsurfaceProfile 화면 공간 산란을 켜는가(UE r.SubsurfaceScattering)와 그 배율(UE r.SSS.Scale
    // — 32.6.13절 RS9b2b)이다. 호스트가 설정 render.subsurface.enable·render.subsurface.scale을
    // 준다. 렌더러는 Deferred view ∧ subsurfaceEnable ∧ subsurfaceScale > 0이면 산란을 켠다(조명
    // pass의 확산 분리·재합성 pass). 배율은 유한해야 하고 렌더러가 음수를 0으로 자른다(1보다 크면
    // RS9b3 산란 반경을 키운다). 예: 산란을 끈 비교 view는 desc.subsurfaceEnable = false.
    bool subsurfaceEnable = true;
    float subsurfaceScale = DefaultSubsurfaceScale;
    // 산란을 반해상도로 하는가(UE r.SSS.HalfRes — 32.8.3절 RS9b3a)와 passthrough 문턱(UE
    // r.SSS.Subpixel.Threshold — 유한, 렌더러가 음수를 0으로 자른다)이다. 호스트가 설정
    // render.subsurface.half_res·subpixel_threshold를 준다.
    bool subsurfaceHalfRes = true;
    float subsurfaceSubpixelThreshold = DefaultSubsurfaceSubpixelThreshold;
    // 산란 후처리를 하는가(UE show flag SubsurfaceScattering)다. 거짓이면 산란 켬 view도 setup·
    // 합성곱 없이 재합성만 한다(Bypass — 에디터 보기 메뉴·시험).
    bool subsurfaceScatteringPass = true;
    // 이종 볼륨을 그리는가(UE show flag HeterogeneousVolumes — Renderer 47.5a절 HV1)다. 거짓이면
    // 그 view에 이종 볼륨이 없다(에디터 보기 메뉴·시험).
    bool heterogeneousVolumes = true;
    // 오프라인 렌더(동영상 출력처럼 프레임을 쌓아 만드는 렌더 — UE View.bIsOfflineRender, Movie
    // Render Queue)인가다. 켜면 이종 볼륨이 stochastic filtering·파란 잡음 화면 jitter를
    // 쓴다(Renderer 47.5d절 HV5).
    bool offlineRender = false;
    // 지역 노출 가시화(UE show flag VisualizeLocalExposure — Renderer 51.4.5절 PP1e2)다. 켜면 그
    // view의 후처리 사슬이 FXAA 뒤·upscale 앞에 가시화 단을 넣고(방식은 설정 render.local_exposure.
    // visualization_mode) 지역 노출을 설정과 상관없이 켠다(에디터 보기 메뉴·시험).
    bool visualizeLocalExposure = false;
    // HDR 가시화(UE show flag VisualizeHDR — Renderer 51.4.5절 PP1e3)다. 켜면 그 view의 후처리
    // 사슬이 FXAA 뒤에 휘도 계·histogram 차트 단을 넣는다(방식은 설정 render.eye_adaptation.
    // visualize_debug_type). Wireframe 보기에서는 꺼진다.
    bool visualizeHdr = false;
    // 자동 노출(UE show flag EyeAdaptation — Renderer 51.4.6절 PP1f1)이다. 끄면 노출이 수동이고
    // 흰 점·보정이 1이다(exposureSettings.quality ≤ 0도 끈다).
    bool eyeAdaptation = true;
    // 고정 노출(UE FSceneViewFamily::ExposureSettings bFixed·FixedEV100 — 에디터 viewport 노출
    // 고정, PP1f1)이다. 켜면 노출 목표가 fixedExposureEv100의 흰 점이고 보정·커브를 쓰지 않는다.
    // EV100은 유한해야 한다.
    bool fixedExposure = false;
    float fixedExposureEv100 = 1.0f;
    // 노출 설정(CVar 값 — 호스트가 render::FillViewExposureSettings로 채운다, 51.4.6절 개정
    // 549)이다.
    ViewExposureSettings exposureSettings;
    // 피사계 심도(UE show flag DepthOfField — Renderer 51.5.2절 PP2)다. 끄면 post.depthOfField와
    // 상관없이 그리지 않는다.
    bool depthOfField = true;
    // DOF 가시화(UE show flag VisualizeDOF — PP2f)다. 켜면 그 view는 DOF를 그리지 않는다.
    bool visualizeDepthOfField = false;
    // 초점 거리부터 이 거리(cm)까지의 배경을 초점이 맞은 것으로 본다(0이면 끔 — UE
    // View.InFocusDistance). 그보다 먼 배경은 이 거리에서 0으로 시작해 원래 흐림으로 이어지고,
    // 전경 흐림은 없어진다. LED 벽을 촬영하는 view가 벽까지의 거리를 넣는다.
    float depthOfFieldInFocusDistance = 0.0f;
    // DOF 품질·방식(CVar 값 — 호스트가 render::FillViewDepthOfFieldSettings로 채운다)이다.
    ViewDepthOfFieldSettings depthOfFieldSettings;
    // 화면이 매 프레임 이어서 갱신되는가(UE FSceneViewFamily::bRealtimeUpdate — Renderer 51.6.2절
    // PP3)다. 거짓이면 motion blur를 그리지 않고, 이력을 쌓는 anti-aliasing 대신 FXAA를 쓴다
    // (54.10절). 게임 화면과 realtime viewport가 켠다.
    bool realtimeUpdate = false;
    // motion blur(UE show flag MotionBlur)다. 끄면 post.motionBlur와 상관없이 그리지 않는다.
    bool motionBlur = true;
    // motion blur 가시화(UE show flag VisualizeMotionBlur — PP3d)다. 켜면 그 view는 motion blur를
    // 그리지 않는다.
    bool visualizeMotionBlur = false;
    // 이전 프레임 재투영 가시화(UE show flag VisualizeReprojection — PP3e)다.
    bool visualizeReprojection = false;
    // temporal super resolution 가시화(UE show flag VisualizeTSR — Renderer 54.9절 TS5d)다. 그
    // 방식을 쓰는 view만 보이고, bloom과 motion blur를 그리지 않는다. 보일 값은 설정
    // render.tsr.visualization_mode다.
    bool visualizeSuperResolution = false;
    // 장면 색을 거리장 그림으로 덮는다(Renderer 37.5d절 RD2c — 에디터 보기 메뉴·시험). 켜면 필요한
    // 거리장을 만들고, 끄면 몇 초 뒤에 놓는다. 만들 수 없으면 한 번 알리고 장면을 그대로 그린다.
    DistanceFieldVisualization distanceFieldVisualization = DistanceFieldVisualization::None;
    // 장면 색을 광선 추적 장면의 그림으로 덮는다(Docs/Design/RayScene 4.6절 — 에디터 보기
    // 메뉴·시험). 켜면 그 장면을 만들고, 끄면 몇 초 뒤에 놓는다. 장치가 광선 추적을 지원하지 않으면
    // 한 번 알리고 장면을 그대로 그린다.
    RaySceneVisualization raySceneVisualization = RaySceneVisualization::None;
    // 장면 위에 Radia의 상태를 그린다(Renderer 37.5f절 4.3 — 에디터 보기 메뉴·시험). 켜면 Radia
    // 장면을 만들고, 끄면 몇 초 뒤에 놓는다. 만들 수 없으면 한 번 알리고 장면을 그대로 그린다.
    RadiaVisualization radiaVisualization = RadiaVisualization::None;
    // 톤 매핑한 화면을 Polyte의 상태로 덮는다(Docs/Design/Polyte 6.5절 — 에디터 보기 메뉴·시험).
    // 장치가 Polyte를 지원하지 않으면 한 번 알리고 화면을 그대로 둔다.
    PolyteVisualization polyteVisualization = PolyteVisualization::None;
    // 톤 매핑한 화면을 가상 그림자의 상태로 덮는다(Docs/Design/VirtualShadows 13.6절 — 에디터 보기
    // 메뉴·시험). 가상 그림자를 읽는 Deferred view만 그린다. 다른 view면 한 번 알리고 화면을 그대로
    // 둔다.
    VirtualShadowVisualization virtualShadowVisualization = VirtualShadowVisualization::None;
    // 톤 매핑한 화면을 표면 저장의 상태로 덮는다(Docs/Design/LayeredSurface 13장 — 에디터 보기
    // 메뉴·시험). Deferred view만 그린다. Forward+ view면 한 번 알리고 화면을 그대로 둔다.
    LayeredVisualization layeredVisualization = LayeredVisualization::None;
    // Properties가 값을 읽는 자리다(출력 사각형 안의 픽셀). 밖이면 가운데를 읽는다.
    IntVec2 layeredVisualizationPixel{-1, -1};
    // 카메라 움직임으로도 흐리는가(UE FSceneView::bCameraMotionBlur)다. 거짓이면 물체 움직임에서
    // 카메라 몫을 뺀다.
    bool cameraMotionBlur = true;
    // motion blur 품질·방식(CVar 값 — 호스트가 render::FillViewMotionBlurSettings로 채운다)이다.
    ViewMotionBlurSettings motionBlurSettings;
    // custom depth(CVar 값 — 호스트가 render::FillViewCustomDepthSettings로 채운다, Renderer
    // 51.9.5절 PP6b)다.
    ViewCustomDepthSettings customDepthSettings;
    // 반사 capture와 구운 조명 섞기(CVar 값 — 호스트가 render::FillViewReflectionMixingSettings로
    // 채운다, Renderer 30.6.8절 RS7e3)다.
    ViewReflectionMixingSettings reflectionMixingSettings;
    // 후처리 머티리얼(Renderer 51.9.6절 PP6c — UE FSceneView::FinalPostProcessSettings의
    // blendable)이다. 한 자리 안에서는 priority 오름차순(같으면 이 순서)으로 그린다. 그릴 수 없는
    // 것은 한 번 알리고 뺀다. packet arena다(RenderSceneConnection::BuildFrame은 view를 채우는
    // 쪽이 준 목록을 arena에 복사한다).
    Span<const ViewPostMaterial> postMaterials;
    // 후처리 머티리얼 설정(CVar 값 — 호스트가 render::FillViewPostMaterialSettings로 채운다)이다.
    ViewPostMaterialSettings postMaterialSettings;
    // 렌즈·필름 효과(UE show flag Vignette·SceneColorFringe·Grain·LensFlares·LensDistortion —
    // Renderer 51.7.2절 PP4)다. 끄면 post의 세기와 상관없이 그 효과가 없다.
    bool vignette = true;
    bool sceneColorFringe = true;
    bool filmGrain = true;
    bool lensFlares = true;
    bool lensDistortion = true;
    // 렌즈·필름 품질과 왜곡(CVar 값 — 호스트가 render::FillViewLensSettings로 채운다)이다.
    ViewLensSettings lensSettings;
    // convolution bloom 품질(CVar 값 — 호스트가 render::FillViewBloomSettings로 채운다, Renderer
    // 51.8.11절 PP5c)이다.
    ViewBloomSettings bloomSettings;
    // 색 보정(UE show flag ColorGrading — Renderer 51.8.2절 PP5a)이다. 끄면 post.color와 film* 값
    // 대신 기본값을 쓴다.
    bool colorGrading = true;
    // 톤 매핑 LUT 설정(CVar 값 — 호스트가 render::FillViewColorSettings로 채운다)과 화면 fade다.
    ViewColorSettings colorSettings;
    ViewFade fade;
    // 화면 값의 종류다(HDR 화면·감마·선형 — PP5d1). 호스트가 render::FillViewDisplayOutput으로
    // 채운다. outputTarget의 형식은 호출자가 render::DisplayOutputFormat에 맞춘다. 스왑체인의
    // 형식이 다르면 그 view를 버리고 Error를 남긴다.
    ViewDisplayOutput displayOutput;
    // 색 보정 가시화(UE show flag VisualizeColorGrading — PP5b)다. 화면 구석에 색 분포 그림 셋을
    // 겹치고 편집·디버그 요소 합성과 선택 외곽선을 그리지 않는다.
    bool visualizeColorGrading = false;
    // 분리형 산란의 표본 집합(UE r.SSS.SampleSet)과 입력 bilinear 필터(UE r.SSS.Filter — 거짓이면
    // point)다(32.8.4절 RS9b3b). 호스트가 설정 render.subsurface.sample_set·filter를 준다.
    uint32 subsurfaceSampleSet = DefaultSubsurfaceSampleSet;
    bool subsurfaceBilinearFilter = true;
    // Burley AFIS 설정이다(Renderer 32.9.2절 RS9b4 — UE r.SSS.HalfRes.ForceSeparable·
    // r.SSS.Burley.Quality·NumSamplesOverride·MinGenerateMipsTileCount·EnableProfileIdCache·
    // BilateralFilterKernelFunctionType). HalfRes ∧ subsurfaceHalfResForceSeparable이거나
    // subsurfaceBurleyQuality가 0이면 늘 분리형이다(RS9b3 경로). 아니면 Burley 구현 profile은
    // AFIS로 돈다. 표본 수 고정값은 0(history로 정함)–64, 렌더러가 상한으로 자른다. 호스트가 설정
    // render.subsurface.half_res.force_separable·burley.*를 준다.
    bool subsurfaceHalfResForceSeparable = true;
    uint32 subsurfaceBurleyQuality = 1;
    uint32 subsurfaceBurleyNumSamplesOverride = 0;
    uint32 subsurfaceBurleyMinMipsTileCount = DefaultSubsurfaceBurleyMinMipsTileCount;
    bool subsurfaceBurleyProfileIdCache = true;
    // bilateral 가중이 깊이와 법선(참 — UE 1)인가, 깊이만(거짓 — UE 0)인가다.
    bool subsurfaceBurleyBilateralNormal = true;
    // 굴절이 있는 1표본 view에서 일반 반투명을 분리 버퍼에 그리고 장면색만 휜 뒤 합성하는지다
    // (Docs/Design/Renderer 28.4.1절 RS5c2 — UE r.Translucency.StandardSeparated, UE처럼 기본 끔).
    // 호스트가 설정 render.translucency.standard_separated를 준다.
    bool translucencyStandardSeparated = false;
    // AfterDOF·AfterMotionBlur 머티리얼 반투명을 분리 버퍼에 그려 굴절 뒤(AfterDOF)·TAA
    // 뒤(AfterMotionBlur)에 합성하는지다(Docs/Design/Renderer 28.4.2절 RS5c3 — UE
    // r.SeparateTranslucency, 기본 켬). 거짓이면 모든 반투명을 한 묶음으로 장면색에 그린다(28.4.1절
    // 분리도 하지 않는다). 호스트가 설정 render.translucency.separate를 준다.
    bool translucencySeparate = true;
    // DOF view에서 AfterDOF 반투명을 DOF 앞에 그려 배경과 함께 흐리는 문턱이다(Docs/Design/Renderer
    // 51.5.9절 PP2d — UE r.Translucency.AutoBeforeDOF, 기본 0.5). 물체 중심의 view 깊이가 초점 거리
    // ÷ clamp(1 − 값, 0.01, 1)보다 멀면 옮긴다. 음수는 끔, 유한해야 한다(ValidateViewDesc).
    // 호스트가 설정 render.translucency.auto_before_depth_of_field를 준다.
    float translucencyAutoBeforeDepthOfField = 0.5f;
    // 출력 알파를 뒤집는가다(Docs/Design/Renderer 46.4절 HO1 — UE show flag AlphaInvert, 기본 끔).
    // 알파 전파(PostSettings::propagateAlpha)가 켜졌을 때만 뜻이 있고, 후처리 사슬의 마지막 단이
    // a = 1 − a를 쓴다.
    bool alphaInvert = false;
    // primitive alpha holdout을 허용하는가다(Docs/Design/Renderer 46.5절 HO2 — UE show flag
    // AllowPrimitiveAlphaHoldout, 기본 켬). 렌더러
    // 지원(RendererDesc::supportPrimitiveAlphaHoldout)과 알파 전파(PostSettings::propagateAlpha)가
    // 켜졌을 때 holdout 인스턴스(RenderInstanceAlphaHoldout)가 장면 색 (0, 0, 0, 1)로 그려져 출력
    // 알파에서 배경처럼 투명하다.
    bool allowPrimitiveAlphaHoldout = true;
    // 편집 선택 외곽선 색(선형 — Renderer 49.5절 SP-RN2b, UE 기본 선택색
    // EditorStyleClasses.cpp:39)과 하위 선택색(UE GetSubduedSelectionColor — 선택색 HSV의 채도 ×
    // 0.55·명도 × 0.8)이다. 에디터 view만 쓴다. r·g·b는 유한하고 음수가 아니어야
    // 한다(ValidateViewDesc).
    LinearColor editorSelectionColor{0.828f, 0.364f, 0.003f, 1.0f};
    LinearColor editorSubduedSelectionColor{0.6624f, 0.4582f, 0.2994f, 1.0f};
    // 선택 물체 안쪽 강조(UE SelectionHighlightIntensity — 기본 0, 유한, 렌더러가 [0, 1]로
    // 자른다)다.
    float editorSelectionHighlightIntensity = 0.0f;
    // 반투명 인스턴스를 picking하는가다(Renderer 49.4절 — UE bAllowSelectTranslucent 기본 참,
    // 에디터 T 키). 직교 view는 늘 참이다(UE와 같다).
    bool editorAllowSelectTranslucent = true;
};

} // namespace rocks::render
