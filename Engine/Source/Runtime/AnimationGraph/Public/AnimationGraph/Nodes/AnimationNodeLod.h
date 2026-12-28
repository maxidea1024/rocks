#pragma once

#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationPropertyFields.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 자세를 바꾸는 노드의 LOD 상한이다(Docs/Design/AnimationGraph 17.8절).
namespace rocks::animation_nodes {

// LOD와 상관없이 늘 하는 노드의 maxLod다.
inline constexpr int32 EveryLod = -1;

// 속성 maxLod를 읽는다. -1보다 작으면 InvalidArgument다.
inline void ReadMaxLod(AnimationPropertyFields& fields, int32& maxLod) noexcept {
    fields.Integer32("maxLod", EveryLod, NumericLimits<int32>::Max(), maxLod);
}

// 이번 갱신에서 입력을 그대로 넘길지다.
inline bool IsPastMaxLod(const AnimationUpdateContext& context, int32 maxLod) noexcept {
    return maxLod != EveryLod && context.Lod() > maxLod;
}

} // namespace rocks::animation_nodes
