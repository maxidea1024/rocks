#pragma once

#include <Base/Types.h>

namespace rocks {

// 요소가 갖는 두 자세 가운데 하나다.
enum class RigPoseKind : uint8 {
    // 만들기가 끝날 때의 자세다. 기준으로 읽는다.
    Initial,
    // 지금 자세다.
    Current
};

} // namespace rocks
