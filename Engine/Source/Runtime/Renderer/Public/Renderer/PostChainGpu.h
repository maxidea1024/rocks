#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredVisualizeGpu.h>
#include <Renderer/PolyteVisualizeGpu.h>
#include <Renderer/VirtualShadowLightStats.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowVisualizeGpu.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostConvolutionBloomGpu.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostColorGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/PostLensGpu.h>
#include <Renderer/PostMaterialSource.h>
#include <Renderer/PostMotionBlurGpu.h>
#include <Renderer/PostSmaaGpu.h>
#include <Renderer/PostVisualizeColorGradingGpu.h>
#include <Renderer/PostVisualizeDepthOfFieldGpu.h>
#include <Renderer/PostVisualizeMotionGpu.h>
#include <Renderer/PostVisualizeLocalExposure.h>
#include <Renderer/SlottedCompute.h>
#include <Renderer/Upscaler.h>

// 후처리 사슬(PostChain)의 그래프 쪽이다(Docs/Design/Renderer 29장 RS6a–d). view 하나의
// SceneColor를 TAA(RS6d — AA가 TemporalAA면, 출력 크기 history가 그 뒤 장면 색) → motion
// blur(51.6.7절 PP3c — 켜진 view만) → AfterMotionBlur 반투명 합성 → histogram(PC6) →
// 노출 → bloom(PC7) → CombineLUT → tone map(PC8) → FXAA(PC9) → 지역 노출 가시화(51.4.5절 PP1e2 —
// 켜진 view만) → spatial upscale(PC10)으로 표시 색에 옮긴다. 노출은 직전 프레임 노출 텍스처(이력)를
// 읽어 적응한다. 출력은 스왑체인(호스트 표시 대상) 또는 그래프 텍스처의 출력 사각형이다.
// RendererGpu가 view의 장면 pass 뒤에 넣고, 시험은 합성 SceneColor로 직접 부른다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 사슬 하나):
//   render::PostChainShaders post;
//   render::OpenPostChain(allocator, engineSet, cache, post);
//   render::PostChainInputs inputs;
//   inputs.sceneColor = sceneColor;  inputs.sceneColorExtent = bufferSize;  inputs.viewRectMin =
//   ...;  inputs.renderSize = ...; inputs.settings = &view.post;  inputs.deltaTime =
//   view.deltaTime; inputs.previousExposure = imported;  // 없으면 null — 바로 목표
//   inputs.outputTexture = display;      // 또는 inputs.swapChain
//   auto outputs = render::AddPostChainPasses(graph, cache, post, inputs);
//   graph.ExportTexture(outputs.Value().exposure);   // 다음 프레임 이력
namespace rocks::render {

// 노출 텍스처(1×1 — (노출 배율, 목표 배율, 평균 휘도, 보정)), histogram(폭 bucket 수, 행 group),
// 형식이다(29.3·29.4절).
inline constexpr graphics::PixelFormat PostExposureFormat = graphics::PixelFormat::RGBA32Float;
inline constexpr graphics::PixelFormat PostHistogramFormat = graphics::PixelFormat::R32Float;
// 노출 readback 판 형식이다(51.4.1절 PP1a — float bit를 byte 넷으로, 장치 readback의 4 byte texel
// RenderTarget 계약·GLES image rgba8).
inline constexpr graphics::PixelFormat PostExposureReadbackFormat =
    graphics::PixelFormat::RGBA8Unorm;
// bloom 단 텍스처 형식이다(29.7절 — UE PF_FloatRGB, GLES image 저장 때문에 RGBA16Float).
inline constexpr graphics::PixelFormat PostBloomFormat = graphics::PixelFormat::RGBA16Float;
// 노출 보정 커브 LUT 형식이다(51.4.2절 PP1b3 — UE PF_R16F, 업로드만 하므로 GLES image 제약과 무관).
inline constexpr graphics::PixelFormat ExposureCurveLutFormat = graphics::PixelFormat::R16Float;
// 지역 노출 bilateral grid 형식이다(51.4.3절 PP1c1 — UE PF_G32R32F는 GLES image 형식이 아니라서
// RGBA32Float, zw는 쓰지 않는다).
inline constexpr graphics::PixelFormat LocalExposureGridFormat = graphics::PixelFormat::RGBA32Float;
// mini font·canvas 글자 표 형식이다(51.4.5절 PP1e1 — 업로드만 한다): mini font(UE r 채널 텍스처),
// 줄 표(위치·색 — 정수 위치가 float로 정확), 문자 표(ASCII ÷ 255)다.
inline constexpr graphics::PixelFormat MiniFontFormat = graphics::PixelFormat::R8Unorm;
inline constexpr graphics::PixelFormat PostCanvasLinesFormat = graphics::PixelFormat::RGBA32Float;
inline constexpr graphics::PixelFormat PostCanvasCharsFormat = graphics::PixelFormat::R8Unorm;
// FXAA 품질 값(UE PostProcessAA.cpp — fxaaQualitySubpix·EdgeThreshold·EdgeThresholdMin)이다.
inline constexpr float PostFxaaSubpix = 0.75f;
inline constexpr float PostFxaaEdgeThreshold = 0.166f;
inline constexpr float PostFxaaEdgeThresholdMin = 0.0833f;
// 양자화 dither가 가정하는 채널의 비트 수다. 표시 대상은 8이고, 설정이 줄 수 있는 가장 큰 값은
// 16이다.
inline constexpr int32 PostQuantizationDitherDisplayBits = 8;
inline constexpr int32 MaxPostQuantizationDitherBits = 16;

// 양자화 dither의 폭 1/(2^비트 수 − 1)이다(UE BackbufferQuantizationDithering). 끈 설정이면 0이다.
// 비트 수가 0 이하면 표시 대상의 8을 쓰고, 큰 값은 MaxPostQuantizationDitherBits로 자른다.
constexpr float PostQuantizationDitherWidth(const PostSettings& settings) noexcept {
    if (!settings.quantizationDither) {
        return 0.0f;
    }

    int32 bits = settings.quantizationDitherBits;
    if (bits <= 0) {
        bits = PostQuantizationDitherDisplayBits;
    } else if (bits > MaxPostQuantizationDitherBits) {
        bits = MaxPostQuantizationDitherBits;
    }

    return 1.0f / static_cast<float>((1 << bits) - 1);
}

// 열린 사슬 셰이더다(OpenPostChain).
struct PostChainShaders {
    SlottedComputePipeline histogram;
    SlottedComputePipeline eyeAdaptation;
    // 톤 매핑 LUT CS들(51.8절 PP5a)이다.
    PostColorShaders color;
    SlottedComputePipeline bloomDownsample;
    SlottedComputePipeline bloomBlur;
    // 노출 readback 판 CS(51.4.1절 PP1a)와 노출 읽기 slot이다.
    SlottedComputePipeline exposureReadback;
    uint32 exposureReadbackExposureSlot = 0;
    // 평균 지역 노출 읽기 slot(51.4.3절 PP1c1)이다.
    uint32 exposureReadbackLocalSlot = 0;
    // Basic 노출 CS(51.4.2절 PP1b2)와 사슬 마지막 단·직전 노출 읽기 slot이다.
    SlottedComputePipeline basicEyeAdaptation;
    uint32 basicColorSlot = 0;
    uint32 basicPreviousSlot = 0;
    // 보정 커브 LUT·미터링 mask 읽기 slot이다(51.4.2절 PP1b3).
    uint32 basicCurveSlot = 0;
    uint32 basicMaskSlot = 0;
    uint32 eyeCurveSlot = 0;
    uint32 histogramMaskSlot = 0;
    // histogram CS의 진단 출력 판(51.4.6절 PP1f4)과 그 읽기 slot이다.
    SlottedComputePipeline histogramDebug;
    uint32 histogramDebugSceneColorSlot = 0;
    uint32 histogramDebugMaskSlot = 0;
    // 지역 노출(51.4.3절 PP1c1): grid CS·blurred 입력 log 휘도 CS와 입력 slot, 노출 CS 둘의 상수
    // 블록 LocalExposure slot이다.
    SlottedComputePipeline localExposureGrid;
    SlottedComputePipeline localExposureLogLuminance;
    uint32 localExposureGridSceneSlot = 0;
    uint32 localExposureLogSceneSlot = 0;
    uint32 eyeLocalExposureSlot = 0;
    uint32 basicLocalExposureSlot = 0;
    // 지역 노출 적용(51.4.3절 PP1c2): tone map PS·bloom 축소 CS의 grid·blurred 읽기 slot과 상수
    // 블록 LocalExposure slot이다.
    uint32 tonemapGridSlot = 0;
    uint32 tonemapBlurredSlot = 0;
    uint32 tonemapLocalExposureSlot = 0;
    uint32 bloomGridSlot = 0;
    uint32 bloomBlurredSlot = 0;
    uint32 bloomLocalExposureSlot = 0;
    // exposure fusion(51.4.4절 PP1d): setup CS와 장면 색·노출 읽기 slot, 섞기 CS와 노출·가중·굵은
    // 노출·굵은 결과 읽기 slot, tone map PS의 ExposureFusion 읽기 slot이다.
    SlottedComputePipeline fusionSetup;
    uint32 fusionSetupSceneSlot = 0;
    uint32 fusionSetupExposureSlot = 0;
    SlottedComputePipeline fusionBlend;
    uint32 fusionBlendExposuresSlot = 0;
    uint32 fusionBlendWeightsSlot = 0;
    uint32 fusionBlendCoarserSlot = 0;
    uint32 fusionBlendPreviousSlot = 0;
    uint32 tonemapFusionSlot = 0;
    // tone map의 렌즈 텍스처 slot(먼지 mask·vignette·grain·grain 합)과 상수 블록 PostLens
    // slot(51.7.3절 PP4a)이다.
    uint32 tonemapLensTextureSlots[PostLensTextureCount] = {};
    uint32 tonemapLensSlot = 0;
    // 아래 요청들의 색 대상 형식은 그릴 때 대상의 형식으로 바꾼다.
    GraphicsPipelineRequest tonemapRequest;
    GraphicsPipelineRequest fxaaRequest;
    // settings.antiAliasing이 Smaa일 때 FXAA 자리에 넣는다(53.8절 FU8).
    SmaaShaders smaa;
    GraphicsPipelineRequest upscaleRequest;
    // canvas 글자 PS(51.4.5절 PP1e1)와 읽기 slot(입력 LDR·mini font·줄 표·문자 표)이다.
    GraphicsPipelineRequest canvasRequest;
    uint32 canvasInputSlot = 0;
    uint32 canvasFontSlot = 0;
    uint32 canvasLinesSlot = 0;
    uint32 canvasCharsSlot = 0;
    // 지역 노출 가시화 PS(51.4.5절 PP1e2)와 읽기 slot(HDR 장면 색·LDR·노출·grid·
    // blurred·fusion 결과·노출 셋·가중)·상수 블록 LocalExposure slot, 칸 섞기 PS(LDR — UE CW_RGB
    // SourceAlpha·InverseSourceAlpha)와 칸 텍스처 slot이다.
    GraphicsPipelineRequest visualizeRequest;
    uint32 visualizeHdrSlot = 0;
    uint32 visualizeLdrSlot = 0;
    uint32 visualizeExposureSlot = 0;
    uint32 visualizeGridSlot = 0;
    uint32 visualizeBlurredSlot = 0;
    uint32 visualizeFusionSlot = 0;
    uint32 visualizeExposuresSlot = 0;
    uint32 visualizeWeightsSlot = 0;
    uint32 visualizeLocalExposureSlot = 0;
    GraphicsPipelineRequest visualizeBufferRequest;
    uint32 visualizeBufferInputSlot = 0;
    // HDR 가시화 PS(51.4.5절 PP1e3 — LDR 중간에만 쓴다)와 읽기 slot(LDR·HDR 장면 색·노출·축소
    // histogram·mini font), histogram 행 축소 CS와 행 텍스처 읽기 slot이다.
    GraphicsPipelineRequest visualizeHdrRequest;
    uint32 visualizeHdrLdrSlot = 0;
    uint32 visualizeHdrSceneSlot = 0;
    uint32 visualizeHdrExposureSlot = 0;
    uint32 visualizeHdrHistogramSlot = 0;
    uint32 visualizeHdrFontSlot = 0;
    uint32 visualizeHdrIlluminanceSlot = 0;
    SlottedComputePipeline histogramReduce;
    uint32 histogramReduceInputSlot = 0;
    // DOF 가시화 PS(51.5.11절 PP2f — LDR 중간에만 쓴다)다.
    VisualizeDepthOfFieldShaders visualizeDepthOfField;
    ColorScopeShaders visualizeColorGrading;
    // 움직임 가시화 PS 둘(51.6.8절 PP3d·PP3e)이다.
    VisualizeMotionShaders visualizeMotion;
    // TAA MainUpsampling(RS6d1)과 Main(RS6d2 — PostSettings::temporalUpsampling 거짓)이다.
    TemporalUpscalerShaders temporal;
    TemporalUpscalerShaders temporalMain;
    // 광선 축 TAA(40.5h절 LS1c — velocity·노출 slot은 쓰지 않는다)다.
    TemporalUpscalerShaders temporalLightShaft;
    uint32 histogramSceneColorSlot = 0;
    uint32 eyeHistogramSlot = 0;
    uint32 eyePreviousSlot = 0;
    uint32 tonemapSceneColorSlot = 0;
    uint32 tonemapExposureSlot = 0;
    uint32 tonemapLutSlot = 0;
    uint32 tonemapBloomSlot = 0;
    uint32 tonemapBloomApplySlot = 0;
    uint32 bloomInputSlot = 0;
    uint32 bloomExposureSlot = 0;
    uint32 bloomFilterSlot = 0;
    uint32 bloomAdditiveSlot = 0;
    uint32 fxaaInputSlot = 0;
    uint32 upscaleInputSlot = 0;
    // TAA 뒤 AfterMotionBlur 합성 CS(28.4.2절 RS5c3)와 읽기 slot이다.
    SlottedComputePipeline translucencyCompose;
    uint32 translucencyComposeSceneSlot = 0;
    uint32 translucencyComposeColorSlot = 0;
    bool ready = false;
};

// TAA 입력이다(29.9절 RS6d1 — settings.antiAliasing이 TemporalAA일 때만 읽는다). depth·velocity는
// sceneColor와 같은 텍스처 크기·view 사각형이다.
struct PostTemporalInputs {
    GraphTexture depth{};
    // null이면 전부 정적(historyReset 프레임 — velocity pass가 없다)이다.
    GraphTexture velocity{};
    // 장면 스텐실 읽기 view다(UpscaleInputs::stencil — 없으면 null).
    GraphTextureView stencil{};
    // 그 view의 마지막 노출 텍스처(cut에도 남는다 — null이면 lookup 1)다.
    GraphTexture exposure{};
    // 직전 TAA 출력(원점 사각형)과 그 크기·preExposure다. null이면 reset과 같다.
    GraphTexture history{};
    IntVec2 historySize;
    float historyPreExposure = 1.0f;
    // 현재 → 이전 jitter 없는 clip 행렬(RenderViewResult::clipToPrevClip)과 jitter(render 픽셀)다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    Vec2 jitter;
    // 카메라 이동을 뺀 clipToPrevClip, view → clip 투영, 카메라 위치와 카메라 기준 세계 ↔ clip
    // 행렬(UpscaleInputs 같은 이름 칸 — 엔진 super resolution만 읽는다)이다.
    Mat4d rotationalClipToPrevClip = Mat4d::Identity();
    Mat4d viewToClip = Mat4d::Identity();
    // Deferred view의 GBuffer B다(가는 물체 판정이 shading model을 읽는다). Forward+는 null이다.
    GraphTexture gbufferB{};
    Vec3d cameraLocation;
    Mat4d translatedWorldToClip = Mat4d::Identity();
    Mat4d clipToTranslatedWorld = Mat4d::Identity();
    // 이력을 버리는가(RenderViewResult::historyReset)다.
    bool reset = true;
};

// 사슬 안 motion blur의 입력이다(51.6.7절 PP3c). 포인터는 사슬을 넣는 동안만 유효하면 된다.
struct PostMotionBlurInputs {
    // OpenMotionBlur가 연 셰이더와 그 셰이더 집합이다.
    const MotionBlurShaders* shaders = nullptr;
    ShaderSet* shaderSet = nullptr;
    // 품질·길이와 투영을 읽는다.
    const RenderView* view = nullptr;
    // 1표본 device Z·velocity다. 사각형은 PostChainInputs::viewRectMin·renderSize다.
    GraphTexture depth{};
    GraphTexture velocity{};
    // RenderViewResult::clipToPrevClip과 motionBlurTime.timeScale이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    float timeScale = 1.0f;
};

// view 하나의 사슬 입력이다(그래프 자원은 같은 그래프의 것).
class TemporalUpscalerAdapter;

// 움직임 가시화 입력(51.6.8절 PP3d·PP3e)이다.
struct PostMotionVisualizationInputs {
    // MotionBlurVisualized인 view만(아니면 null)이다. 켜면 FXAA를 하지 않고, gamma만 사슬은 그리지
    // 않는다.
    const MotionBlurVisualization* motionBlur = nullptr;
    // RenderView::visualizeReprojection이다. gamma만 사슬도 그린다(UE는 후처리 분기 밖이다).
    bool reprojection = false;
    // sceneColor와 같은 view 사각형의 1표본 device Z와 velocity(없으면 null)다.
    GraphTexture depth{};
    GraphTexture velocity{};
    Mat4d clipToPrevClip = Mat4d::Identity();
    bool orthographic = false;
    // 이전 프레임의 PostChainOutputs::reprojectionColor와 그 크기다. null이면 지금 색을 쓴다.
    GraphTexture previousColor{};
    IntVec2 previousColorSize;
};

// Polyte 시각화 입력(Docs/Design/Polyte 6.5절)이다.
struct PostPolyteVisualizationInputs {
    // 연 것이어야 한다. frame의 그래프는 사슬의 그래프다.
    const PolyteVisualizeGpu* pass = nullptr;
    const SceneGpuFrame* frame = nullptr;
    // color와 target·targetSize·targetFormat은 사슬이 채운다.
    PolyteVisualizeInputs source;
};

// 가상 그림자 시각화 입력(Docs/Design/VirtualShadows 13.6절)이다.
struct PostVirtualShadowVisualizationInputs {
    // 연 것이어야 한다.
    const VirtualShadowVisualizeShaders* shaders = nullptr;
    ShaderSet* shaderSet = nullptr;
    // targetSize는 사슬이 채운다.
    VirtualShadowVisualizeInputs source;
    // 글자로 쓰는 통계다.
    VirtualShadowPageStats pages;
    VirtualShadowLightStats lights;
};

// 표면 저장 시각화 입력(Docs/Design/LayeredSurface 13장)이다.
struct PostLayeredVisualizationInputs {
    // 연 것이어야 한다. frame의 그래프는 사슬의 그래프다.
    const LayeredVisualizeGpu* pass = nullptr;
    const SceneGpuFrame* frame = nullptr;
    // color와 target·targetSize·targetFormat·font는 사슬이 채운다.
    LayeredVisualizeInputs source;
};

struct PostChainInputs {
    GraphTexture sceneColor;
    // SceneColor 텍스처 폭·높이(bloom 축소의 UV)다.
    IntVec2 sceneColorExtent;
    // SceneColor의 view 사각형(픽셀)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    const PostSettings* settings = nullptr;
    float preExposure = 1.0f;
    // 프레임 간격(초 — UE DeltaWorldTime)이다.
    float deltaTime = 0.0f;
    // 바로 목표로 갈지(view cut·history reset)다. previousExposure가 null이어도 바로 목표다.
    bool forceTarget = true;
    // 직전 프레임 노출 텍스처(PostExposureFormat 1×1)다. null이면 이력 없음이다.
    GraphTexture previousExposure{};
    // 노출 readback 판을 만드는가다(51.4.1절 PP1a — RenderView::exposureReadback).
    bool exposureReadback = false;
    // 노출 미터링 mask(51.4.2절 PP1b3 — settings->autoExposureMeterMask를 호출자가 import한 것, mip
    // 0 x 채널)다. null이면 mask가 없다(가중 1).
    GraphTexture meterMask{};
    // view 이력의 직전 평균 장면 휘도(51.4.3절 PP1c1 — PP1a ViewExposureFeedback
    // lastAverageSceneLuminance, readback이 없으면 0)다. 0 이하면 지역 노출 대비 커브를 쓰지
    // 않는다.
    float lastAverageSceneLuminance = 0.0f;
    // bilateral 지역 노출을 bloom setup에도 곱하는가다(51.4.3절 PP1c2 — PostChainSettings, CVar
    // render.bloom.apply_local_exposure로 채운다, UE 기본 참). 참이고 grid가 있으면 threshold가
    // 없어도 setup pass를 건다.
    bool applyLocalExposureToBloom = true;
    // 처리 해상도와 축소 품질(51.4.6절 PP1f3 — PostChainSettings, CVar render.post_processing.
    // quarter_resolution_downsample·downsample_quality·downsample_chain_quality로 채운다, UE
    // r.PostProcessing.*)이다. histogram·지역 노출 grid·장면 사슬·bloom 사슬의 입력이 처리 해상도
    // 장면 색이고, half·quarter·eighth 축소는 downsampleQuality, 사슬 단 1부터는
    // downsampleChainQuality 갈래(Bilinear 또는 High)다.
    PostProcessingResolution processingResolution = PostProcessingResolution::Half;
    BloomDownsampleMode downsampleQuality = BloomDownsampleMode::Bilinear;
    BloomDownsampleMode downsampleChainQuality = BloomDownsampleMode::High;
    // exposure fusion 목표 휘도와 피라미드 단 수(51.4.4절 PP1d — PostChainSettings, CVar
    // render.local_exposure.fusion_target_luminance·fusion_levels로 채운다)다. 단 수는 사슬이
    // [1, 단 상한]으로 자른다(UE).
    float exposureFusionTargetLuminance = DefaultExposureFusionTargetLuminance;
    int32 exposureFusionLevels = DefaultExposureFusionLevels;
    // 지역 노출 가시화(51.4.5절 PP1e2 — RenderView::visualizeLocalExposure, UE show flag
    // VisualizeLocalExposure)와 방식(렌더러가 CVar render.local_exposure.visualization_mode 값을
    // 그대로 넣는다 — 사슬이 [0, 9]로 자른다)이다. 켜지면 지역 노출을 설정과 상관없이 켠다. gamma만
    // 사슬은 가시화하지 않는다.
    bool visualizeLocalExposure = false;
    int32 localExposureVisualizationMode = 0;
    // HDR 가시화(51.4.5절 PP1e3 — RenderView::visualizeHdr, UE show flag VisualizeHDR)와 debug
    // type(CVar render.eye_adaptation.visualize_debug_type 값 그대로 — 0·1·2 밖은 검정), 휘도
    // 배율(render.eye_adaptation.visualize_luminance_scale), illuminance 계(PP1e4 — Deferred
    // view)다. 켜지면 노출 방식과 상관없이 histogram을 만든다(UE bHistogramEnabled). gamma만 사슬도
    // 가시화한다(UE 최소 후처리도 VisualizeHDR을 끄지 않는다).
    bool visualizeHdr = false;
    int32 eyeAdaptationVisualizeDebugType = 0;
    float visualizeLuminanceScale = 1.0f;
    bool illuminanceMeter = false;
    // DOF 가시화(51.5.11절 PP2f — DepthOfFieldVisualized인 view만, 아니면 null)와 장면 깊이다.
    // 깊이는 sceneColor와 같은 view 사각형의 1표본 device Z다. 켜면 FXAA를 하지 않는다. gamma만
    // 사슬은 가시화하지 않는다.
    const DepthOfFieldVisualization* depthOfFieldVisualization = nullptr;
    GraphTexture sceneDepth{};
    // 색 보정 가시화(51.8.7절 PP5b — ColorGradingVisualized)다. gamma만 사슬은 가시화하지 않는다.
    bool visualizeColorGrading = false;
    // view 노출 선택(51.4.6절 PP1f1 — RenderView::eyeAdaptation)이다. 노출 파라미터는
    // ComputeEyeAdaptationParameters(settings, eyeAdaptation)다.
    EyeAdaptationOptions eyeAdaptation;
    // illuminance 노출 텍스처(51.4.6절 PP1f4 — Renderer/ExposureIlluminanceGpu.h, extent는
    // ExposureIlluminanceExtent(sceneColorExtent), 사각형은 ExposureIlluminanceViewRect)다.
    // eyeAdaptation.illuminance가 켜진 histogram 노출 view의 histogram이 이것을 센다. null이면 전체
    // 해상도 장면 색(TAA 앞)을 센다(UE UsePrecalculatedIlluminance 0).
    GraphTexture exposureIlluminance{};
    // 출력: 스왑체인이 null이 아니면 그 스왑체인, 아니면 outputTexture(형식
    // DisplayOutputFormat(color->output), 렌더 타깃)다. 출력 사각형 왼쪽 위는 outputRectMin, 크기는
    // outputSize((0, 0)이면 renderSize — 다르면 spatial upscale, 29.8절)다.
    graphics::SwapChainHandle swapChain{};
    GraphTexture outputTexture{};
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    // 양자화 dither grain의 프레임 번호(ViewDesc::frameIndex)다.
    uint32 frameIndex = 0;
    // 출력 대상을 먼저 clear 색으로 지울지(처음 쓰는 view)다. 아니면 Load다.
    bool clearOutput = true;
    // tone map을 gamma만 하는가(Renderer 42.5a절 RN6a — UE bGammaOnly: pow(색 / 노출 전 배율,
    // 1/2.2), LUT·vignette·bloom·grain·dither·sharpen 없음)다.
    bool gammaOnly = false;
    // 출력 알파를 뒤집는가(46.4절 HO1 — RenderView::alphaInvert)다. settings->propagateAlpha가
    // 켜졌을 때만 마지막 단(PostChainLastStage)이 a = 1 − a를 쓴다.
    bool alphaInvert = false;
    graphics::ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    PostTemporalInputs temporal;
    // TemporalAA 자리의 외부 어댑터다(50.5절 UP1 — null이면 내장 TAA). 어댑터면 history·
    // historySize·historyPreExposure·clipToPrevClip은 읽지 않고 그 AddPasses 출력(출력 크기 HDR
    // 장면 색, 원점 사각형)이 뒤 사슬의 장면 색과 outputs.temporalHistory다. scene은 그 history
    // 키다.
    TemporalUpscalerAdapter* temporalAdapter = nullptr;
    RenderSceneId scene{};
    // 화면의 번호다. 시간 누적 어댑터가 (장면, view)마다 이력을 따로 둔다.
    ViewId view{};
    // 외부 어댑터 입력이다(50.6절 UP2c·UP2d — UpscaleInputs 같은 이름 칸): 엔진 셰이더 집합, 원근
    // near(cm), 수평·수직 tan(화각 / 2), RCAS 세기, 반투명 앞 장면 색(sceneColor와 같은 extent·view
    // 사각형 — 없으면 null).
    ShaderSet* engineShaders = nullptr;
    float nearPlane = 0.0f;
    Vec2 tanHalfFov;
    float upscalerSharpness = 0.0f;
    DlssModel dlssModel = DlssModel::Auto;
    GraphTexture preTranslucencyColor{};
    // 업스케일러가 합성할 DOF 뒤 별도 반투명(54.3절 TS3 — UpscaleInputs와 같은 뜻)이다.
    // temporalAdapter가 있는 view만 준다.
    GraphTexture separateTranslucency{};
    // 업스케일러가 하는 렌즈 왜곡(54.8절 TS5c — UpscaleInputs와 같은 뜻)이다. lut가 null이 아니면
    // temporalAdapter가 있어야 하고 TAA 자리 뒤의 장면 색은 왜곡한 화면이다. 사슬이 motion blur의
    // velocity와 AfterMotionBlur 분리 색을 거기에 맞춘다. 톤 매핑 뒤 단 가운데 깊이·velocity를 읽는
    // 가시화와는 함께 쓰지 않는다(DistortsLensInUpscaler).
    LensDistortionPlan lensDistortion;
    GraphTexture lensDistortionLut{};
    const LensDistortionShaders* lensDistortionShaders = nullptr;
    // 업스케일러가 화면 대신 가시화(54.9절 TS5d)를 그리는가다. temporalAdapter가 엔진 super
    // resolution인 view만 준다. bloom과 lens flare를 하지 않고, Overview면 톤 매핑 뒤에 칸 이름을
    // 쓴다. motion blur는 부르는 쪽이 주지 않는다.
    bool visualizeSuperResolution = false;
    // AfterMotionBlur 분리 색(28.4.2절 RS5c3 — sceneColor와 같은 extent·view 사각형, 1표본)이다.
    // null이면 없음이다. TAA나 motion blur가 있는 view만 받는다(그 뒤 새 텍스처에 합성 — history는
    // 그대로). 둘 다 없는 view에 주면 InvalidArgument다(렌더러가 AfterDOF 합성 뒤에 합성한다).
    // MainUpsampling·원점 아닌 view 사각형의 UV 변환은 아직 GPU 시험이 없다(28.4.2절 RS-T26).
    GraphTexture afterMotionBlurTranslucency{};
    // TAA 뒤 motion blur다(51.6.7절 PP3c). null이면 하지 않는다.
    const PostMotionBlurInputs* motionBlur = nullptr;
    // 움직임 가시화(51.6.8절 PP3d·PP3e)다. null이면 둘 다 하지 않는다.
    const PostMotionVisualizationInputs* motionVisualization = nullptr;
    // Polyte 시각화다. null이면 하지 않는다. gamma만 사슬도 그리지 않는다.
    const PostPolyteVisualizationInputs* polyteVisualization = nullptr;
    // 가상 그림자 시각화다. null이면 하지 않는다. gamma만 사슬도 그리지 않는다.
    const PostVirtualShadowVisualizationInputs* virtualShadowVisualization = nullptr;
    // 표면 저장 시각화다. null이면 하지 않는다. gamma만 사슬도 그리지 않는다.
    const PostLayeredVisualizationInputs* layeredVisualization = nullptr;
    // 가시화가 끝난 화면에 얹는 글자다(렌더 통계 — Docs/Design/VirtualTexture 9.1.5절). null이거나
    // 줄이 없으면 하지 않는다. gamma만 사슬도 그린다.
    const PostCanvasText* overlayText = nullptr;
    // 렌즈·필름 텍스처와 셰이더(51.7절 PP4)다. null이면 텍스처나 셰이더가 필요한 효과(먼지 mask·
    // vignette 텍스처·film grain·lens flare)를 하지 않는다. 나머지는 settings->lens만으로 한다.
    const PostLensInputs* lens = nullptr;
    // convolution bloom(51.8.11절 PP5c)이다. settings가 Convolution인데 null이면 Standard로 그린다.
    const PostConvolutionBloomInputs* convolutionBloom = nullptr;
    // SMAA 넓이 테이블(AddSmaaAreaTexture가 만든 것 — 53.8절 FU8)이다. SMAA인데 null이면 사슬이
    // 새로 만든다.
    GraphTexture smaaArea{};
    // 톤 매핑 LUT 입력(51.8절 PP5a)이다. null이면 기본 view 설정이고 LUT 텍스처가 없다.
    const PostColorInputs* color = nullptr;
    // 후처리 머티리얼(51.9.6절 PP6c)이다. null이면 없다. 사슬이 부르는 자리는 SSR 입력(TAA 뒤),
    // bloom 앞, tone map 대신, tone map 뒤 넷이다. gamma만 사슬은 부르지 않는다. tone map 자리의
    // 머티리얼이 있으면 크기가 같아도 마지막 단은 upscale이다.
    PostMaterialSource* materials = nullptr;
    // 별도 반투명과 AfterMotionBlur 합성이 장면 색 alpha를 그대로 두는가다(46.8절 HO5 — primitive
    // alpha holdout view, UE bPassthroughAlpha).
    bool passthroughTranslucencyAlpha = false;
};

// 표시 대상에 쓰는 사슬 단이다. 값 순서가 도는 순서다(29.8절 — UE PostProcessing.cpp:1687·1697·
// 2055·2069·2111).
enum class PostChainStage : uint8 {
    Tonemap,
    Fxaa,
    Smaa,
    VisualizePolyte,
    VisualizeVirtualShadow,
    VisualizeLayers,
    VisualizeSuperResolution,
    VisualizeMotionBlur,
    VisualizeDepthOfField,
    VisualizeColorGrading,
    VisualizeHdr,
    VisualizeLocalExposure,
    VisualizeReprojection,
    OverlayText,
    Upscale,
};

// tone map 뒤에 도는 단이다(tone map은 늘 돈다).
struct PostChainStages {
    bool fxaa = false;
    bool smaa = false;
    bool visualizePolyte = false;
    bool visualizeVirtualShadow = false;
    bool visualizeLayers = false;
    // 칸 이름이 있는 Overview만 단이 있다.
    bool visualizeSuperResolution = false;
    bool visualizeMotionBlur = false;
    bool visualizeDepthOfField = false;
    bool visualizeColorGrading = false;
    bool visualizeHdr = false;
    bool visualizeLocalExposure = false;
    bool visualizeReprojection = false;
    // 가시화가 아닌 글자(통계)다.
    bool overlayText = false;
    bool upscale = false;
};

// 사슬의 마지막 단(표시 대상에 쓰는 pass)이다. 알파 반전(46.4절 HO1)은 이 단 하나만 한다(UE는
// upscale이 늘 마지막이고 AlphaInvert pass가 가시화 뒤에 돈다).
//   PostChainLastStage({}) == PostChainStage::Tonemap
//   PostChainLastStage({.fxaa = true, .visualizeHdr = true}) == PostChainStage::VisualizeHdr
constexpr PostChainStage PostChainLastStage(const PostChainStages& stages) noexcept {
    return stages.upscale                    ? PostChainStage::Upscale
           : stages.overlayText              ? PostChainStage::OverlayText
           : stages.visualizeReprojection    ? PostChainStage::VisualizeReprojection
           : stages.visualizeLocalExposure   ? PostChainStage::VisualizeLocalExposure
           : stages.visualizeHdr             ? PostChainStage::VisualizeHdr
           : stages.visualizeColorGrading    ? PostChainStage::VisualizeColorGrading
           : stages.visualizeDepthOfField    ? PostChainStage::VisualizeDepthOfField
           : stages.visualizeMotionBlur      ? PostChainStage::VisualizeMotionBlur
           : stages.visualizeSuperResolution ? PostChainStage::VisualizeSuperResolution
           : stages.visualizeLayers          ? PostChainStage::VisualizeLayers
           : stages.visualizeVirtualShadow   ? PostChainStage::VisualizeVirtualShadow
           : stages.visualizePolyte          ? PostChainStage::VisualizePolyte
           : stages.smaa                     ? PostChainStage::Smaa
           : stages.fxaa                     ? PostChainStage::Fxaa
                                             : PostChainStage::Tonemap;
}

// 사슬이 만든 중간 결과다(시험·진단 readback, 노출은 다음 프레임 이력으로 export한다).
struct PostChainOutputs {
    // histogram 행 텍스처다(수동·Basic 노출이면 비어 있는 64×1 — HDR 가시화가 켜면 수동·Basic도
    // 채운다, 51.4.5절 PP1e3).
    GraphTexture histogram;
    uint32 histogramRows = 0;
    // histogram이 센 휘도(51.4.6절 PP1f4 — R32Float, histogram 입력 사각형 크기, 진단 출력을 켠
    // view만 — 아니면 null)다. 짝수가 아닌 끝 행·열은 0이다.
    GraphTexture histogramDebug;
    // half-res 장면 색(PostBloomFormat, PostHalfResolutionSize, 원점 사각형 — 51.4.2절 PP1b1)이다.
    // histogram도 bloom도 없으면 null이다.
    GraphTexture halfResSceneColor;
    IntVec2 halfResSize;
    // quarter·eighth 장면 색(51.4.6절 PP1f3 — 처리 해상도가 그 해상도 이하일 때만, 아니면 null)과
    // 처리 해상도 장면 색·크기(histogram·grid·사슬 단 0의 입력)다.
    GraphTexture quarterResSceneColor;
    GraphTexture eighthResSceneColor;
    GraphTexture processingSceneColor;
    IntVec2 processingSize;
    // 장면 축소 사슬(단 0 = processingSceneColor, 단 i 크기 = PostSceneChainSizes(처리 해상도
    // 지수)의 i번)이다.
    // 소비자(threshold 없는 bloom·Basic 노출·blurred 휘도)가 없으면 null이다.
    GraphTexture sceneChain[PostSceneChainStageCount];
    // bloom setup 출력(처리 해상도 크기 — threshold나 지역 노출 적용이 있을 때만, 아니면 null)이다.
    GraphTexture bloomSetup;
    GraphTexture exposure;
    // 평균 지역 노출(PostExposureFormat 1×1, x — 51.4.3절 PP1c1, UE EyeAdaptationBuffer[1])이다.
    // 지역 노출이 꺼져 있으면 1이다.
    GraphTexture averageLocalExposure;
    // 지역 노출 bilateral grid(LocalExposureGridFormat 3D — 타일 x, 타일 y, 32: (Σ log 휘도, Σ
    // 가중))와 타일 수다. 지역 노출이 꺼져 있거나 Fusion이면 null이다.
    GraphTexture localExposureGrid;
    IntVec2 localExposureGridTiles;
    // blurred log 휘도(PostBloomFormat x, 장면 사슬 단 4 크기 — blend > 0일 때만, 아니면 null)와 그
    // 크기다.
    GraphTexture blurredLogLuminance;
    IntVec2 blurredLogLuminanceSize;
    // exposure fusion(51.4.4절 PP1d — UE FExposureFusionData): setup 노출 셋·정규화 가중(단 0,
    // PostBloomFormat rgb, renderSize 원점 사각형), 결과(단 0 x)와 단 수다. Fusion이 아니면
    // null·0이다.
    GraphTexture exposureFusionExposures;
    GraphTexture exposureFusionWeights;
    GraphTexture exposureFusion;
    uint32 exposureFusionLevels = 0;
    // 노출 readback 판(PostExposureReadbackFormat ExposureReadbackWidth × 1 —
    // inputs.exposureReadback이 거짓이면 null)이다. 호출자가 export해 다음 프레임에 장치
    // readback으로 요청한다.
    GraphTexture exposureReadback;
    GraphTexture lut;
    // ACES 출력 변환 LUT(51.8.4절 PP5a)다. filmic이면 null이다.
    GraphTexture acesLut;
    // bloom 결과(1단 크기 — 세기 0이면 null)와 그 크기다(29.7절). lens flare를 그렸으면 bloom에
    // lens flare를 더한 것이다(51.7.4절 PP4b — bloom이 없어도 있다).
    GraphTexture bloom;
    IntVec2 bloomSize;
    // convolution bloom의 배율 텍스처(ConvolutionBloomResult::apply)와 이 프레임에 쓴 커널이다. 그
    // 방식이 아니면 null이다. 호출자가 커널을 export해 다음 프레임에 prepared로 줄 수 있다.
    GraphTexture bloomApply;
    BloomKernelTextures bloomKernel;
    // lens flare가 bloom을 받기 전의 bloom과 보케를 그린 그림이다. lens flare가 없으면 null이다.
    GraphTexture bloomBeforeLensFlare;
    GraphTexture lensFlareBlur;
    // tone map(또는 그것을 대신한 머티리얼)·FXAA·지역 노출 가시화의 LDR 중간(render 크기
    // PostLdrFormat, 원점 사각형 — 29.8절, 51.4.5절 PP1e2)이다. 그 단이 마지막 pass면(표시 대상에
    // 직접 쓰면) 또는 그 단이 없으면 null이다.
    GraphTexture tonemapLdr;
    GraphTexture fxaaLdr;
    // SMAA(53.8절 FU8)의 중간 둘(render 크기)과, 뒤에 다른 단이 있을 때 섞은 결과다. SMAA가 아니면
    // null이다.
    SmaaResult smaa;
    GraphTexture smaaLdr;
    GraphTexture visualizeLdr;
    // 지역 노출 가시화 Overview(방식 0 — 51.4.5절 PP1e2): 칸 텍스처(PostLdrFormat
    // LocalExposureOverviewTileTextureSize, 원점 사각형 — LocalExposureOverviewTiles 순서)와 칸을
    // 섞은 중간(render 크기, 이름 글자 전)이다. Overview가 아니면 null·0이다.
    GraphTexture visualizeTiles[LocalExposureOverviewMaxTiles];
    uint32 visualizeTileCount = 0;
    GraphTexture visualizeOverview;
    // HDR 가시화(51.4.5절 PP1e3): 축소 histogram(PostHistogramFormat 64 × 1), PS 출력 LDR
    // 중간(render 크기, 글자 줄 전), 단 출력 LDR 중간(뒤에 지역 노출 가시화·upscale이 있을 때 —
    // 아니면 null)이다. HDR 가시화가 꺼져 있으면 null이다.
    GraphTexture visualizeHdrHistogram;
    GraphTexture visualizeHdrPixels;
    GraphTexture visualizeHdrLdr;
    // DOF 가시화(51.5.11절 PP2f): PS 출력 LDR 중간(글자 줄 전)과 단 출력 LDR 중간(뒤에 다른 단이
    // 있을 때 — 아니면 null)이다. 꺼져 있으면 null이다.
    GraphTexture visualizeDepthOfFieldPixels;
    GraphTexture visualizeDepthOfFieldLdr;
    // 색 보정 가시화(51.8.7절 PP5b)의 글자 앞 색과, 뒤 단이 있을 때 글자까지 얹은 LDR 중간이다.
    GraphTexture visualizeColorGradingPixels;
    GraphTexture visualizeColorGradingLdr;
    // motion blur 가시화·재투영 가시화(51.6.8절 PP3d·PP3e)도 같은 두 중간이다.
    GraphTexture visualizeMotionBlurPixels;
    GraphTexture visualizeMotionBlurLdr;
    // Polyte 시각화도 같은 두 중간이다.
    GraphTexture visualizePolytePixels;
    GraphTexture visualizePolyteLdr;
    // 가상 그림자 시각화도 같은 두 중간이다.
    GraphTexture visualizeVirtualShadowPixels;
    GraphTexture visualizeVirtualShadowLdr;
    // 표면 저장 시각화도 같은 두 중간이다.
    GraphTexture visualizeLayersPixels;
    GraphTexture visualizeLayersLdr;
    GraphTexture visualizeSuperResolutionPixels;
    GraphTexture visualizeSuperResolutionLdr;
    GraphTexture visualizeReprojectionPixels;
    GraphTexture visualizeReprojectionLdr;
    // 글자(overlayText)를 얹은 LDR 중간이다. 뒤에 upscale이 있을 때만 있다.
    GraphTexture overlayTextLdr;
    // 재투영 가시화가 읽은 지금 프레임 LDR(PostLdrFormat, reprojectionColorSize 원점 사각형)이다.
    // 호출자가 다음 프레임 previousColor로 export한다. 꺼져 있으면 null이다.
    GraphTexture reprojectionColor;
    IntVec2 reprojectionColorSize;
    // TAA 출력(새 history — TemporalAAHistoryFormat, 원점 사각형)과 그 크기(MainUpsampling은 출력
    // 크기, Main은 render 크기)다. TAA가 아니면 null이다. 호출자가 다음 프레임 history로
    // export한다.
    GraphTexture temporalHistory;
    IntVec2 temporalHistorySize;
    // motion blur 결과(MotionBlurFormat, 원점 사각형 — TAA 출력 크기, TAA가 없으면 render 크기)다.
    // 하지 않았으면 null이다.
    GraphTexture motionBlurred;
    // TAA·motion blur 뒤 AfterMotionBlur 합성 결과(그 앞 장면 색과 같은 크기 — 28.4.2절 RS5c3)다.
    // 합성이 없으면 null이다.
    GraphTexture translucencyComposed;
    // SSR 입력 자리의 머티리얼이 만든 색과 그 사각형이다(51.9.6절 PP6c). 없으면 null이다. 호출자가
    // 다음 프레임 SSR이 추적하는 색으로 export한다.
    GraphTexture screenSpaceReflectionInput;
    PostMaterialRect screenSpaceReflectionInputRect;
};

// 엔진 집합에서 사슬 셰이더를 열고 compute 파이프라인을 만든다. 실패: 타입이 없음(엔진 셰이더
// 쿠킹이 오래됨) NotFound, 파이프라인 오류 — 모두 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenPostChain(Allocator& allocator, ShaderSet& shaders,
                                              PipelineCache& cache, PostChainShaders& out) noexcept;

