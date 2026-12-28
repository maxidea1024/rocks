#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/PostExposure.h>
#include <RendererShaders/RendererShaderParameters.h>

// 렌더러 view다(Docs/Design/Renderer 22.4절, 5.1절). ViewDesc에서 만든 double 행렬·frustum이다.
// 좌표는 UE와 같다: translated world = world − 카메라 위치, view 공간 +X 오른쪽·+Y 위·+Z 전방,
// reversed-Z 투영(원근은 무한 원평면).
//
// 사용 예:
//   if (const char* reason = render::ValidateViewDesc(desc)) { ... }   // 계약 위반
//   auto view = render::MakeRenderView(desc);   // 극단 입력이면 InvalidArgument
//   render::FillViewConstants(view, previous, frame, constants);
namespace rocks::render {

// 원근 frustum 평면 수(옆 넷 — UE 주 view처럼 near 없음, 무한 원평면이라 far 없음)와 직교 view·먼
// 거리를 준 원근 view(ViewDesc::maxViewDistance — 53.9절)의 평면 수(옆 넷 + far)다.
inline constexpr uint32 PerspectiveFrustumPlanes = 4;
inline constexpr uint32 OrthographicFrustumPlanes = 5;

// 화면 공간 산란 모드다(UE ESubsurfaceMode — Docs/Design/Renderer 32.8.3절 RS9b3a): Bypass는
// setup·합성곱 없이 재합성만, FullRes·HalfRes는 그 해상도로 분리형 산란을 한다.
enum class SubsurfaceMode : uint8 {
    Bypass = 0,
    FullRes = 1,
    HalfRes = 2,
};

struct RenderView {
    ViewId id;
    // 에디터 view(ViewDesc::editorView — 39.5b절 RS13b)다.
    bool editorView = false;
    // 가상 텍스처에만 그리는 물체도 보이는 에디터 view다(ViewDesc::showVirtualTexturePrimitives).
    bool showVirtualTexturePrimitives = false;
    // 편집 선택 외곽선 색·하위 선택색·안쪽 강조([0, 1]로 자름)와 반투명 picking(직교는 늘 참 —
    // 49.4·49.5절 SP-RN2)이다.
    LinearColor editorSelectionColor{0.828f, 0.364f, 0.003f, 1.0f};
    LinearColor editorSubduedSelectionColor{0.6624f, 0.4582f, 0.2994f, 1.0f};
    float editorSelectionHighlightIntensity = 0.0f;
    bool editorAllowSelectTranslucent = true;
    ViewProjection projection = ViewProjection::Perspective;
    Vec3d cameraLocation;
    // 거리로 고르는 것의 배율(ViewDesc::lodDistanceFactor — 53.4절)이다.
    double lodDistanceFactor = 1.0;
    // 그리기 거리 배율이다(render.view_distance_scale — 53.5절). 렌더러가 채운다.
    double viewDistanceScale = 1.0;
    Mat4d translatedWorldToView;
    Mat4d viewToTranslatedWorld;
    Mat4d viewToClip;
    Mat4d clipToView;
    // viewToClip·clipToView·translatedWorldToClip·clipToTranslatedWorld는 TAA jitter 포함이다(UE
    // GetViewToClip — 29.9절 RS6d). jitter 없는 넷(UE …NoAA)은 그림자 cascade·frustum·재투영이
    // 쓴다.
    Mat4d translatedWorldToClip;
    Mat4d clipToTranslatedWorld;
    Mat4d viewToClipNoJitter;
    Mat4d clipToViewNoJitter;
    Mat4d translatedWorldToClipNoJitter;
    Mat4d clipToTranslatedWorldNoJitter;
    // 화각 전체 각(라디안 x·y — 직교면 0)과 반의 tan(x, y)·그 역수(z, w — 직교면 1)다.
    double fieldOfViewX = 0.0;
    double fieldOfViewY = 0.0;
    double tanHalfFov[2] = {1.0, 1.0};
    double invTanHalfFov[2] = {1.0, 1.0};
    // translated world의 frustum이다(안쪽 normal — 원근 평면 넷, 직교와 먼 거리를 준 원근 다섯).
    ConvexVolume<double> frustum;
    // 가까운 평면(cm — 원근 nearPlane, 직교 orthoNearPlane)이다.
    double nearPlane = 0.0;
    // 직교 먼 평면(cm — ViewDesc::orthoFarPlane, 원근은 0 — UE View.OrthoFarPlane)이다.
    double orthoFarPlane = 0.0;
    IntVec2 renderSize;
    IntVec2 bufferSize;
    IntVec2 viewRectMin;
    // 표시 출력 사각형이다(29.8절 — ViewDesc::outputSize가 (0, 0)이면 render 사각형과 같다).
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // view 출력 대상·그 크기·첫 writer 지우기 색이다(ViewDesc 같은 이름 — 41.6a절 RS14a).
    RenderTextureRef outputTarget;
    IntVec2 outputTargetSize;
    LinearColor outputClear{0.0f, 0.0f, 0.0f, 1.0f};
    uint32 frameIndex = 0;
    float time = 0.0f;
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;
    bool worldPaused = false;
    // 이번 프레임 노출 전 배율이다. Automatic이면 MakeRenderView 뒤 렌더러가 정한다(51.4.1절 PP1a —
    // Renderer::BuildViews, View 상수를 채우기 전).
    float preExposure = 1.0f;
    PreExposureMode preExposureMode = PreExposureMode::Fixed;
    float preExposureOverride = 0.0f;
    // 이 view의 노출 readback을 회수·요청하는가다(UE bUpdateLastExposure — Automatic의 노출 갈래).
    bool exposureReadback = false;
    RenderPath renderPath = RenderPath::ForwardPlus;
    // 경로 추적으로 그린다(Docs/Design/RayScene 10장). 하늘 말고는 메시를 그리지 않는다.
    bool pathTraced = false;
    // post.exposureMethod는 결정된 노출 방식이다(51.4.6절 PP1f1 — ResolveAutoExposureMethod).
    PostSettings post;
    // post의 GI·반사 요청을 장치 능력으로 정한 결과다(35.2절). 렌더러가 넣는다. MakeRenderView가
    // 만든 값은 능력이 없다고 본 것이다.
    IndirectLightingResolution indirectLighting;
    // 노출 선택(CVar·show flag·고정 노출·디버그 보기 — 51.4.6절 PP1f1)이다.
    EyeAdaptationOptions eyeAdaptation;
    // 피사계 심도 show flag·가시화·품질 설정(ViewDesc 값 그대로 — 51.5.2절 PP2)이다. 그리는가는
    // DepthOfFieldEnabled(Renderer/PostDepthOfField.h)다.
    bool depthOfField = true;
    bool visualizeDepthOfField = false;
    float depthOfFieldInFocusDistance = 0.0f;
    ViewDepthOfFieldSettings depthOfFieldSettings;
    // motion blur 값(ViewDesc 같은 이름 — 51.6.2절 PP3)이다. post.motionBlur는
    // ResolveMotionBlurSettings로 덮어쓴 값이고, 그리는가는
    // MotionBlurEnabled(Renderer/PostMotionBlur.h)다.
    bool realtimeUpdate = false;
    bool motionBlur = true;
    bool visualizeMotionBlur = false;
    bool visualizeReprojection = false;
    // temporal super resolution 가시화(ViewDesc 값 그대로 — 54.9절 TS5d)다. 그리는가는 고른
    // 업스케일러를 아는 RendererGpu가 정한다.
    bool visualizeSuperResolution = false;
    // 거리장 시각화(ViewDesc 값 그대로 — 37.5d절 RD2c)다. capture view는 그리지 않는다.
    DistanceFieldVisualization distanceFieldVisualization = DistanceFieldVisualization::None;
    RaySceneVisualization raySceneVisualization = RaySceneVisualization::None;
    RadiaVisualization radiaVisualization = RadiaVisualization::None;
    PolyteVisualization polyteVisualization = PolyteVisualization::None;
    LayeredVisualization layeredVisualization = LayeredVisualization::None;
    IntVec2 layeredVisualizationPixel{-1, -1};
    bool cameraMotionBlur = true;
    ViewMotionBlurSettings motionBlurSettings;
    // custom depth 설정(51.9.5절 PP6b — ViewDesc 값 그대로)이다.
    ViewCustomDepthSettings customDepthSettings;
    // 반사 capture와 구운 조명 섞기(30.6.8절 RS7e3 — ViewDesc 값 그대로)다.
    ViewReflectionMixingSettings reflectionMixingSettings;
    // 후처리 머티리얼 설정(51.9.6절 PP6c — ViewDesc 값 그대로)이다. 그릴 목록은
    // RenderViewResult::postMaterials다.
    ViewPostMaterialSettings postMaterialSettings;
    // 렌즈 품질과 왜곡 설정(ViewDesc 값 그대로 — 51.7.2절 PP4)이다. show flag와 품질은 post.lens와
    // post.vignetteIntensity에 이미 적용했다(ResolveLensSettings).
    bool lensDistortion = true;
    ViewLensSettings lensSettings;
    // convolution bloom 품질(ViewDesc 값 그대로 — 51.8.11절 PP5c)이다.
    ViewBloomSettings bloomSettings;
    // 톤 매핑 LUT 설정과 화면 fade(ViewDesc 값 그대로 — 51.8.2절 PP5a)다. show flag는 post.color와
    // film* 값에 이미 적용했다(ResolveColorSettings).
    ViewColorSettings colorSettings;
    ViewFade fade;
    // 화면 값의 종류(ViewDesc 값 그대로 — 51.8.15절 PP5d1)다.
    ViewDisplayOutput displayOutput;
    // 색 보정 가시화(ViewDesc::visualizeColorGrading — 51.8.7절 PP5b)다. 그리는가는
    // ColorGradingVisualized(Renderer/PostVisualizeColorGrading.h)다.
    bool visualizeColorGrading = false;
    // 편집 보기 모드와 파생값이다(42.5a절 RN6a): lighting이 거짓이면 조명·AO·SSR·subsurface·GI·
    // 안개·대기 하늘을 그리지 않고, postProcessing이 거짓이면 post를
    // AA·bloom·sharpen·vignette·grain·dither 없음·수동 노출로 바꾸고 tone map은 gamma만이다(UE
    // Lighting·PostProcessing show flag).
    RenderViewMode viewMode = RenderViewMode::Lit;
    bool lighting = true;
    bool postProcessing = true;
    // 직접광을 더하는가다(42.5b절 RN6b — Reflections면 거짓: Deferred 직접광 pass를 그리지 않고
    // Forward 직접광은 셰이더가 viewMode로 건너뛴다, UE LightRendering.cpp:1458–1460).
    bool directLighting = true;
    // Wireframe 보기 모드로 그리는가와 배경색이다(42.5c절 RN6c — 장치에 wireframe 채우기가 없으면
    // 렌더러가 Lit으로 바꿔 만들므로 거짓이다).
    bool wireframe = false;
    LinearColor wireframeBackground{0.0f, 0.0f, 0.0f, 1.0f};
    // Lightmap Density나 Lightmap Texels 보기 모드로 그리는가다(Ignis 14.19.3·14.19.6절 — 셰이더가
    // 없으면 렌더러가 Lit으로 바꿔 만들므로 거짓이다). 둘은 pass가 같다.
    bool lightmapDensity = false;
    // Stationary Light Overlap 보기 모드로 그리는가다(Ignis 14.19.4절 — depth prepass와 전체 화면
    // pass 하나, 셰이더가 없으면 렌더러가 Lit으로 바꿔 만든다).
    bool stationaryLightOverlap = false;
    // 볼륨 라이트맵 표본 구를 그리는가다(Ignis 14.19.5절 — 조명이 있는 view만).
    bool showVolumeLightmapSamples = false;

