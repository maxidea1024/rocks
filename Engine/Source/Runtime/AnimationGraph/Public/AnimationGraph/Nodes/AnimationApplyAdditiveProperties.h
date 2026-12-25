#pragma once

#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 가산 더하기 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationApplyAdditiveProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Additive") AnimationWeightInput weight;
    // LOD 번호가 이보다 크면 바탕을 그대로 넘긴다. -1이면 늘 한다.
    ROCKS_PROPERTY(Edit, Category = "Performance", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks
