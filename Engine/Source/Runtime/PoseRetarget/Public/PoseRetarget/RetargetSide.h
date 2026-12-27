#pragma once

#include <Base/Types.h>

namespace rocks {

// 리타깃의 두 뼈대다.
enum class RetargetSide : uint8 {
    // 움직임을 읽는 쪽이다.
    Source,
    // 움직임을 받는 쪽이다.
    Target,
};

} // namespace rocks
