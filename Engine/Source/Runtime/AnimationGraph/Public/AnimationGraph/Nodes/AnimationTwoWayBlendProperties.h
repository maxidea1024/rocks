#pragma once

#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Meta/Annotations.h>

namespace rocks {

// 둘 섞기 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationTwoWayBlendProperties {
    ROCKS_GENERATED_BODY()

    // 0이면 A, 1이면 B다.
    ROCKS_PROPERTY(Edit, Category = "Blend") AnimationWeightInput weight;
    // 가중이 0이던 입력이 다시 쓰이면 처음부터 재생한다.
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Reset Input On Activation")
    bool resetOnActivate = false;
    // 가중이 0인 입력도 시간을 진행한다.
    ROCKS_PROPERTY(Edit, Category = "Blend", DisplayName = "Always Update Inputs")
    bool alwaysUpdate = false;
};

} // namespace rocks
