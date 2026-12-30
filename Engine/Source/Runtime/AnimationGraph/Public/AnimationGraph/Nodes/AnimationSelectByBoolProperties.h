#pragma once

#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <Meta/Annotations.h>

namespace rocks {

// 참과 거짓으로 고르는 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationSelectByBoolProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Select") AnimationSelectBlend blend;
};

} // namespace rocks
