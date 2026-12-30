#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/PostSettings.h>
#include <RendererShaders/RendererShaderParameters.h>

// screen-space 반사(SSR)다(Docs/Design/Renderer 34.2절 RS10b — UE ScreenSpaceRayTracing.cpp
// RenderScreenSpaceReflections, SSRT/SSRTReflections.usf·SSRTRayCast.ush). Deferred view만 그린다.
// 품질 고르기·셰이더 상수·CPU 참조(같은 HZB 추적 — self-test 대조)를 둔다.
//
// 사용 예:
//   const auto quality = render::SelectScreenSpaceReflectionQuality(post, desc.ssrQuality);
//   if (quality != render::ScreenSpaceReflectionQuality::Off) {
//       auto parameters = render::ComputeScreenSpaceReflectionSetup(...);
//       ScreenSpaceReflectionConstants constants = render::ToShader(parameters);
//   }
namespace rocks::render {

// UE r.SSR.Quality 기본(3)과 상한(4)이다.
inline constexpr uint32 DefaultScreenSpaceReflectionQuality = 3;
inline constexpr uint32 MaxScreenSpaceReflectionQuality = 4;
// 반사 결과 형식(UE PF_FloatRGBA — 지움 0)이다.
inline constexpr graphics::PixelFormat ScreenSpaceReflectionFormat =
    graphics::PixelFormat::RGBA16Float;
// HZB 추적 시작 mip(UE RayCast StartMipLevel)·기울기 허용 배율(UE SlopeCompareToleranceScale)·
// 묶음 표본 수(UE SSRT_SAMPLE_BATCH_SIZE)다.
inline constexpr float ScreenSpaceReflectionStartMip = 1.0f;
inline constexpr float ScreenSpaceReflectionSlopeTolerance = 4.0f;
inline constexpr uint32 ScreenSpaceReflectionBatchSize = 4;
// ray 끝 깊이 배율(UE −0.95 × SceneDepth / dir.z)이다.
inline constexpr float ScreenSpaceReflectionEndDepthScale = 0.95f;
// 여러 ray 품질의 거울 문턱 roughness와 step 상한(UE Roughness < 0.1, min(steps × rays, 24))이다.
inline constexpr float ScreenSpaceReflectionMirrorRoughness = 0.1f;
inline constexpr uint32 ScreenSpaceReflectionMaxMirrorSteps = 24;
// ray 시작 노이즈가 되풀이하는 프레임 수다. UE는 8이다. 8이면 픽셀마다 맞는 횟수가 굳어 시간 필터가
// 지우지 못하는 그물무늬가 남는다(34.2절). 셰이더의 SsrNoiseCycle과 같은 값이다.
inline constexpr uint32 ScreenSpaceReflectionNoiseCycle = 32;
// roughness fade의 품질 배율(UE RoughnessMaskScale — High 미만은 × 2)이다.
inline constexpr float ScreenSpaceReflectionLowQualityFadeScale = 2.0f;
// 후처리 품질 문턱(UE GetSSRQualityForView — Epic 80, High 60, Medium 40)이다.
inline constexpr float ScreenSpaceReflectionEpicThreshold = 80.0f;
inline constexpr float ScreenSpaceReflectionHighThreshold = 60.0f;
inline constexpr float ScreenSpaceReflectionMediumThreshold = 40.0f;
// SSR을 그리는 최소 세기(%)·MaxRoughness 범위(UE)다.
inline constexpr float ScreenSpaceReflectionMinIntensity = 1.0f;
inline constexpr float ScreenSpaceReflectionMinMaxRoughness = 0.01f;
inline constexpr float ScreenSpaceReflectionMaxMaxRoughness = 1.0f;
// 상수 control 비트다(셰이더 ScreenSpaceReflections.rsf와 같은 값).
inline constexpr uint32 ScreenSpaceReflectionFlagNoVelocity = 1u;
// SingleLayerWater 픽셀만 추적하고 나머지는 0으로 둔다(32.13.5절 RS9d3d — UE
// SINGLE_LAYER_WATER).
inline constexpr uint32 ScreenSpaceReflectionFlagWaterOnly = 2u;

// UE ESSRQuality(VisualizeSSR 0은 두지 않는다 — Off가 그 자리다)다.
enum class ScreenSpaceReflectionQuality : uint8 {
    Off = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Epic = 4
};

// 품질 하나의 추적 설정이다(UE SSRTReflections.usf:198–218 — Medium 거울은 denoiser 출력이 없을
// 때다).
struct ScreenSpaceReflectionSettings {
    uint32 steps = 0;
    uint32 rays = 0;
    bool glossy = false;
};

// view 하나의 품질이다(UE ShouldRenderScreenSpaceReflections·GetSSRQualityForView): cvarQuality가
// 0이거나 세기가 ScreenSpaceReflectionMinIntensity 미만이면 Off, 그 밖은 후처리 품질과 cvar의
// 작은 쪽 등급이다.
ROCKS_RENDERER_API ScreenSpaceReflectionQuality
SelectScreenSpaceReflectionQuality(const PostSettings& post, uint32 cvarQuality) noexcept;

ROCKS_RENDERER_API ScreenSpaceReflectionSettings
ScreenSpaceReflectionSettingsOf(ScreenSpaceReflectionQuality quality) noexcept;

// 셰이더 상수의 CPU 값이다.
struct ScreenSpaceReflectionSetup {
    ScreenSpaceReflectionQuality quality = ScreenSpaceReflectionQuality::Off;
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M — historyReset이면 항등)이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    // 이전 화면 → 이전 UV(UE PrevScreenPositionScaleBias — history viewport·크기)다.
    Vec4 prevScaleBias;
    // viewport UV → HZB UV 배율·역(UE HZBUvFactorAndInvFactor = renderSize ÷ (2 × HZB mip 0
    // 크기))다.
    Vec4 hzbUvFactorAndInverse;
    // (세기 saturate(PP × 0.01), RoughnessMaskScale, 노출 보정 현재 ÷ 이전 preExposure)다.
    float intensity = 0.0f;
    float roughnessMaskScale = 0.0f;
    float preExposureCorrection = 1.0f;
    bool velocityMissing = true;
    // 수면의 반사를 추적하는 pass인가다(32.13.5절 RS9d3d). ComputeScreenSpaceReflectionSetup은
    // 거짓으로 둔다. CPU 참조는 이 값을 읽지 않으므로, 물이 아닌 표면은 valid를 거짓으로 준다.
    bool waterOnly = false;
    // 장면 사각형이다.
    IntVec2 rectMin;
    IntVec2 rectSize;
};

