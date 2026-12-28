#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetGameValueKind.h>

namespace rocks {

// Pose Retarget 노드가 핀으로 받을 게임 값 하나다(AnimationPoseRetargetProperties —
// Docs/Design/PoseRetarget 5.3절). 핀의 키는 이름에서 나온다: Value.Crouch.
ROCKS_STRUCT()
struct AnimationRetargetValuePin {
    ROCKS_GENERATED_BODY()

    // 에셋의 게임 값 이름이다. 비었거나 앞의 줄과 겹치면 컴파일 오류다. 에셋에 없으면 경고하고
    // 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Game Value") Name name;
    // 에셋의 종류와 같아야 한다. 벡터와 회전의 핀은 숫자 셋이다. 회전은 각도(도)이고 X가 roll, Y가
    // pitch, Z가 yaw다.
    ROCKS_PROPERTY(Edit, Category = "Game Value")
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
};

} // namespace rocks