    // 장면 색을 보기 모드 pass 하나로 그리는가다(base pass·decal·조명이 없다). depth prepass는
    // stationaryLightOverlap만 그린다.
    bool IsViewModePass() const noexcept {
        return wireframe || lightmapDensity || stationaryLightOverlap;
    }

    // 지형 강제 LOD다(ViewDesc::forcedLod 그대로 — 45.2.9절 TNR1b3, −1 = 없음).
    int32 forcedLod = -1;
    // Subsurface 투과 기준 거리(m — ViewDesc 값을 [0.05, 1]로 자른 것, 32.3절 RS9a1)다.
    float subsurfaceTransmittanceDistance = DefaultSubsurfaceTransmittanceDistance;
    // SubsurfaceProfile 화면 공간 산란을 켠 view인가(Deferred ∧ ViewDesc::subsurfaceEnable ∧ 배율 >
    // 0 — UE IsSubsurfaceEnabled ∧ 비 forward, 32.6.13절 RS9b2b)와 음수를 0으로 자른 배율이다(UE
    // GetSubsurfaceRadiusScale max(0, ·)).
    bool subsurfaceScattering = false;
    float subsurfaceScale = DefaultSubsurfaceScale;
    // 이종 볼륨을 그리는가(ViewDesc::heterogeneousVolumes — UE show flag, 47.5b절 HV2)다.
    bool heterogeneousVolumes = true;
    // 오프라인 렌더인가(ViewDesc::offlineRender — UE View.bIsOfflineRender, 47.5d절 HV5)다.
    bool offlineRender = false;
    // 지역 노출 가시화인가(ViewDesc::visualizeLocalExposure — UE show flag, 51.4.5절 PP1e2)다.
    bool visualizeLocalExposure = false;
    // HDR 가시화인가(ViewDesc::visualizeHdr ∧ ¬wireframe — UE bVisualizeHDR, 51.4.5절 PP1e3)다.
    bool visualizeHdr = false;
    // 산란 모드(UE GetSubsurfaceModeForView — 32.8.3절 RS9b3a)와 음수를 0으로 자른 passthrough
    // 문턱이다. 산란 켬 view만 의미가 있다.
    SubsurfaceMode subsurfaceMode = SubsurfaceMode::Bypass;
    float subsurfaceSubpixelThreshold = DefaultSubsurfaceSubpixelThreshold;
    // 분리형 표본 집합(최댓값으로 자름)과 입력 bilinear 필터다(32.8.4절 RS9b3b).
    uint32 subsurfaceSampleSet = DefaultSubsurfaceSampleSet;
    bool subsurfaceBilinearFilter = true;
    // 늘 분리형인가(UE bForceRunningInSeparable — burley.quality 0이거나 HalfRes ∧
    // force_separable, 32.9.2절 RS9b4)와 Burley 설정(표본 수 고정값은 상한으로 자름)이다.
    bool subsurfaceForceSeparable = true;
    uint32 subsurfaceBurleyNumSamplesOverride = 0;
    uint32 subsurfaceBurleyMinMipsTileCount = DefaultSubsurfaceBurleyMinMipsTileCount;
    bool subsurfaceBurleyProfileIdCache = true;
    bool subsurfaceBurleyBilateralNormal = true;
    // 굴절이 있는 1표본 view의 분리 반투명 설정이다(28.4.1절 RS5c2 — 실제 사용은
    // StandardTranslucencySeparated 판정, 기본 끔 — UE와 같다).
    bool translucencyStandardSeparated = false;
    // AfterDOF·AfterMotionBlur 분리 반투명 설정이다(28.4.2절 RS5c3 — 실제 사용은 capture face
    // view를 뺀 판정, 기본 켬 — UE와 같다).
    bool translucencySeparate = true;
    // DOF view가 초점 뒤 AfterDOF 반투명을 DOF 앞에 그리는 거리다(51.5.9절 PP2d —
    // ViewDesc::translucencyAutoBeforeDepthOfField).
    float translucencyAutoBeforeDepthOfField = 0.5f;
    // 출력 알파 반전이다(46.4절 HO1 — ViewDesc::alphaInvert).
    bool alphaInvert = false;
    // primitive alpha holdout 허용이다(46.5절 HO2 — ViewDesc::allowPrimitiveAlphaHoldout).
    bool allowPrimitiveAlphaHoldout = true;
    // TAA(29.9절 RS6d): TAA view인가, MainUpsampling인가, jitter(render 픽셀 — x 오른쪽·y 아래),
    // 표본 번호와 수열 길이다. TAA가 아니면 거짓·(0, 0)·0·1이다.
    bool temporalAA = false;
    bool temporalUpsampling = false;
    Vec2 temporalJitter;
    uint32 temporalSampleIndex = 0;
    uint32 temporalSampleCount = 1;
};

// ViewDesc 계약 검사다(22.4절 개정 24 — 같은 packet 중복 id는 렌더러가 본다). 위반이면 영어 이유,
// 아니면 nullptr다.
ROCKS_RENDERER_API const char* ValidateViewDesc(const ViewDesc& desc) noexcept;

// view를 만든다. 오류: InvalidArgument(ValidateViewDesc 위반, 또는 검사를 통과한 극단 입력 — 아주
// 작은 화각·near·폭이나 아주 큰 폭 — 으로 투영·역행렬·frustum 평면이 유한하지 않음). 렌더러는 그
// view를 계약 위반으로 뺀다.
ROCKS_RENDERER_API Result<RenderView> MakeRenderView(const ViewDesc& desc) noexcept;

// desc의 cameraRotation 대신 translated world → view 회전 행렬(행 벡터, view x 오른쪽·y 위·z 앞)을
// 쓴다(반사 capture face — UE CalcCubeFaceViewRotationMatrix를 Rotator·roll 없이 그대로, 30.3절
// RS7b2). 그 밖은 MakeRenderView와 같다.
ROCKS_RENDERER_API Result<RenderView> MakeRenderView(const ViewDesc& desc,
                                                     const Mat4d& translatedWorldToView) noexcept;

// View 상수 CPU 값을 채운다(22.4절 — 21.8절 칸). previous는 이전 프레임 view(처음·cut·빠진
// 프레임이면 current와 같은 값), frame은 렌더러 프레임 번호다.
ROCKS_RENDERER_API void FillViewConstants(const RenderView& current, const RenderView& previous,
                                          uint64 frame, ViewConstants& out) noexcept;

// 편집 pass(hit proxy·선택 깊이 — 49.4·49.5절 SP-RN2)의 View 상수를 만든다: scene(그 view의 View
// 상수)에서 jitter 없는 투영(UE hit proxy는 jitter가 없다), 출력 크기 대상(원점 0 — render
// 크기·view 사각형·버퍼 크기가 출력 크기), 1표본으로 바꾼 값이다.
ROCKS_RENDERER_API void MakeEditorViewConstants(const RenderView& view, const ViewConstants& scene,
                                                ViewConstants& out) noexcept;

// double 행렬을 셰이더 float 행렬로 옮긴다(같은 행·열 — 행 벡터 p·M 규약 그대로). 예:
// constants.clipToPrevClip = render::ToShaderMatrix(result.clipToPrevClip).
ROCKS_RENDERER_API shader::ShaderFloat4x4 ToShaderMatrix(const Mat4d& matrix) noexcept;

// view 전방(+Z)의 world 방향(단위)이다.
//
// 예: const double distance = Dot(center - view.cameraLocation, render::ViewForwardOf(view));
ROCKS_RENDERER_API Vec3d ViewForwardOf(const RenderView& view) noexcept;

// double 값을 상위·하위 float로 나눈다(high = float(v), low = float(v − high) — UE FDFScalar).
ROCKS_RENDERER_API void SplitDoubleFloat(const Vec3d& value, shader::ShaderFloat3& high,
                                         shader::ShaderFloat3& low) noexcept;

// device Z → view 깊이 변환(UE CreateInvDeviceZToWorldZTransform — SceneView.cpp:498)이다. 원근
// (M33 < 1)은 (0, 0, 1/M32, M22/M32 − 1e-13)(M32가 0이면 1e-8), 직교는 (1/M22, −M32/M22 + 1, 0,
// 1)이다(계산은 UE처럼 float). 예: constants.invDeviceZToWorldZTransform =
// ToShader(…(view.viewToClip)).
ROCKS_RENDERER_API Vec4 ComputeInvDeviceZToWorldZTransform(const Mat4d& viewToClip) noexcept;

// 그 변환으로 device Z를 view 깊이로 바꾼다(UE ConvertFromDeviceZ — float).
ROCKS_RENDERER_API float ConvertFromDeviceZ(float deviceZ, const Vec4& transform) noexcept;

} // namespace rocks::render
