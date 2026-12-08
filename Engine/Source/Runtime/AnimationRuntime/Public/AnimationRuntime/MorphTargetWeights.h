#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

class CurveSet;
struct SkinnedMorphTarget;

// morph 가중치의 하한(이하면 0)과 기본 상한이다(UE MinMorphTargetBlendWeight = UE_SMALL_NUMBER,
// URendererSettings::MorphTargetMaxBlendWeight 기본).
inline constexpr float MorphTargetMinBlendWeight = 1.0e-8f;
inline constexpr float MorphTargetDefaultMaxBlendWeight = 5.0f;

// targets마다 그 이름이 morph 커브인지를 driven에 쓴다(Docs/Design/AnimationRuntime 9.3절 — 메시·
// LOD를 정할 때 한 번). morphCurves는 morph 표시가 있는 커브 이름(스켈레톤 커브 정보
// isMorphTarget과 메시 커브 정보의 합집합 — 호출자가 모은다)이다. driven은 targets와 같은 길이다
// (계약 — assert). 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API void MarkMorphDrivenTargets(Span<const SkinnedMorphTarget> targets,
                                                       Span<const Name> morphCurves,
                                                       Span<bool> driven) noexcept;

// 커브 값으로 LOD morph target 가중치를 쓴다(9.3절, UE
// FAnimationRuntime::AppendActiveMorphTargets). weights는 targets 순이고 먼저 0으로 채운다.
// driven인 target마다 같은 이름 커브가 있으면 |값| > MorphTargetMinBlendWeight일 때 clamp(값,
// −maxBlendWeight, maxBlendWeight), 아니면 0이다. 커브는 이름 순 이진 탐색이라 target 수 × log(커브
// 수)다.
//
// 인자: driven·weights는 targets와 같은 길이다(계약 — assert). 할당하지 않는다.
//
// 사용 예:
//   // 메시·LOD를 정할 때 한 번:
//   MarkMorphDrivenTargets(lod.morphTargets.View(), morphCurveNames.View(), driven.View());
//   // 프레임마다:
//   ComputeMorphTargetWeights(curves, lod.morphTargets.View(), driven.View(),
//                             MorphTargetDefaultMaxBlendWeight, weights.View());
ROCKS_ANIMATIONRUNTIME_API void ComputeMorphTargetWeights(const CurveSet& curves,
                                                          Span<const SkinnedMorphTarget> targets,
                                                          Span<const bool> driven,
                                                          float maxBlendWeight,
                                                          Span<float> weights) noexcept;

} // namespace rocks
