#pragma once

#include <AnimationRuntime/CurveBlendOption.h>
#include <AnimationRuntime/CurveSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 커브 묶음 섞기다(Docs/Design/AnimationRuntime 7.7.3절, UE
// TBaseBlendedCurve·FNamedValueArrayUtils::Union·FAnimationRuntime::BlendCurves).
//
// 공통 규칙: 합집합 연산은 한쪽에만 있는 이름의 다른 쪽 값을 0으로 보고, 결과는 두 묶음의 이름
// 합집합이다. 합집합 크기만큼 용량을 먼저 잡으므로 할당에 실패하면 대상은 바뀌지 않는다(그 오류를
// 돌려준다). 출력 묶음은 입력 묶음과 다른 객체다(ROCKS_ASSERT).
namespace rocks {

struct ClipPlayback;

// out을 재생 데이터 커브의 seconds 값으로 채운다(7.7.2절, UE FRawCurveTracks::EvaluateCurveData).
//
// 사용 예:
//   if (auto filled = EvaluateClipCurveSet(playback, time, curves); !filled) { return filled; }
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateClipCurveSet(const ClipPlayback& playback, double seconds, CurveSet& out) noexcept;

// out = source · weight(UE Override). weight가 1과 거의 같으면(|w − 1| ≤ 1e-8) 곱하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void> OverrideCurves(CurveSet& out, const CurveSet& source,
                                                       float weight = 1.0f) noexcept;

// weight가 의미 있으면(> 1e-5) target += additive · weight(UE Accumulate).
ROCKS_ANIMATIONRUNTIME_API Result<void> AccumulateCurves(CurveSet& target, const CurveSet& additive,
                                                         float weight) noexcept;

// out = lerp(a, b, alpha)(UE Lerp). |alpha| ≤ 1e-5면 out = a, |alpha − 1| ≤ 1e-5면 out = b.
ROCKS_ANIMATIONRUNTIME_API Result<void> LerpCurves(CurveSet& out, const CurveSet& a,
                                                   const CurveSet& b, float alpha) noexcept;

// target = lerp(target, other, alpha)(UE LerpTo). |alpha| ≤ 1e-5면 그대로, |alpha − 1| ≤ 1e-5면
// target = other.
ROCKS_ANIMATIONRUNTIME_API Result<void> LerpCurvesTo(CurveSet& target, const CurveSet& other,
                                                     float alpha) noexcept;

// 둘 다 있으면 lerp, 한쪽만 있으면 그 값이다(UE LerpValid).
ROCKS_ANIMATIONRUNTIME_API Result<void> LerpValidCurves(CurveSet& out, const CurveSet& a,
                                                        const CurveSet& b, float alpha) noexcept;

// 둘 다 있으면 lerp, other에만 있으면 other 값이다(UE LerpToValid).
ROCKS_ANIMATIONRUNTIME_API Result<void> LerpValidCurvesTo(CurveSet& target, const CurveSet& other,
                                                          float alpha) noexcept;

// target −= base(UE ConvertToAdditive).
ROCKS_ANIMATIONRUNTIME_API Result<void> ConvertCurvesToAdditive(CurveSet& target,
                                                                const CurveSet& base) noexcept;

// 둘 다 있으면 max·min, other에만 있으면 other 값이다(UE UseMaxValue·UseMinValue).
ROCKS_ANIMATIONRUNTIME_API Result<void> MaxCurves(CurveSet& target, const CurveSet& other) noexcept;
ROCKS_ANIMATIONRUNTIME_API Result<void> MinCurves(CurveSet& target, const CurveSet& other) noexcept;

// other에 있는 이름을 other 값으로 덮는다(UE Combine).
ROCKS_ANIMATIONRUNTIME_API Result<void> CombineCurves(CurveSet& target,
                                                      const CurveSet& other) noexcept;

// target에 없는 이름만 other 값으로 더한다(UE CombinePreserved).
ROCKS_ANIMATIONRUNTIME_API Result<void> CombinePreservedCurves(CurveSet& target,
                                                               const CurveSet& other) noexcept;

// out = Σ sources[i] · weights[i](UE FAnimationRuntime::BlendCurves — Override(0) 뒤 Accumulate).
// sources가 비면 out을 바꾸지 않는다. 할당에 실패하면 그 오류이고 out 내용은 정하지 않는다(누적
// 도중일 수 있다). 계약: sources와 weights 길이가 같고 out은 sources에 없다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API Result<void>
BlendCurves(Span<const CurveSet* const> sources, Span<const float> weights, CurveSet& out) noexcept;

// 방식 option으로 묶음들을 합친다(7.9.5절, UE BlendCurves(…, ECurveBlendOption)). BlendByWeight는
// BlendCurves, NormalizeByWeight는 가중 합이 의미 있으면(> 1e-5) 가중 / 합으로 BlendCurves(아니면
// 그대로)다. 나머지는 out = Override(sources[0], weights[0]) 뒤 sources[1…]마다 UseMaxValue →
// MaxCurves, UseMinValue → MinCurves, DoNotOverride → CombinePreservedCurves, Override →
// CombineCurves, UseBasePose → 없음이다(뒤 묶음의 가중은 쓰지 않는다 — UE와 같다).
// 결과·계약은 BlendCurves와 같다(비면 out 그대로, 실패면 out은 정하지 않는다).
ROCKS_ANIMATIONRUNTIME_API Result<void> BlendCurvesWithOption(Span<const CurveSet* const> sources,
                                                              Span<const float> weights,
                                                              CurveBlendOption option,
                                                              CurveSet& out) noexcept;

// 본별 pose 섞기의 커브다(7.9.5절, UE BlendPosesPerBoneFilter의 커브 부분): sources = [base,
// blendCurves…], weights = [1, maxPoseWeights…]로 BlendCurvesWithOption이다. maxPoseWeights는
// BlendPosesPerBoneFilter가 채운 pose별 최대 본 가중이다.
//
// 결과: blendCurves가 비면 out을 바꾸지 않는다(UE 조기 반환). 그 밖은 BlendCurvesWithOption과 같다.
// 계약: blendCurves와 maxPoseWeights 길이가 같고 out은 입력 묶음이 아니다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API Result<void>
BlendCurvesPerBoneFilter(const CurveSet& base, Span<const CurveSet* const> blendCurves,
                         Span<const float> maxPoseWeights, CurveBlendOption option,
                         CurveSet& out) noexcept;

} // namespace rocks
