#pragma once

#include <Core/Math/Transform.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>

namespace rocks {

// 자리가 slot에 있을 때 입구의 월드 위치와 방향이다(Docs/Design/SmartObject 5.1절). 비균일 scale이
// 만드는 shear는 버린다.
inline Transform SmartObjectEntrancePlace(const SmartObjectSlotEntrance& entrance,
                                          const Transform& slot) noexcept {
    const Transform3d local(entrance.rotation.ToQuaternion(), entrance.offset, Vec3d::One());
    return Transform3d::MultiplyDiscardShear(local, slot.ToTransform3d()).ToTransform();
}

} // namespace rocks
