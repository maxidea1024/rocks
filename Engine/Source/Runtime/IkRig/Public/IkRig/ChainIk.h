#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/ChainIkOptions.h>

namespace rocks {

// 관절의 자리만 옮겨 끝을 goal에 가져간다(Docs/Design/ControlRig 13.7절 — UE AnimationCore의
// FABRIK). 첫 관절은 움직이지 않고 마디의 길이는 lengths로 맞춘다. 닿지 않으면 곧게 편다. 끝이 이미
// 정밀도 안이면 아무것도 바꾸지 않는다. 끝에서 goal까지 남은 거리를 돌려준다. 할당하지 않는다.
//
// joints는 뿌리에서 끝의 차례로 둘 이상이다. lengths[i]는 관절 i-1에서 i까지다(0번은 쓰지 않는다).
// startRotation은 곧은 사슬이 어느 쪽으로 굽을지를 정한다. 보통 첫 관절의 회전이다. work는 관절의
// 수만큼이다. 모두 유한해야 한다.
ROCKS_IKRIG_API double SolveChainIk(Span<Vec3d> joints, Span<const double> lengths,
                                    const Vec3d& goal, const Quatd& startRotation,
                                    const ChainIkOptions& options, Span<Vec3d> work) noexcept;

} // namespace rocks
