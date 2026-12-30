#pragma once

#include <Core/Containers/Span.h>
#include <IkRig/CcdIkJoint.h>
#include <IkRig/CcdIkOptions.h>

namespace rocks {

// 관절을 하나씩 돌려 끝을 goal에 가져간다(Docs/Design/ControlRig 13.7절 — UE AnimationCore의
// CCDIK). 마디의 길이는 그대로다. 마지막 관절은 스스로 돌지 않고 앞의 것을 따라 돈다. 끝에서
// goal까지 남은 거리를 돌려준다. 할당하지 않는다.
//
// joints는 뿌리에서 끝의 차례로 둘 이상이다. turnLimits는 관절마다 turned의 한도다(라디안). 비어
// 있거나 관절의 수와 같다. UE는 값 하나를 한 번에 도는 각과 합의 한도로 함께 쓴다. 관절의 수의
// 제곱에 되풀이한 수를 곱한 만큼 일한다. 모두 유한해야 한다.
ROCKS_IKRIG_API double SolveCcdIk(Span<CcdIkJoint> joints, const Vec3d& goal,
                                  const CcdIkOptions& options,
                                  Span<const double> turnLimits = {}) noexcept;

} // namespace rocks
