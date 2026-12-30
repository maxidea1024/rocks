#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표를 받는 Vec3 핀의 뜻이다(Docs/Design/ControlRig 13.3절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigTargetKind : uint8 {
    // 핀의 값이 자리다. 요소에서 그 자리로 가는 쪽을 본다.
    Position = 0,
    // 핀의 값이 방향이다. 길이는 상관없다.
    Direction = 1
};

} // namespace rocks
