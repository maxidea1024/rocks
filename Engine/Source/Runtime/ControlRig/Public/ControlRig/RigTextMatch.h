#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름의 어디에서 글을 찾는지다(Docs/Design/ControlRig 9.7·10.7절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigTextMatch : uint8 {
    Anywhere = 0,
    Start = 1,
    End = 2
};

} // namespace rocks
