#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <IkRig/BodyMoverIkGoal.h>

namespace rocks {

// 몸통 옮기기 솔버의 설정이다(Docs/Design/IkRig 3.5절 — UE FIKRigBodyMoverSettings). 정도는 모두
// 0–1이다.
struct BodyMoverIkSettings {
    explicit BodyMoverIkSettings(Allocator& allocator) noexcept : goals(allocator) {
    }

    // 옮길 본이다(예: 골반).
    Name bodyBone;
    float positionAlpha = 1.0f;
    // 축과 방향마다의 정도다. 예: positionPositive.z = 0이면 위로는 옮기지 않는다.
    Vec3 positionPositive = Vec3::One();
    Vec3 positionNegative = Vec3::One();
    float rotationAlpha = 1.0f;
    // 축마다의 정도다(X, Y, Z 순서의 각도).
    Vec3 rotationAxisAlpha = Vec3::One();
    Array<BodyMoverIkGoal> goals;
};

} // namespace rocks
