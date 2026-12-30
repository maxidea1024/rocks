#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Clamp Spatially 노드의 모양이다(Docs/Design/ControlRig 10.5절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigClampShape : uint8 {
    // 축에 수직인 두 평면 사이다. 최소와 최대는 축을 따라 잰 자리다.
    Plane = 0,
    // 축까지의 거리다.
    Cylinder = 1,
    // 원점까지의 거리다.
    Sphere = 2,
    // 축을 따라 누운 캡슐의 밖이다. 최소는 반지름, 최대는 끝에서 끝까지의 길이다.
    Capsule = 3
};

} // namespace rocks
