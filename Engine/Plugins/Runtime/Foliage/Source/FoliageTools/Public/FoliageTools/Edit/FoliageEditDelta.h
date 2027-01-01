#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 고른 식생에 줄 변화다(Docs/Design/Foliage 11.5절). 이동은 모두에게 더하고, 회전과 크기는 식생마다
// 제자리에서 준다. 고른 것의 가운데를 축으로 돌지 않는다.
struct FoliageEditDelta {
    // 아무것도 바꾸지 않는지다.
    bool IsIdentity() const noexcept {
        return translation == Vec3d::Zero() && rotation == Quatd::Identity() &&
               scale == Vec3d(1.0, 1.0, 1.0);
    }

    // 월드의 거리(cm)다.
    Vec3d translation{};
    // 월드의 축으로 도는 회전이다.
    Quatd rotation = Quatd::Identity();
    // 식생의 축마다 곱할 배율이다.
    Vec3d scale{1.0, 1.0, 1.0};
};

} // namespace rocks
