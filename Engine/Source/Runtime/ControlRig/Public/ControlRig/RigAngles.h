#pragma once

#include <ControlRig/RigRotationOrder.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>

namespace rocks {

// 각도 셋과 회전 사이를 옮긴다. 각도의 부호는 Rotator와 같다: XYZ는 Rotator::ToQuaternion이다(UE
// AnimationCore::QuatFromEuler의 bUseUEHandyness).
ROCKS_CONTROLRIG_API Quatd RigRotationFromAngles(const Rotator<double>& angles,
                                                 RigRotationOrder order) noexcept;

// rotation을 내는 각도 가운데 previous에 가장 가까운 것이다. 370°에 있던 컨트롤을 5° 더 돌리면
// 15°가 아니라 375°다. 짐벌이 잠긴 자리에서는 첫 축의 각도를 previous에서 가져온다. rotation은
// 단위 길이여야 한다.
ROCKS_CONTROLRIG_API Rotator<double>
RigAnglesFromRotation(const Quatd& rotation, RigRotationOrder order,
                      const Rotator<double>& previous) noexcept;

} // namespace rocks
