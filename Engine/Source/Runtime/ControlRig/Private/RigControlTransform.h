#pragma once

#include <ControlRig/RigControlSettings.h>
#include <ControlRig/RigControlValue.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 값에 회전이 있는 종류인지와, 있으면 각도의 첫 수의 번호다.
constexpr bool HasRigControlAngles(RigControlType type) noexcept {
    return type == RigControlType::Rotator || type == RigControlType::Transform;
}

constexpr uint32 RigControlAngleIndex(RigControlType type) noexcept {
    return type == RigControlType::Transform ? 3 : 0;
}

// 모든 수가 같은가다. 같은 값을 다시 쓸 때 자식을 낡게 하지 않으려고 본다.
inline bool IsSameTransform(const Transform3d& left, const Transform3d& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

// 값을 컨트롤의 local 변환으로 바꾼다(UE FRigControlValue::GetAsTransform).
Transform3d RigControlToTransform(const RigControlSettings& settings,
                                  const RigControlValue& value) noexcept;

// local 변환에서 종류에 있는 성분만 값으로 읽는다. 각도는 previous에 가장 가까운 것이다. Int는
// 가까운 정수다(UE는 버린다. 부모를 거쳐 되구한 2.9999가 2가 된다).
RigControlValue RigControlFromTransform(const RigControlSettings& settings,
                                        const Transform3d& local,
                                        const Rotator<double>& previous) noexcept;

// 위와 같고, local의 회전에 맞는 각도를 이미 알 때 쓴다.
RigControlValue RigControlFromAngles(const RigControlSettings& settings, const Transform3d& local,
                                     const Rotator<double>& angles) noexcept;

} // namespace rocks
