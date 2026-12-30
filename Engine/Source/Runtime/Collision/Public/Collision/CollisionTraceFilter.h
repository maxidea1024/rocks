#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// CollisionTrace가 무엇에 닿을지 고르는 법이다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class CollisionTraceFilter : uint8 {
    // 채널 하나에 대한 응답이 막음인 것이다.
    Channel = 0,
    // 물체 종류가 목록에 있는 것이다.
    ObjectTypes ROCKS_ENUMERATOR(DisplayName = "Object Types") = 1,
    // 충돌 profile을 가진 물체를 막을 것이다.
    Profile = 2
};

} // namespace rocks
