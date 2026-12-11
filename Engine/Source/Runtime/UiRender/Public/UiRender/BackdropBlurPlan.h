#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Result.h>

// 배경 흐림 Dual Kawase 사슬 계획이다(Docs/Design/UiToolkit 18.9절 BQ1 — UE 5.8
// SlatePostProcessor.cpp GetSlateKawaseBlurInternalConfiguration·AddSlateKawaseBlur,
// SBackgroundBlur::ComputeEffectiveKernelSize). 장치를 모르는 순수 계산이라 UiLaneRenderer가 그래프
// pass를 넣기 전에 부르고, 단위 시험이 UE 식 값과 비교한다.
namespace rocks::ui {

// OptimizedKawaseUpsample 표본 가중치·간격이다(UE FSlateKawaseBlurUpsampleParameters). 간격은 입력
// texel 단위이고 sideOffsets는 (x, y) 두 표본이 축을 바꿔 쓴다.
struct KawaseUpsampleParameters {
    float nearWeight = 0.0f;
    float farWeight = 0.0f;
    float nearOffset = 0.0f;
    float farOffset = 0.0f;
    Vec2 sideOffsets{};
};

// σ 하나의 사슬 구성이다(UE FSlateKawaseBlurInternalConfiguration).
struct KawaseBlurConfiguration {
    // 반씩 줄이고 다시 키우는 단계 수다.
    uint32 downsampleLevels = 0;
    // 가장 작은 단계의 같은 크기 pass 수다.
    uint32 lowestLevelSteps = 0;
    // 줄이는 pass의 표본 간격(입력 texel)이다. 단계가 0이면 첫 같은 크기 pass도 이 값이다.
    float downsampleOffset = 0.0f;
    // 같은 크기 pass의 표본 간격(입력 texel)이다.
    float resampleOffset = 0.0f;
    KawaseUpsampleParameters upsample{};
};

// σ의 사슬 구성이다. σ ≤ 0.27은 흐림 없음(모두 0)이다. NaN·음수도 흐림 없음이다.
//
// 사용 예:
//   const KawaseBlurConfiguration config = MakeKawaseBlurConfiguration(5.0f);
//   // config.downsampleLevels == 2
ROCKS_UIRENDER_API KawaseBlurConfiguration MakeKawaseBlurConfiguration(float sigma) noexcept;

// 위쪽 pass 가중치다(UE GetSlateKawaseBlurUpsampleParameters). σ < 1은 기본값(모두 0)이다.
ROCKS_UIRENDER_API KawaseUpsampleParameters MakeKawaseUpsampleParameters(float sigma) noexcept;

// 전체 해상도 두 pass의 간격(첫 pass, 둘째 pass)이다(UE
// GetSlateKawaseTwoFullResolutionPassesOffsets — 0.8 < σ < 4/3 구간).
ROCKS_UIRENDER_API Vec2 KawaseTwoFullResolutionOffsets(float sigma) noexcept;

// 위젯 세기·커널에서 정한 명시 다운샘플 배율과 사슬 σ다(UE SBackgroundBlur::
// ComputeEffectiveKernelSize·OnPaint).
struct BackdropBlurStrength {
    // 1(다운샘플 없음)·2·3·4다.
    uint32 downsample = 1;
    // 사슬 σ = max(0.5, 세기) / downsample이다.
    float sigma = 0.0f;
};

// strength는 위젯 세기(알파를 곱한 값), kernel은 위젯 blurRadius(없으면 음수 — round(3 × 세기)를
// 쓴다)다. strength가 음수·유한하지 않으면 InvalidArgument다(0은 UE처럼 σ 0.5다).
ROCKS_UIRENDER_API Result<BackdropBlurStrength> MakeBackdropBlurStrength(float strength,
                                                                         int32 kernel) noexcept;

// 사슬 pass 종류다(셰이더 하나씩 — UiBackdropBlur.rsf).
enum class BackdropBlurPassKind : uint8 {
    // 네 표본 평균(UE Resample2x2Main). 간격 0은 한 표본(UE DirectResample)과 같다.
    Resample,
    // UE OptimizedKawaseUpsampleMain.
    Upsample
};

// 사슬 pass 하나다. 출력 픽셀 p의 가운데는 입력 좌표 inputOrigin + (p + 0.5) × inputScale에
// 대응한다(UE ProportionalInputViewport). inputOrigin은 첫 pass만 흐림 영역의 최소(배경 텍스처 안)
// 이고 나머지는 0이다.
struct BackdropBlurPass {
    BackdropBlurPassKind kind = BackdropBlurPassKind::Resample;
    uint32 width = 0;
    uint32 height = 0;
    // 출력 픽셀 하나가 덮는 입력 픽셀 수(1·2·3·4, 위쪽 pass는 0.5)다.
    float inputScale = 1.0f;
    // Resample 표본 간격(입력 texel)이다.
    float sampleOffset = 0.0f;
};

// 다운샘플 단계 수 상한이다. σ가 아주 커도 이보다 많이 줄이지 않는다(크기가 1에 닿으면 더 줄여도
// 같다 — UE에는 상한이 없다).
inline constexpr uint32 MaxKawaseDownsampleLevels = 16;
// 명시 다운샘플 1 + 줄이기·키우기 단계 + 같은 크기 2다.
inline constexpr uint32 MaxBackdropBlurPasses = 1 + 2 * MaxKawaseDownsampleLevels + 2;

// 흐림 영역 하나의 사슬 계획이다.
struct BackdropBlurPlan {
    BackdropBlurStrength strength{};
    KawaseBlurConfiguration configuration{};
    uint32 passCount = 0;
    BackdropBlurPass passes[MaxBackdropBlurPasses]{};
    // 마지막 pass 출력 크기다. 화면에서 영역 최소 + downsample × 이 크기를 덮는다(UE UnscaledRect).
    uint32 resultWidth = 0;
    uint32 resultHeight = 0;
};

// 커널을 세기에서 정하는 값이다(UE SBackgroundBlur BlurRadius 미지정 — round(3 × 세기)).
inline constexpr int32 AutoBackdropBlurKernel = -1;

// width × height 흐림 영역의 사슬을 계획한다. pass가 적어도 하나다(σ ≥ 0.5). 실패: 크기 0·세기
// 규칙 위반 InvalidArgument.
//
// 사용 예:
//   auto plan = PlanBackdropBlur(320, 200, 8.0f, -1);
//   for (uint32 i = 0; i < plan.Value().passCount; ++i) { ... plan.Value().passes[i] ... }
ROCKS_UIRENDER_API Result<BackdropBlurPlan> PlanBackdropBlur(uint32 width, uint32 height,
                                                             float strength, int32 kernel) noexcept;

} // namespace rocks::ui
