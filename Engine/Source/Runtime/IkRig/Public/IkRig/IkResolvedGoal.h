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
    // 비율로 섞기 전의 목표다. 목표를 정하지 못했으면 본의 자리다. 디버그 표시가 본다.
    Vec3d targetPosition = Vec3d::Zero();
    Quatd targetRotation = Quatd::Identity();

    // 유한하고 float으로 담을 수 있는 자리인지 본다. 아니면 솔버가 버린다.
    bool IsUsable() const noexcept {
        return Vec3(position).IsFinite() && rotation.IsFinite();
    }
};

} // namespace rocks