// UE RenderScreenSpaceReflections 상수다. historySize·historyRect는 이전 TAA history 텍스처
// 크기와 그 안 viewport다(history가 없어 현재 장면 색을 읽으면 현재 버퍼·사각형, 보정 1).
ROCKS_RENDERER_API ScreenSpaceReflectionSetup ComputeScreenSpaceReflectionSetup(
    ScreenSpaceReflectionQuality quality, const PostSettings& post, const Mat4d& clipToPrevClip,
    IntVec2 rectMin, IntVec2 rectSize, IntVec2 hzbSize, IntVec2 historySize, IntVec2 historyRectMin,
    IntVec2 historyRectSize, float preExposureCorrection, bool velocityMissing) noexcept;

ROCKS_RENDERER_API ScreenSpaceReflectionConstants
ToShader(const ScreenSpaceReflectionSetup& parameters) noexcept;

// ---- CPU 참조(self-test·EngineTests — 셰이더와 같은 식, double) ----

// HZB mip 하나(R 값 — device Z furthest)다.
struct ScreenSpaceReflectionHzbMip {
    IntVec2 size;
    Span<const float> values;
};

// 픽셀 하나의 해독한 GBuffer 값이다(valid = shading model이 0도 Unlit도 아님).
struct ScreenSpaceReflectionSurface {
    Vec3d normal;
    double roughness = 1.0;
    bool valid = false;
};

struct ScreenSpaceReflectionReferenceInputs {
    // 장면 버퍼 크기와 device Z·표면(행 우선, bufferSize)이다.
    IntVec2 bufferSize;
    Span<const float> deviceZ;
    Span<const ScreenSpaceReflectionSurface> surfaces;
    Span<const ScreenSpaceReflectionHzbMip> hzb;
    // velocity(x, y — 이전 − 현재 viewport UV, 표지 x ≥ VelocityNotWrittenMarker — bufferSize)다.
    // 비면 velocity 없음이다.
    Span<const Vec2> velocity;
    // 추적 색(history — historySize, rgb)이다.
    IntVec2 historySize;
    Span<const Vec3d> history;
    // view 행렬(translated world)과 device Z → view 깊이 변환(UE InvDeviceZToWorldZTransform)이다.
    Mat4d translatedWorldToView;
    Mat4d translatedWorldToClip;
    Mat4d viewToClip;
    Mat4d clipToTranslatedWorld;
    Vec4 invDeviceZToWorldZ;
    // 프레임 번호 % ScreenSpaceReflectionNoiseCycle이다.
    uint32 noiseFrame = 0;
};

// 픽셀마다 SSR(rgba)과 결정이 경계에 걸린 픽셀 표지(맞음 판정 여유·texel 경계가 문턱 안 — GPU
// float와 갈릴 수 있다)를 쓴다. out·ambiguous는 bufferSize 크기다. 장면 사각형 밖은 0이다.
// 오류: 크기가 맞지 않으면 false.
ROCKS_RENDERER_API bool
ComputeScreenSpaceReflectionReference(const ScreenSpaceReflectionSetup& parameters,
                                      const ScreenSpaceReflectionReferenceInputs& inputs,
                                      Span<Vec4> out, Span<uint8> ambiguous) noexcept;

