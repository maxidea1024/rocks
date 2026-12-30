#pragma once

#include <Base/Types.h>

namespace rocks {

// 요소를 옮길 때 자식을 어떻게 할지다.
enum class RigChildMotion : uint8 {
    // 자식이 따라간다. 자식의 local을 지킨다.
    Follow,
    // 자식은 제자리에 있다. 자식의 global을 지킨다(UE bAffectChildren = false).
    Stay
};

} // namespace rocks
