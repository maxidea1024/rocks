#pragma once

#include <ControlRig/RigControlType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Control Rig 노드가 핀으로 받을 컨트롤 하나다(AnimationControlRigProperties —
// Docs/Design/ControlRig 11.7절).
//
// 핀의 키는 컨트롤의 이름에서 나온다: Control.Hand. Transform이면 Control.Hand.Translation,
// Control.Hand.Rotation, Control.Hand.Scale이다. 회전 핀은 각도(도)이고 X가 roll, Y가 pitch, Z가
// yaw다.
ROCKS_STRUCT()
struct AnimationRigControlPin {
    ROCKS_GENERATED_BODY()

    // rig의 컨트롤 이름이다. 비었거나 앞의 줄과 겹치면 컴파일 오류다. 만들기 이벤트가 더하는
    // 컨트롤도 된다.
    ROCKS_PROPERTY(Edit, Category = "Control") Name name;
    // rig의 컨트롤과 같아야 한다. 다르면 로그에 적고 핀을 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlType type = RigControlType::Transform;
};

} // namespace rocks
