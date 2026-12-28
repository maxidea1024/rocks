#pragma once

#include <Base/Types.h>

namespace rocks {

// CollisionQuery::Trace의 답이다.
enum class CollisionTraceResult : uint8 {
    // 막는 것이 없다.
    Clear,
    Hit,
    // 고르는 값이 잘못돼 묻지 않았다. 예: 없는 profile.
    InvalidFilter
};

} // namespace rocks
