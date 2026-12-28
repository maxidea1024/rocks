#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/BranchIkGoal.h>
#include <IkRig/BranchIkWork.h>
#include <IkRig/ChainIkOptions.h>

namespace rocks {

// 갈라지는 사슬의 자리만 옮겨 여러 끝을 함께 목표에 가져간다(Docs/Design/ControlRig 13.7절 — UE
// RigUnit_MultiFABRIK). 0번이 뿌리이고 움직이지 않는다. 마디의 길이는 lengths로 맞춘다. 갈라지는
// 곳은 갈래들이 바라는 자리의 평균으로 간다. 목표 가운데 가장 멀리 남은 거리를 돌려준다. 할당하지
// 않는다.
//
// parents[i]는 i보다 앞이다(0번은 쓰지 않는다). lengths[i]는 parents[i]에서 i까지다. 한 관절의
// 목표는 하나이고 뿌리는 목표를 갖지 않는다. 다른 목표의 조상도 목표를 가질 수 있다. work는 관절의
// 수만큼이다. 모두 유한해야 한다.
ROCKS_IKRIG_API double SolveBranchedIk(Span<Vec3d> joints, Span<const uint32> parents,
                                       Span<const double> lengths, Span<const BranchIkGoal> goals,
                                       const Quatd& rootRotation, const ChainIkOptions& options,
                                       Span<BranchIkWork> work) noexcept;

// from에 있던 자식들이 to로 갔을 때 그 부모 본이 도는 회전이다. 부모는 fromCenter에서 toCenter로
// 갔다. 자식이 하나면 그쪽을 보는 가장 짧은 회전이고, 여럿이면 방향들이 가장 잘 맞는 회전이다. 두
// 배열의 길이는 같다. 비어 있으면 항등이다.
ROCKS_IKRIG_API Quatd FitChildRotation(Span<const Vec3d> from, Span<const Vec3d> to,
                                       const Vec3d& fromCenter, const Vec3d& toCenter) noexcept;

} // namespace rocks