// 사슬이 tone map부터 글자까지 그리는 화면의 크기다. 시간 방식이 출력 크기로 키우면 outputSize이고,
// 아니면 renderSize다. overlayText의 자리를 잡을 때 쓴다.
// settings·renderSize·outputSize·temporalAdapter를 채운 뒤 부른다.
ROCKS_RENDERER_API IntVec2 PostChainScreenSize(const PostChainInputs& inputs) noexcept;

// view 하나의 사슬을 넣는다. 실패: 열리지 않음 NotReady, settings null·빈 크기·SceneColor 크기
// 없음·출력 없음·render ÷ 출력 비가 [0.01, 4] 밖·모르는 AA 방식·TAA 입력 오류 InvalidArgument(Log
// Error), 그래프 오류.
ROCKS_RENDERER_API Result<PostChainOutputs>
AddPostChainPasses(RenderGraph& graph, PipelineCache& cache, const PostChainShaders& opened,
                   const PostChainInputs& inputs) noexcept;

// mini font 텍스처(R8Unorm MiniFontTextureWidth × 8 — Renderer/MiniFont.h 코드 표)를 그래프에
// 올린다 (51.4.5절 PP1e1 — 그리는 프레임만, 6 KB). 부를 때마다 올리므로 한 그래프에서 한 번 만들어
// 그 그래프의 canvas pass들이 같이 쓴다. 실패: 그래프 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddMiniFontTexture(RenderGraph& graph) noexcept;

