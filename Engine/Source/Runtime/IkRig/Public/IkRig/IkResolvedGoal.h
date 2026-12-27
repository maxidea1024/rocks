#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// component 공간으로 바꾸고 입력 pose와 섞은 목표다. 솔버가 보는 것은 이것이다(UE FIKRigGoal의
// FinalBlendedPosition, FinalBlendedRotation).
struct IkResolvedGoal {
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
    bool isEnabled = false;

    bool IsFinite() const noexcept {
        return position.IsFinite() && rotation.IsFinite();
    }
};

} // namespace rocks
