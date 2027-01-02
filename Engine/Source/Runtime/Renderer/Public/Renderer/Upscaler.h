#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/SlottedCompute.h>
#include <Renderer/UpscalerVersion.h>

// 업스케일러 계약이다(Docs/Design/Renderer 29.8절 RS6c, 계획 12.1절 — UE ISpatialUpscaler·
// ITemporalUpscaler). render 크기의 색을 출력 사각형 크기로 옮기는 pass를 그래프에 넣는다. 사슬 안
// 자리는 종류가 정한다: spatial은 tone map·FXAA 뒤(LDR 부호화 입력), temporal은 tone map 앞(HDR —
// RS6d). 내장은 SpatialUpscaler(UE AddDefaultUpscalePass)와 TemporalUpscaler(UE TAA MainUpsampling
// — 29.9절)이고 외부(FSR·DLSS·XeSS)는 U2·U3이다.
//
// 사용 예(사슬이 view마다 — 입력은 tone map 뒤 LDR 중간):
//   render::SpatialUpscaler upscaler(opened.upscaleRequest, opened.upscaleInputSlot,
//                                    settings.upscaleMethod);
//   render::UpscaleInputs in;
//   in.color = ldr;  in.renderSize = renderSize;
//   in.swapChain = swapChain;  in.outputRectMin = outputMin;  in.outputSize = outputSize;
//   auto written = upscaler.AddPasses(graph, cache, in);  // 스왑체인이면 null 텍스처
namespace rocks::render {

class ShaderSet;
struct LensDistortionShaders;

enum class UpscalerKind : uint8 {
    // 한 프레임만 읽는다(tone map 뒤, LDR 부호화 입력).
    Spatial = 0,
    // 이력을 쓴다(tone map 앞, HDR 입력 — RS6d).
    Temporal = 1,
};

// 업스케일러의 능력이다(QueryCaps).
struct UpscalerCaps {
    // 이 장치에서 쓸 수 있는지다. 거짓이면 나머지 칸은 뜻이 없다.
    bool supported = false;
    UpscalerKind kind = UpscalerKind::Spatial;
    // 필요 입력이다(깊이, motion vector, 투영 jitter, 노출 텍스처).
    bool needsDepth = false;
    bool needsMotion = false;
    bool needsJitter = false;
    bool needsExposure = false;
    // HDR(선형 장면) 입력을 받는지다. 거짓이면 tone map 뒤 부호화 값이다.
    bool hdrInput = false;
    // 내부 sharpen이 있는지다(있으면 사슬 sharpen과 겹치지 않게 호스트가 고른다).
    bool internalSharpen = false;
    // history 알파를 옮기는지다(PostSettings::propagateAlpha view — 50.6절 UP2c). 거짓이면 그런
    // view는 내장으로 돈다(AlphaUnsupported).
    bool propagatesAlpha = false;
    // 직교 view를 받는지다(50.6절 UP2c — 거짓이면 직교 view는 내장, ProjectionUnsupported).
    bool orthographic = false;
    // 반투명 앞 장면 색(UpscaleInputs::preTranslucencyColor)을 읽는지다(50.6절 UP2d — FSR reactive
    // 생성). 참이면 렌더러가 반투명이 있는 view에 복사본을 준다.
    bool needsPreTranslucencyColor = false;
    // DOF 뒤 별도 반투명(UpscaleInputs::separateTranslucency)을 스스로 합성하는지다(54.3절 TS3).
    // 거짓이면 렌더러가 장면 색에 합성해서 준다.
    bool composesSeparateTranslucency = false;
    // 렌즈 왜곡(UpscaleInputs::lensDistortion)을 스스로 하는지다(54.8절 TS5c). 거짓이면 다 그린
    // 화면을 마지막에 왜곡한다.
    bool distortsLens = false;
    // 받는 화면 비율(render ÷ 출력, 축마다) 범위다.
    float minFraction = 0.0f;
    float maxFraction = 0.0f;
    // supported가 거짓이어도 읽은 버전이면 준다. 내장은 0이다.
    UpscalerVersion version;
};

// TAA history 형식이다(29.9절 — UE High PF_FloatRGBA, compute UAV).
inline constexpr graphics::PixelFormat TemporalAAHistoryFormat = graphics::PixelFormat::RGBA16Float;

// 출력 크기와 원하는 비율이다(Configure).
struct UpscaleConfig {
    IntVec2 outputSize;
    float fraction = 1.0f;
};

// Configure 결과다: 이 업스케일러가 쓸 render 크기와 실제 비율이다.
struct UpscalePlan {
    IntVec2 renderSize;
    float fraction = 1.0f;
};

// AddPasses 입력이다(그래프 자원은 같은 그래프의 것).
struct UpscaleInputs {
    // 입력 색과 그 사각형이다. spatial은 원점 사각형 LDR 중간(PostLdrFormat)이다.
    GraphTexture color{};
    IntVec2 colorRectMin;
    IntVec2 renderSize;
    // temporal 입력이다(UpscalerCaps의 needs* — 없으면 null). 깊이·motion은 color와 같은 텍스처
    // 크기·view 사각형이다. motion null은 전부 정적(UE BlackDummy), exposure null은 노출 1이다.
    GraphTexture depth{};
    GraphTexture motion{};
    GraphTexture exposure{};
    // 장면 스텐실 읽기 view다(내장 temporal — RendererStencilResponsiveAA bit가 켜진 화소는 이력을
    // 덜 쓴다, 53.8절). null이면 그런 화소가 없다.
    GraphTextureView stencil{};
    GraphTexture reactiveMask{};
    GraphTexture transparencyMask{};
    // 출력: 스왑체인이 null이 아니면 그 스왑체인, 아니면 outputTexture(RendererDisplayFormat 렌더
    // 타깃)의 출력 사각형이다.
    graphics::SwapChainHandle swapChain{};
    GraphTexture outputTexture{};
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // 출력 대상을 먼저 지울지(처음 쓰는 view)다. 아니면 Load다(사각형 밖 보존).
    bool clearOutput = true;
    graphics::ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    // temporal 입력이다: view, 투영 jitter(픽셀), 프레임 간격(초), 이력 버림.
    ViewId view{};
    // view가 속한 장면이다(외부 어댑터의 history 키는 (scene, view) — 50.5절 UP1, 내장은 읽지
    // 않는다).
    RenderSceneId scene{};
    Vec2 jitter;
    float deltaTime = 0.0f;
    bool resetHistory = false;
    // 외부 어댑터의 입력이다(50.6절 UP2c): 엔진 셰이더 집합(사슬이 채운다 — 어댑터는 자기 CS
    // 항목을 집합·epoch가 바뀌면 다시 연다), 원근 near(cm), 수평·수직 tan(화각 / 2), RCAS 세기(0–1,
    // 0이면 끔). 내장은 읽지 않는다.
    ShaderSet* engineShaders = nullptr;
    float nearPlane = 0.0f;
    Vec2 tanHalfFov;
    float sharpness = 0.0f;
    // DLSS의 모델이다(50.8a절). 다른 업스케일러는 읽지 않는다.
    DlssModel dlssModel = DlssModel::Auto;
    // 반투명 앞 장면 색(50.6절 UP2d — color와 같은 extent·view 사각형, 안개·하늘까지 그린
    // 1표본)이다. caps needsPreTranslucencyColor이고 반투명을 그린 view만 있고 나머지는 null이다.
    GraphTexture preTranslucencyColor{};
    // color에 합성하지 않은 DOF 뒤 반투명(54.3절 — color와 같은 extent·view 사각형, 1표본, rgb 색,
    // a 투과)이다. caps composesSeparateTranslucency인 방식에만 준다. passthrough면 합성해도 장면
    // 알파를 그대로 둔다(alpha holdout view).
    GraphTexture separateTranslucency{};
    bool passthroughTranslucencyAlpha = false;
    // 내장 temporal(29.9절)의 입력이다: color 텍스처 폭·높이, 직전 출력(원점 사각형 history —
    // null이면 이력 버림과 같다)과 그 크기·preExposure, 이번 preExposure, 현재 → 이전 jitter 없는
    // clip 행렬, 양자화 프레임 번호(ViewDesc::frameIndex)다.
    IntVec2 colorExtent;
    GraphTexture history{};
    IntVec2 historySize;
    float historyPreExposure = 1.0f;
    float preExposure = 1.0f;
    Mat4d clipToPrevClip = Mat4d::Identity();
    uint32 frameIndex = 0;
    // 엔진 super resolution(54.2절 9항)의 입력이다: 설정, 카메라 이동을 뺀 clipToPrevClip(시차를
    // 가른다), jitter 없는 view → clip 투영(깊이 해독과 직교 판정), 카메라 위치와 카메라 기준 세계
    // ↔ clip 행렬(jitter 없음 — 오래된 이력을 되살릴 자리, 54.4절)이다. 다른 방식은 읽지 않는다.
    PostSuperResolutionSettings superResolution;
    Mat4d rotationalClipToPrevClip = Mat4d::Identity();
    Mat4d viewToClip = Mat4d::Identity();
    // gbufferB는 shading model 칸(a)만 읽는다(가는 물체 판정 54.5절 — color와 같은 extent·view
    // 사각형). Forward+ view는 null이다.
    GraphTexture gbufferB{};
    Vec3d cameraLocation;
    Mat4d translatedWorldToClip = Mat4d::Identity();
    Mat4d clipToTranslatedWorld = Mat4d::Identity();
    // 렌즈 왜곡이다(54.8절 TS5c). enabled면 lensDistortionLut(크기는 lensDistortion.lutSize)로
    // 왜곡한 화면을 낸다. caps distortsLens인 방식에만 준다. 셰이더는 왜곡하지 않는 프레임에도 준다
    // — 앞 프레임의 이력이 왜곡됐으면 그 LUT를 다시 만든다.
    LensDistortionPlan lensDistortion;
    GraphTexture lensDistortionLut{};
    const LensDistortionShaders* lensDistortionShaders = nullptr;
    // null이 아니면 엔진 super resolution이 가시화(54.9절)를 그려 여기에 넣는다. 화면에는 돌려주는
    // 색 대신 이것을 보이고, 다음 프레임이 읽을 이력은 돌려준 색 그대로다. 다른 방식은 읽지
    // 않는다.
    GraphTexture* visualization = nullptr;
    // 알파 전파(46.4절 HO1 — PostSettings::propagateAlpha): 내장 temporal은 history 알파에 장면
    // 색 a를 섞고(antighost 끔), spatial은 입력 a를 UE ProcessAlpha로 쓴다. invertAlpha는 spatial
    // 출력 a = 1 − a다(전파가 켜졌을 때만).
    bool propagateAlpha = false;
    bool invertAlpha = false;
};

// 업스케일러 interface다. 객체는 렌더러 스레드 하나에서 쓴다.
class ROCKS_RENDERER_API Upscaler {
public:
    virtual ~Upscaler() = default;

