#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <RendererShaders/RendererShaderParameters.h>

// SSR 시간 필터다(Docs/Design/Renderer 34.2절 RS10c — UE TemporalAA.cpp·TemporalAA.usf의
// ETAAPassConfig::ScreenSpaceReflections). 시간 AA가 아닌 Deferred view에서 SSR 결과를 그 view의
// 이전 출력(history)과 섞는다. 셰이더 상수와 CPU 참조(같은 식, float — self-test 대조)를 둔다.
//
// 사용 예:
//   if (render::ScreenSpaceReflectionTemporalRequired(view.temporalAA, desc.ssrTemporal)) {
//       auto setup = render::ComputeScreenSpaceReflectionTemporalSetup(inputs);
//       ScreenSpaceReflectionTemporalConstants constants = render::ToShader(setup);
//   }
namespace rocks::render {

// 상수 control.w 표지 bit다(셰이더 ScreenSpaceReflectionsTemporal.rsf와 같은 값): history 없음(UE
// bCameraCut — blend 1), velocity 없음, 직전 노출 lookup 있음(없으면 1).
inline constexpr uint32 ScreenSpaceReflectionTemporalFlagCut = 1u;
inline constexpr uint32 ScreenSpaceReflectionTemporalFlagNoVelocity = 2u;
inline constexpr uint32 ScreenSpaceReflectionTemporalFlagExposure = 4u;
// 새 프레임을 섞는 비율이다. UE(AA_LERP 8)는 1/8이지만, 노이즈 주기가 네
// 배(ScreenSpaceReflectionNoiseCycle)라 1/8로는 반사가 느리게 출렁인다(34.2절). 셰이더의
// SsrTemporalBlend와 같은 값이다.
inline constexpr float ScreenSpaceReflectionTemporalBlend = 1.0f / 16.0f;
// 필터 Gaussian 계수(UE exp(−2.29 d²))·HistoryBlur 배율(UE 2)·선명화 대비 배율(UE 32 × 4)·HDR
// 가중 더하는 값(UE 4)·불투명 snap 문턱(UE 0.995)이다.
inline constexpr float ScreenSpaceReflectionTemporalGaussianScale = 2.29f;
inline constexpr float ScreenSpaceReflectionTemporalHistoryBlurScale = 2.0f;
inline constexpr float ScreenSpaceReflectionTemporalLumaContrastFactor = 128.0f;
inline constexpr float ScreenSpaceReflectionTemporalHdrWeightBias = 4.0f;
inline constexpr float ScreenSpaceReflectionTemporalOpaqueAlpha = 0.995f;
// 셰이더 프레임 번호 주기(UE StateFrameIndexMod8)다.
inline constexpr uint32 ScreenSpaceReflectionTemporalFrameCycle = 8;

// UE IsSSRTemporalPassRequired다: view AA가 시간 방식이 아니거나 forced(UE r.SSR.Temporal)면 참.
// SSR을 그린 Deferred view에서만 부른다.
inline constexpr bool ScreenSpaceReflectionTemporalRequired(bool temporalAA, bool forced) noexcept {
    return !temporalAA || forced;
}

// 설정 계산의 입력이다. history는 그 view의 직전 출력이고 historyPresent가 거짓이면(첫 프레임·
// historyReset·직전 프레임에 이 pass가 없었다) cut이다.
struct ScreenSpaceReflectionTemporalSetupInputs {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M)이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    IntVec2 rectMin;
    IntVec2 rectSize;
    // 이번 프레임 jitter(픽셀 — 시간 AA가 아니면 0)와 프레임 번호다.
    Vec2 jitter;
    uint64 frameIndex = 0;
    float preExposure = 1.0f;
    bool historyPresent = false;
    IntVec2 historyExtent;
    IntVec2 historyRectMin;
    IntVec2 historyRectSize;
    float historyPreExposure = 1.0f;
    bool velocityMissing = true;
    bool exposurePresent = false;
};

// 셰이더 상수의 CPU 값이다.
struct ScreenSpaceReflectionTemporalSetup {
    Mat4d clipToPrevClip = Mat4d::Identity();
    // 화면 위치 → history UV(UE ScreenPosToHistoryBufferUV — cut이면 (1, 1, 1, 1))와 화면 위치
    // 자르기 한계(UE ScreenPosAbsMax — cut이면 0)다.
    Vec4 historyUv;
    Vec2 screenPosAbsMax;
    // history rgb 노출 보정(현재 ÷ 이전 preExposure — cut이면 1)과 1/preExposure다.
    float historyPreExposureCorrection = 1.0f;
    float oneOverPreExposure = 1.0f;
    Vec2 jitter;
    uint32 frameIndexMod8 = 0;
    uint32 flags = 0;
    IntVec2 rectMin;
    IntVec2 rectSize;
};

// UE AddTemporalAAPass(ScreenSpaceReflections) 상수다. rectSize·historyRectSize가 양수가 아니거나
// preExposure가 양수가 아니면 cut·보정 1로 둔다(그 view는 history를 이어 쓰지 않는다).
ROCKS_RENDERER_API ScreenSpaceReflectionTemporalSetup ComputeScreenSpaceReflectionTemporalSetup(
    const ScreenSpaceReflectionTemporalSetupInputs& inputs) noexcept;

ROCKS_RENDERER_API ScreenSpaceReflectionTemporalConstants
ToShader(const ScreenSpaceReflectionTemporalSetup& setup) noexcept;

// ---- CPU 참조(self-test·EngineTests — 셰이더와 같은 식, float) ----

struct ScreenSpaceReflectionTemporalReferenceInputs {
    // 장면 extent와 이번 프레임 SSR(rgba)·device Z(행 우선, extent)다.
    IntVec2 extent;
    Span<const Vec4> reflections;
    Span<const float> deviceZ;
    // velocity(x, y — 이전 − 현재 viewport UV, 표지 x ≥ VelocityNotWrittenMarker — extent)다. 비면
    // velocity 없음이다(setup 표지와 같아야 한다).
    Span<const Vec2> velocity;
    // 이전 출력(rgba — historyExtent)이다. cut이면 비어도 된다.
    IntVec2 historyExtent;
    Span<const Vec4> history;
    // 직전 노출 텍스처의 x(표지가 없으면 쓰지 않는다)다.
    float exposure = 1.0f;
};

// 픽셀마다 시간 필터 출력(확률 양자화 포함, half 반올림 전)을 out(extent 크기)에 쓴다. view 사각형
// 밖은 0이다. 오류: 크기가 맞지 않으면 false.
ROCKS_RENDERER_API bool ComputeScreenSpaceReflectionTemporalReference(
    const ScreenSpaceReflectionTemporalSetup& setup,
    const ScreenSpaceReflectionTemporalReferenceInputs& inputs, Span<Vec4> out) noexcept;

} // namespace rocks::render
