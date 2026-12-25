#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/RenderView.h>

// temporal super resolution의 CPU 계산이다(Docs/Design/Renderer 54.1절 TS1 — UE 5.8
// TemporalSuperResolution.cpp·SceneVisibility.cpp). 셰이더 상수는 모두 여기서 나온다. 모두 순수
// 함수다.
//
// 사용 예:
//   render::SuperResolutionFrame frame;
//   frame.renderSize = view.renderSize;  frame.outputSize = view.outputSize;  ...
//   auto plan = render::MakeSuperResolutionPlan(view.post.superResolution, frame);
//   if (!plan) { ... }
//   // plan.Value().historySize 크기로 이력을 만든다.
namespace rocks::render {

// 한 프레임에 이력으로 섞는 가장 작은 몫이다(UE MinBlendFinal). 깜박임 문턱이 여기서 나온다.
inline constexpr float SuperResolutionMinBlend = 0.05f;
// 가는 물체 자리는 깜박임을 이 배수만큼 긴 주기로 본다(UE 3).
inline constexpr float SuperResolutionThinPeriodScale = 3.0f;
// 재투영 경계를 나누는 이동 차의 하한(render 화소)이다. 벡터 부호화 눈금보다 크다.
inline constexpr float SuperResolutionMinFieldSpeed = 1.0f / 64.0f;
// 넓은 범위(Varying)로 가는 물체를 찾을 때 깊이 문턱의 배수를 이만큼 줄인다(UE 0.05).
inline constexpr float SuperResolutionVaryingErrorScale = 0.05f;
// 시차 속도 문턱의 기준 화면 폭(화소)이다.
inline constexpr float SuperResolutionReferenceWidth = 1920.0f;

// 한 프레임의 입력이다.
struct SuperResolutionFrame {
    IntVec2 renderSize;
    IntVec2 outputSize;
    // 지난 프레임부터의 시간(초)이다. 0 이하면 깜박임 주기를 프레임 시간에 맞추지 않는다.
    float deltaTime = 0.0f;
    float preExposure = 1.0f;
    // 이력을 쓴 프레임의 preExposure다. 이력이 없으면 0이다.
    float historyPreExposure = 0.0f;
    // 장치의 2D 텍스처 한 변 한도다.
    uint32 maxTextureSize = 0;
};

// 이력 크기와 셰이더 계수다(식은 54.1절 4항).
struct SuperResolutionPlan {
    IntVec2 historySize;
    // 이력 폭 ÷ render 폭, 이력 폭 ÷ 출력 폭, render 폭 ÷ 출력 폭이다.
    float inputToHistory = 1.0f;
    float outputToHistory = 1.0f;
    float outputToInput = 1.0f;
    // 이력 화소 하나의 표본 수와 그 역수다.
    float historySamples = 0.0f;
    float hysteresis = 0.0f;
    // 정지 화면에서 이번 프레임이 차지하는 몫이다.
    float theoreticalBlend = 0.0f;
    // 이력을 버린 화소와 움직이는 화소의 유효도를 줄이는 정도, 속도 상한의 역수다.
    float rejectionClamp = 0.0f;
    float velocityClamp = 0.0f;
    float inversePixelSpeed = 0.0f;
    // 이력 색에 곱해 이번 preExposure로 맞춘다.
    float historyExposureScale = 1.0f;
    // 깜박임으로 보는 주기(프레임)다. 0이면 판정을 하지 않는다.
    float flickeringPeriod = 0.0f;
    // 변화량 합의 문턱이다: x는 보통 화소, y는 가는 물체 자리.
    Vec2 variationThreshold;
    // 시차 속도(render 화소 ÷ 프레임) 문턱의 역수다.
    float inverseMaxParallax = 0.0f;
    // 이력을 버린 자리의 공간 anti-aliasing 품질(0이면 건너뜀, 1·2)이다.
    uint32 antiAliasingQuality = 0;
    // 재투영 경계를 나누는 이동 차(render 화소)의 제곱이다(54.4절 3항).
    float fieldThreshold = 0.0f;
    // 가는 물체를 넓은 범위로 찾는가와 깊이 선 문턱의 배수(× 화소 지름)다(54.5절).
    bool thinVarying = false;
    float thinDepthScale = 1.0f;
};

// 계수를 만든다. 비율 200%의 이력이 장치 한도를 넘으면 100%로 만든다(UE와 같다). 오류: 크기가 1
// 미만, 설정·preExposure가 유한하지 않거나 범위 밖이면 InvalidArgument다.
ROCKS_RENDERER_API Result<SuperResolutionPlan>
MakeSuperResolutionPlan(const PostSuperResolutionSettings& settings,
                        const SuperResolutionFrame& frame) noexcept;

// 설정이 허용 범위 안인가다(NaN은 밖이다).
ROCKS_RENDERER_API bool
IsValidSuperResolutionSettings(const PostSuperResolutionSettings& settings) noexcept;

// jitter 표본 수다: round(8 × max(1, 1 ÷ fractionX²))를 11 이상의 소수로 올린다(UE — 프레임 번호의
// 2의 거듭제곱을 쓰는 다른 난수와 겹치지 않게). fractionX는 render 폭 ÷ 출력 폭이다. 251을 넘으면
// 올리지 않는다.
//   SuperResolutionSampleCount(0.5) → 37
ROCKS_RENDERER_API uint32 SuperResolutionSampleCount(double fractionX) noexcept;

// 카메라 이동을 뺀 현재 → 이전 clip 행렬이다(jitter 없음). 카메라 회전만으로 생긴 움직임과 시차를
// 가를 때 쓴다.
ROCKS_RENDERER_API Mat4d ComputeRotationalClipToPrevClip(const RenderView& current,
                                                         const RenderView& previous) noexcept;

} // namespace rocks::render
