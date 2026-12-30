#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 두 벡터가 얼마나 먼지를 재는 법이다(Docs/Design/ControlRig 14.4절). 저장하는 값이라 번호를
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigRbfVectorDistance : uint8 {
    Euclidean = 0,
    // 축마다의 차이를 더한 것이다.
    Manhattan = 1,
    // 방향 사이의 각이다. 길이는 보지 않는다.
    ArcLength = 2
};

} // namespace rocks
