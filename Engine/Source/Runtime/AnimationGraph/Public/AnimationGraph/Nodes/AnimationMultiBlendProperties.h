#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여럿 섞기 노드의 속성이다(Docs/Design/AnimationGraph 14.8절, UE FAnimNode_MultiWayBlend).
ROCKS_STRUCT()
struct AnimationMultiBlendProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Input Count", Min = 1, Max = 64)
    uint32 inputCount = 2;
    // 참이면 가중을 합으로 나눈다.
    ROCKS_PROPERTY(Edit, Category = "Blend") bool normalize = true;
    // 가중마다 곱하고 더한다.
    ROCKS_PROPERTY(Edit, Category = "Blend") float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Blend") float bias = 0.0f;
};

} // namespace rocks
