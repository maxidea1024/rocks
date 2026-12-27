#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 입력 pose 노드의 속성이다(Docs/Design/AnimationGraph 19.2절, UE FAnimNode_LinkedInputPose).
ROCKS_STRUCT()
struct AnimationInputPoseProperties {
    ROCKS_GENERATED_BODY()

    // 부르는 노드의 입력 핀 이름이 된다. 비우거나 겹치면 컴파일이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Input Pose") Name name;
};

} // namespace rocks
