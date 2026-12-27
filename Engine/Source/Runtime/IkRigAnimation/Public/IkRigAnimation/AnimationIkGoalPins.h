#pragma once

#include <Core/Text/Name.h>
#include <IkRig/IkGoalSpace.h>
#include <Meta/Annotations.h>

namespace rocks {

// IK Rig 노드가 핀으로 받을 목표 하나다(AnimationIkRigProperties — Docs/Design/IkRig 5.2절).
//
// 핀의 키는 목표의 이름에서 나온다: LeftHand.Position, LeftHand.Rotation, LeftHand.PositionAlpha,
// LeftHand.RotationAlpha.
ROCKS_STRUCT()
struct AnimationIkGoalPins {
    ROCKS_GENERATED_BODY()

    // rig의 목표 이름이다. 비었거나 앞의 줄과 겹치면 컴파일 오류다.
    ROCKS_PROPERTY(Edit, Category = "Goal") Name name;
    // 거짓이면 위치를 주지 않는다. 솔버는 본의 위치를 목표로 본다.
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Position Pin") bool position = true;
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Position Space", ShowIf = "position")
    IkGoalSpace positionSpace = IkGoalSpace::Component;
    // 거짓이면 비율은 1이다.
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Position Alpha Pin", ShowIf = "position")
    bool positionAlpha = false;
    // 회전 핀은 각도(도)이고 X가 roll, Y가 pitch, Z가 yaw다. 거짓이면 회전을 주지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Rotation Pin") bool rotation = false;
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Rotation Space", ShowIf = "rotation")
    IkGoalSpace rotationSpace = IkGoalSpace::Component;
    ROCKS_PROPERTY(Edit, Category = "Goal", DisplayName = "Rotation Alpha Pin", ShowIf = "rotation")
    bool rotationAlpha = false;
};

} // namespace rocks
