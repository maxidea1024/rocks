#pragma once

#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Meta/Annotations.h>

namespace rocks {

// 가산 더하기 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationApplyAdditiveProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Additive") AnimationWeightInput weight;
};

} // namespace rocks
