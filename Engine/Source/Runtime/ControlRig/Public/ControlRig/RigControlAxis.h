#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Int, Float, Vec2 컨트롤의 기준 축이다. Vec2는 이 축에 수직인 평면에서 움직인다.
ROCKS_ENUM()
enum class RigControlAxis : uint8 {
    X,
    Y,
    Z
};

} // namespace rocks