// canvas 글자 pass 입력이다(51.4.5절 PP1e1). 입력은 원점 사각형(부호화 값)이다. displayOutput이면
// 출력에 선형으로 되돌려 쓴다. 출력 형식은 output의 표시 대상 또는 중간 형식이다.
// swapChain이 null이 아니면 output 대신 그 스왑체인에 쓴다(51.4.5절 PP1e2 — 사슬 표시 대상).
struct PostCanvasPassInputs {
    GraphTexture input{};
    IntVec2 size;
    GraphTexture output{};
    graphics::SwapChainHandle swapChain{};
    IntVec2 outputMin;
    bool displayOutput = false;
    ViewDisplayOutput displaySettings;
    // 출력 load다: 출력 사각형을 다 덮으면 DontCare(기본), 여백을 지우려면 Clear, 앞 pass가 그린
    // 출력에 이어 그리면 Load(그래프의 생산 전 읽기 검사를 받는다).
    GraphLoadAction load = GraphLoadAction::DontCare;
    graphics::ClearColor clear{};
    // 알파 전파(출력 a = 입력 a, 아니면 1)·반전(1 − a — 46.4절 HO1)이다.
    bool alphaPropagate = false;
    bool alphaInvert = false;
    // mini font(AddMiniFontTexture)다.
    GraphTexture miniFont{};
};

// 입력 LDR을 출력 사각형에 복사하면서 canvas 글자를 그린다(UE AddDrawCanvasPass +
// DrawShadowedString — mini font). 줄이 없으면 복사만 한다. 실패: 열리지 않음 NotReady, 빈
// 입력·출력·크기 InvalidArgument, 그래프 오류.
ROCKS_RENDERER_API Result<void> AddPostCanvasTextPass(RenderGraph& graph, PipelineCache& cache,
                                                      const PostChainShaders& opened,
                                                      const PostCanvasPassInputs& inputs,
                                                      const PostCanvasText& canvas) noexcept;

} // namespace rocks::render
