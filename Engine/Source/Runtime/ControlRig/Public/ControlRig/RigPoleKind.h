#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 팔다리가 어느 쪽으로 굽을지를 정하는 법이다(Docs/Design/ControlRig 13.6절). 저장하는 값이라
// 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigPoleKind : uint8 {
    // 지금 굽은 쪽을 지킨다.
    Current = 0,
    // Pole 핀의 자리 쪽으로 굽는다.
    Position = 1,
    // Pole 핀의 방향으로 굽는다. 길이는 상관없다.
    Direction = 2
};

} // namespace rocks
