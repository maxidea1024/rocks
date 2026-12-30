#pragma once

#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 번호로 고르는 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationSelectByIntProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Select", DisplayName = "Input Count", Min = 1, Max = 64)
    uint32 inputCount = 2;
    ROCKS_PROPERTY(Edit, Category = "Select") AnimationSelectBlend blend;
};

} // namespace rocks
