#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <IkRig/IkGoalSpace.h>

namespace rocks {

// 손이나 발이 갈 자리다(Docs/Design/IkRig 2.3절 — UE FIKRigGoal). 어느 본의 목표인지는 rig의
// 목표 목록이 이름으로 정한다.
//
//   IkGoal hand;
//   hand.name = names.leftHand;
//   hand.positionSpace = IkGoalSpace::World;
//   hand.position = handlePosition;
//   hand.rotationAlpha = 0.0f; // 손의 회전은 애니메이션 그대로
struct IkGoal {
    Name name;
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
    IkGoalSpace positionSpace = IkGoalSpace::Component;
    IkGoalSpace rotationSpace = IkGoalSpace::Component;
    // 입력 pose의 본에서 목표까지 가는 비율이다(0–1). 0이면 목표가 본을 따라다닌다.
    float positionAlpha = 1.0f;
    float rotationAlpha = 1.0f;
    // 있으면 입력 pose에서 이 본의 위치와 회전이 목표다. 위의 위치, 회전, 공간은 쓰지 않는다.
    Name sourceBone;
    // 거짓이면 이 목표가 없는 것처럼 푼다. 비율이 0인 것과 다르다(전신 솔버는 비율이 0인 목표의
    // 본을 그 자리에 붙들어 둔다).
    bool isEnabled = true;
};

} // namespace rocks
