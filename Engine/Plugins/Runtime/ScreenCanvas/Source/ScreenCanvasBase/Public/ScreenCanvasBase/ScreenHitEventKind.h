#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 눌림 영역에 일어난 일이다.
ROCKS_ENUM(ScriptType)
enum class ScreenHitEventKind : uint8 {
    Pressed,
    // 누른 영역에 온다. 밖에서 놓아도 온다(inside가 거짓).
    Released,
    Entered,
    Left
};

} // namespace rocks
