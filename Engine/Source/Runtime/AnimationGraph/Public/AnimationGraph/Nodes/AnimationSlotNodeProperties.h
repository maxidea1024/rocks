#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 슬롯 노드의 속성이다(Docs/Design/AnimationGraph 15.7절, UE FAnimNode_Slot).
ROCKS_STRUCT()
struct AnimationSlotNodeProperties {
    ROCKS_GENERATED_BODY()

    // 비우면 컴파일하지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Slot") Name slot;
    // 컴포지션이 바탕을 완전히 덮은 동안에도 바탕의 시간을 진행한다.
    ROCKS_PROPERTY(Edit, Category = "Slot", DisplayName = "Always Update Source Pose")
    bool alwaysUpdateSource = false;
};

} // namespace rocks
