#pragma once

#include <ControlRigAnimation/AnimationRigEventType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Control Rig 노드가 실행할 이벤트 하나다(AnimationControlRigProperties — Docs/Design/ControlRig
// 11.7절). rig에 없는 이벤트는 건너뛴다.
ROCKS_STRUCT()
struct AnimationRigEventRow {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Event")
    AnimationRigEventType event = AnimationRigEventType::Forward;
    // Named일 때의 이름이다. 비면 컴파일 오류다.
    ROCKS_PROPERTY(Edit, Category = "Event", ShowIf = "event == AnimationRigEventType::Named")
    Name name;
};

} // namespace rocks
