#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationRuntime/BoneTransitionProgress.h>
#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class AnimationGraphBinding;

} // namespace rocks

namespace rocks::animation_nodes {

// 가중이 바뀌는 곡선의 설정이다. 속성의 easing과 customCurve에서 읽는다.
struct EasingSettings {
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때만 뜻이 있다. AnimationGraphData::curves의 번호다.
    uint32 curve = 0;
};

// reader의 easing과 customCurve를 읽는다. 오류: 필드 오류, Custom인데 커브를 고르지 않음.
ROCKS_ANIMATIONGRAPH_API Result<void> ReadEasing(AnimationSettingsReader& reader,
                                                 EasingSettings& out) noexcept;

// Custom이면 커브를 알린다. 쓰지 않는 커브는 알리지 않는다.
ROCKS_ANIMATIONGRAPH_API Result<void>
CollectEasingReference(nodegraph::NodePropertyReader& properties,
                       AnimationReferenceSink& references) noexcept;

// Custom인데 커브에 키가 없으면 로그를 남기고 InvalidArgument다. 노드의 Create가 부른다.
ROCKS_ANIMATIONGRAPH_API Result<void> CheckEasing(const AnimationGraphBinding& binding,
                                                  const EasingSettings& settings) noexcept;

// 비율 alpha(0–1)까지 진행한 섞기다. 본별 가중을 구할 때 쓴다.
ROCKS_ANIMATIONGRAPH_API BoneTransitionProgress TransitionProgress(
    const AnimationGraphBinding& binding, const EasingSettings& settings, float alpha) noexcept;

// 비율 alpha(0–1)를 곡선으로 바꾼다(EvaluateBlendEasing).
ROCKS_ANIMATIONGRAPH_API float Ease(const AnimationGraphBinding& binding,
                                    const EasingSettings& settings, float alpha) noexcept;

} // namespace rocks::animation_nodes
