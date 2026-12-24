#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>

namespace rocks {

class PlumeRibbonLayout;
class PlumeRibbonRendererProperties;
class PlumeRibbonVertexData;
struct PlumeRibbonGenerationConfig;
struct PlumeRibbonGenerationInput;
struct PlumeRibbonShape;
struct PlumeRibbonTessellationSettings;
struct PlumeRibbonTessellationSmoothing;

// Ribbon CPU 정점 자료 함수와 상수다(UE NiagaraRendererRibbons.cpp — Docs/Design/Plume/
// 10-Renderers/10.15-Pu7bRibbonVertexData.ko.md). UE CVar인 상수는 PU12에서 CVar로 옮긴다
// (PUD226).

// 이보다 가까운 점은 건너뛴다(cm — UE fx.Niagara.Ribbon.MinSegmentLength 기본값).
inline constexpr float PlumeRibbonMinSegmentLength = 1.0f;
// curve tension 상한이다(UE FNiagaraRibbonGenerationConfig::GetCurveTension).
inline constexpr float PlumeRibbonMaxCurveTension = 0.99f;
// UE SMALL_NUMBER다.
inline constexpr float PlumeRibbonSmallNumber = math::SmallNumber<float>;
// 단면 사각형 수 상한이다(Renderer FU13b MaxRenderRibbonSlicePairs와 같은 값 — PUD228).
inline constexpr uint32 PlumeRibbonMaxSlicePairs = 512;

// 단면을 만든다(UE InitializeShape — 10.15.3절). 범위 밖 자산은 Plane이다. Custom 정점이
// PlumeRibbonMaxSlicePairs보다 많으면 Plane을 만들고 참을 돌려준다(부르는 쪽이 경고 — PUD228).
// 아니면 거짓이다.
//
// 사용 예:
//   auto built = PlumeBuildRibbonShape(ribbon, shape);
//   if (built && built.Value()) { Log::Warning(...); }
//
// 오류: OutOfMemory(out은 빈 상태).
ROCKS_PLUME_API Result<bool> PlumeBuildRibbonShape(const PlumeRibbonRendererProperties& ribbon,
                                                   PlumeRibbonShape& out) noexcept;

// 나눔 설정을 만든다(UE InitializeTessellation — 10.15.4절).
//
// 사용 예:
//   const auto settings = PlumeMakeRibbonTessellationSettings(ribbon);
ROCKS_PLUME_API PlumeRibbonTessellationSettings
PlumeMakeRibbonTessellationSettings(const PlumeRibbonRendererProperties& ribbon) noexcept;

// 정점 자료 만들기 설정을 만든다(UE FNiagaraRibbonGenerationConfig — 10.15.4절). layout은 ribbon을
// 이미터 입자 layout으로 푼 결과다.
//
// 사용 예:
//   const auto config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
ROCKS_PLUME_API PlumeRibbonGenerationConfig PlumeMakeRibbonGenerationConfig(
    const PlumeRibbonRendererProperties& ribbon, const PlumeRibbonLayout& layout) noexcept;

// 정점 자료를 만든다(UE GenerateVertexBufferCPU — 10.15.5절). 먼저 out을 비운다. Position 열이
// 없거나 잇기 순서가 없거나 입자가 둘보다 적으면 거짓이다(평활은 갱신하지 않는다). 만들었으면
// 참이다(입자가 모두 최소 길이 안이면 배열이 빈 채로 참 — 평활은 갱신하고 그리지 않는다).
//
// 사용 예:
//   auto made = PlumeGenerateRibbonVertexData(input, data);
//   if (!made) { return made.Error(); }
//   if (made.Value()) { PlumeUpdateRibbonTessellationSmoothing(data, config.hasTwist, smoothing); }
//
// 리본 번호 종류와 비틀림 통계 열은 input.layout에서 정한다(config의 ribbonIdKind·hasTwist는 그리기
// 쪽 정보다).
//
// 오류: InvalidArgument(minSegmentLength가 0보다 크지 않음·NaN, layout 열 번호가 버퍼 밖),
// OutOfMemory. 오류면 out은 빈 상태다.
ROCKS_PLUME_API Result<bool> PlumeGenerateRibbonVertexData(const PlumeRibbonGenerationInput& input,
                                                           PlumeRibbonVertexData& out) noexcept;

// 자료의 평균값을 구간 길이로 정규화하고 평활 상태를 갱신한다(UE GenerateVertexBufferCPU 끝 —
// 10.15.7절). 생성이 참을 돌려준 프레임마다 부른다.
//
// 사용 예:
//   PlumeUpdateRibbonTessellationSmoothing(data, config.hasTwist, smoothing);
ROCKS_PLUME_API void
PlumeUpdateRibbonTessellationSmoothing(PlumeRibbonVertexData& data, bool hasTwist,
                                       PlumeRibbonTessellationSmoothing& smoothing) noexcept;

// UE AcosFast다(Eberly 1차 다항식, 입력 [−1, 1], 출력 [0, π], 최대 오차 9.0e-3).
//
// 사용 예:
//   const float angle = PlumeRibbonAcosFast(Dot(a, b));
ROCKS_PLUME_API float PlumeRibbonAcosFast(float x) noexcept;

} // namespace rocks