    // 장치에서의 능력이다.
    virtual UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept = 0;

    // 출력 크기와 원하는 비율로 render 크기를 정한다. 실패: 출력 크기 < 1, 비율이 능력 범위 밖
    // (NaN 포함) InvalidArgument.
    virtual Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept = 0;

    // 업스케일 pass를 넣는다. 반환은 출력 텍스처(스왑체인 출력이면 null)다. 실패: 입력 누락·
    // render ÷ 출력 비 범위 밖 InvalidArgument(Log Error), 그래프 오류.
    virtual Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                           const UpscaleInputs& inputs) noexcept = 0;

    // view의 이력을 버린다(view 제거·cut). 이력 없는 업스케일러는 아무것도 하지 않는다.
    virtual void RetireView(ViewId view) noexcept = 0;
};

// 내장 spatial 업스케일러다(UE ISpatialUpscaler::AddDefaultUpscalePass — 필터는 UpscaleMethod).
// 입력은 sRGB 부호화 LDR이고 출력은 sRGB view 대상에 선형으로 되돌려 쓴다. request·slot은
// OpenPostChain의 upscaleRequest·upscaleInputSlot이다. softness와 sharpening은 [0, 1]이다
// (PostSettings::upscaleSoftness·upscaleSharpening).
class ROCKS_RENDERER_API SpatialUpscaler final : public Upscaler {
public:
    SpatialUpscaler(const GraphicsPipelineRequest& request, uint32 inputSlot, UpscaleMethod method,
                    float softness = 1.0f, float sharpening = 0.0f) noexcept;

    UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;
    Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept override;
    Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                   const UpscaleInputs& inputs) noexcept override;
    void RetireView(ViewId view) noexcept override;

private:
    GraphicsPipelineRequest request;
    uint32 inputSlot = 0;
    UpscaleMethod method = UpscaleMethod::CatmullRom;
    float softness = 1.0f;
    float sharpening = 0.0f;
};

// 내장 temporal 업스케일러의 열린 compute 파이프라인과 읽기 slot이다(OpenPostChain).
struct TemporalUpscalerShaders {
    SlottedComputePipeline pipeline;
    uint32 sceneColorSlot = 0;
    uint32 depthSlot = 0;
    uint32 velocitySlot = 0;
    uint32 historySlot = 0;
    uint32 exposureSlot = 0;
    uint32 stencilSlot = 0;
};

// 내장 temporal 업스케일러다(Docs/Design/Renderer 29.9절 RS6d1 — UE TAA MainUpsampling, 품질 High).
// render 사각형의 HDR 장면 색을 출력 크기 새 history(TemporalAAHistoryFormat, 원점 사각형)로
// 만든다 — 그 텍스처가 사슬의 다음 장면 색이고 다음 프레임 history다. 이력 수명(export·import)은
// 호출자(RendererGpu)가 맡는다. 비율 100%에서도 쓴다(UE r.TemporalAA.Upsampling 1).
// upsampling 거짓이면 Main(29.9절 RS6d2 — UE TAA_PASS_CONFIG 0)이다: 출력 = render 크기만 받고(그
// 뒤 spatial upscale은 사슬이 붙인다) shaders는 OpenPostChain의 temporalMain이다.
//
// 사용 예(사슬 — AA가 TemporalAA인 view):
//   render::TemporalUpscaler upscaler(opened.temporal);
//   render::UpscaleInputs in;
//   in.color = sceneColor;  in.colorRectMin = viewRectMin;  in.colorExtent = extent;
//   in.renderSize = renderSize;  in.outputSize = outputSize;  in.depth = depth;  in.motion =
//   velocity; in.history = imported;  in.historySize = size;  in.jitter = view.temporalJitter;  ...
//   auto history = upscaler.AddPasses(graph, cache, in);  // 새 history(출력 크기)
class ROCKS_RENDERER_API TemporalUpscaler final : public Upscaler {
public:
    explicit TemporalUpscaler(const TemporalUpscalerShaders& shaders,
                              bool upsampling = true) noexcept;

    UpscalerCaps QueryCaps(const graphics::DeviceCaps& caps) const noexcept override;
    Result<UpscalePlan> Configure(const UpscaleConfig& config) const noexcept override;
    // 실패: color·depth null, 크기 없음, 비율 범위 밖, preExposure ≤ 0(NaN 포함), history가 있는데
    // 크기·preExposure가 없음, Main인데 출력 ≠ render 크기 InvalidArgument(Log Error), 그래프 오류.
    Result<GraphTexture> AddPasses(RenderGraph& graph, PipelineCache& cache,
                                   const UpscaleInputs& inputs) noexcept override;
    void RetireView(ViewId view) noexcept override;

private:
    TemporalUpscalerShaders shaders;
    bool upsampling = true;
};

} // namespace rocks::render