// ---- Forward+ screen-space 반사(34.2절 RS10d — UE MobileSSR forward 갈래) ----

// forward 갈래 step 수(UE MOBILE_SSR_QUALITY 0 → 8)·roughness 한계 배율(UE 0.5 × MaxRoughness)·
// MaxRoughness 상한(UE clamp(·, 0.01, 0.6))·시간 AA가 아닐 때 세기 상한(UE 0.4)이다.
inline constexpr uint32 ForwardScreenSpaceReflectionSteps = 8;
inline constexpr float ForwardScreenSpaceReflectionCutoffScale = 0.5f;
inline constexpr float ForwardScreenSpaceReflectionMaxRoughnessLimit = 0.6f;
inline constexpr float ForwardScreenSpaceReflectionNonTemporalIntensity = 0.4f;

// view 하나의 세기다(UE MobileSSR.cpp:107–138): 품질이 Off이거나 런타임 세기가 0이면 0, 그 밖은
// clamp(후처리 세기 × 0.01 × (런타임 세기 ≥ 0 ? 런타임 : 1), 0, 1)이고 시간 AA가 아니며 런타임
// 세기 < 0이면 0.4 이하다.
ROCKS_RENDERER_API float
ForwardScreenSpaceReflectionIntensityOf(ScreenSpaceReflectionQuality quality,
                                        const PostSettings& post, float runtimeIntensity,
                                        bool temporalAA) noexcept;

struct ForwardScreenSpaceReflectionSetupInputs {
    float intensity = 0.0f;
    const PostSettings* post = nullptr;
    bool temporalAA = false;
    uint64 frameIndex = 0;
    Mat4d clipToPrevClip = Mat4d::Identity();
    // HZB UV 배율의 view 크기(prepass 끔이면 이전 view 크기)와 HZB mip 0 크기다.
    IntVec2 hzbViewSize;
    IntVec2 hzbSize;
    // 추적 색(이전 history — extent·그 안 사각형·preExposure)이다.
    IntVec2 historyExtent;
    IntVec2 historyRectMin;
    IntVec2 historyRectSize;
    float historyPreExposure = 1.0f;
};

// 셰이더 상수의 CPU 값이다(ForwardScreenSpaceReflectionConstants 칸과 같다).
struct ForwardScreenSpaceReflectionSetup {
    Mat4d clipToPrevClip = Mat4d::Identity();
    Vec4 prevScaleBias;
    Vec4 prevUvMinMax;
    Vec4 hzbUvFactorAndInverse;
    float intensity = 0.0f;
    float inversePrevPreExposure = 1.0f;
    float roughnessCutoff = 0.0f;
    float fadeScale = 0.0f;
    uint32 noiseIndex = 0;
};

// UE MobileSSR.cpp:78–138 상수다. 크기가 양수가 아니거나 preExposure가 양수가 아니거나 post가
// 없으면 세기 0이다(그 view는 SSR이 없다).
ROCKS_RENDERER_API ForwardScreenSpaceReflectionSetup ComputeForwardScreenSpaceReflectionSetup(
    const ForwardScreenSpaceReflectionSetupInputs& inputs) noexcept;

ROCKS_RENDERER_API ForwardScreenSpaceReflectionConstants
ToShader(const ForwardScreenSpaceReflectionSetup& setup) noexcept;

// 픽셀 하나의 forward 셰이딩 표면이다(translated world 위치, 조명 법선, 카메라 쪽 단위 벡터, 바닥층
// roughness, valid = 설정을 읽은 lit 픽셀).
struct ForwardScreenSpaceReflectionSurface {
    Vec3d position;
    Vec3d normal;
    Vec3d cameraVector;
    double roughness = 1.0;
    bool valid = false;
};

struct ForwardScreenSpaceReflectionReferenceInputs {
    IntVec2 bufferSize;
    Span<const ForwardScreenSpaceReflectionSurface> surfaces;
    Span<const ScreenSpaceReflectionHzbMip> hzb;
    IntVec2 historySize;
    Span<const Vec3d> history;
    Mat4d translatedWorldToView;
    Mat4d translatedWorldToClip;
    Mat4d viewToClip;
};

// 픽셀마다 Forward+ SSR(rgb — 이전 preExposure를 뺀 값, a)과 경계 픽셀 표지를 쓴다(셰이더
// BasePass/ForwardScreenSpaceReflections.rsh와 같은 식). out·ambiguous는 bufferSize 크기다.
// 오류: 크기가 맞지 않으면 false.
ROCKS_RENDERER_API bool ComputeForwardScreenSpaceReflectionReference(
    const ForwardScreenSpaceReflectionSetup& setup,
    const ForwardScreenSpaceReflectionReferenceInputs& inputs, Span<Vec4> out,
    Span<uint8> ambiguous) noexcept;

} // namespace rocks::render
