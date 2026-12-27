#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <IkRig/IkGoal.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkResolvedGoal.h>

namespace rocks {

// goal의 값이 모두 유한하고 회전을 정규화할 수 있으면 참이다. 비율은 0–1로 자르므로 유한하기만
// 하면 된다.
ROCKS_IKRIG_API bool IsValidIkGoal(const IkGoal& goal) noexcept;

// goal을 솔버가 볼 자리로 바꾼다(Docs/Design/IkRig 2.3절). 솔버를 돌리기 전, 입력 pose를 담은
// pose로 부른다. bone은 목표의 본이고 sourceBone은 goal.sourceBone의 번호다(−1이면 없다).
//
// goal은 IsValidIkGoal이어야 한다. 이름만 있고 본을 찾지 못한 sourceBone이나, 크기가 0이라 world를
// 되돌릴 수 없는 메시에서는 목표가 본의 자리에 머문다. 계산하지 않는 sourceBone도 같다. bone을
// 계산하지 않으면 꺼진 목표다.
ROCKS_IKRIG_API IkResolvedGoal ResolveIkGoal(const IkGoal& goal, uint32 bone, int32 sourceBone,
                                             const Transform3d& componentToWorld,
                                             const IkPose& pose) noexcept;

} // namespace rocks
